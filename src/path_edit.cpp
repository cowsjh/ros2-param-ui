#include "path_edit.hpp"

#include <QAbstractItemView>
#include <QComboBox>
#include <QCompleter>
#include <QDir>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QProcess>
#include <QStringListModel>
#include <QStyle>
#include <QToolTip>
#include <algorithm>

#include "ssh.hpp"

PathEdit::PathEdit(QWidget * parent)
: QLineEdit(parent), popup_(new QCompleter(this)), names_(new QStringListModel(this))
{
  popup_->setModel(names_);
  popup_->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
  popup_->setWidget(this);
  connect(popup_, qOverload<const QString &>(&QCompleter::activated), this, &PathEdit::pick);
  connect(this, &QLineEdit::textEdited, this, [this] {
    at_ = 0;
    setInvalid(false);
    if (popup_->popup()->isVisible()) withCandidates([this](const auto & names) { showCandidates(names); });
  });
}

void PathEdit::attachTo(QComboBox * box)
{
  box->setInsertPolicy(QComboBox::NoInsert);
  box->setLineEdit(this);
  box->setCompleter(nullptr);
  // By default the box holds the focus and would use Tab and Up/Down itself.
  setFocusProxy(nullptr);
  setFocusPolicy(Qt::StrongFocus);
  box->setFocusPolicy(Qt::NoFocus);
}

void PathEdit::setHistory(const QStringList & paths, const QString & current)
{
  history_ = paths;
  current_ = current;
  at_ = int(paths.indexOf(current));
  setText(shorten(current));
  setInvalid(false);
}

QString PathEdit::expand(const QString & text)
{
  QString path = text.trimmed();
  if (auto remote = RemotePath::parse(path))
    return remote->host + ":" + (remote->path.isEmpty() ? "~" : QDir::cleanPath(remote->path));
  if (path == "~" || path.startsWith("~/")) path.replace(0, 1, QDir::homePath());
  return QDir::cleanPath(QDir(QDir::homePath()).absoluteFilePath(path));  // a relative path starts at home
}

QString PathEdit::shorten(const QString & path)
{
  const QString home = QDir::homePath();
  return path == home || path.startsWith(home + "/") ? "~" + path.mid(home.size()) : path;
}

bool PathEdit::event(QEvent * event)
{
  if (event->type() == QEvent::ShortcutOverride) {  // keep Ctrl+W from any window shortcut
    auto * key = static_cast<QKeyEvent *>(event);
    if (key->modifiers() == Qt::ControlModifier && key->key() == Qt::Key_W) {
      event->accept();
      return true;
    }
  }
  if (event->type() != QEvent::KeyPress) return QLineEdit::event(event);

  auto * key = static_cast<QKeyEvent *>(event);
  const bool open = popup_->popup()->isVisible();
  switch (key->key()) {
    case Qt::Key_Tab:
      open ? step(1) : complete();
      break;
    case Qt::Key_Backtab:
      if (!open) return QLineEdit::event(event);
      step(-1);
      break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
      if (open && popup_->popup()->currentIndex().isValid())
        pick(popup_->popup()->currentIndex().data().toString());
      else
        accept();
      break;
    case Qt::Key_Up:
      recall(1);
      break;
    case Qt::Key_Down:
      recall(-1);
      break;
    case Qt::Key_W:
      if (key->modifiers() != Qt::ControlModifier) return QLineEdit::event(event);
      deleteFolder();
      break;
    default:
      return QLineEdit::event(event);
  }
  event->accept();
  return true;
}

// A path that was typed but not accepted must not look like the one in use.
void PathEdit::focusOutEvent(QFocusEvent * event)
{
  QLineEdit::focusOutEvent(event);
  if (event->reason() != Qt::PopupFocusReason && event->reason() != Qt::ActiveWindowFocusReason) setHistory(history_, current_);
}

void PathEdit::wheelEvent(QWheelEvent * event) { event->accept(); }  // else the combo box would switch repos

int PathEdit::nameStart() const
{
  const int slash = text().lastIndexOf('/') + 1;
  return RemotePath::parse(text()) ? std::max(slash, int(text().indexOf(':')) + 1) : slash;
}

void PathEdit::list(const QString & folder, std::function<void(const QStringList &, const QString &)> done)
{
  const auto remote = RemotePath::parse(folder);
  if (!remote) {
    const QDir dir(expand(folder));
    if (!dir.exists()) return done({}, tr("No such folder"));
    return done(dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name), {});
  }
  if (folder == listed_) return done(listedNames_, {});

  auto * ssh = new QProcess(this);
  setCursor(Qt::BusyCursor);
  const QString asked = text();
  connect(ssh, &QProcess::finished, this, [=, this](int code, QProcess::ExitStatus) {
    ssh->deleteLater();
    unsetCursor();
    if (text() != asked) return;
    if (code != 0) {
      const QString why = QString::fromUtf8(ssh->readAllStandardError()).trimmed().section('\n', -1);
      return done({}, code == 255 ? (why.isEmpty() ? tr("ssh failed") : why) : tr("No such folder"));
    }
    listed_ = folder;
    listedNames_ = QString::fromUtf8(ssh->readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
    listedNames_.sort();
    done(listedNames_, {});
  });
  connect(ssh, &QProcess::errorOccurred, this, [=, this](QProcess::ProcessError e) {
    if (e != QProcess::FailedToStart) return;
    ssh->deleteLater();
    unsetCursor();
    done({}, tr("ssh is not installed"));
  });
  ssh->start("ssh", sshArgs(remote->host, "cd " + shellPath(remote->path) +
    " && find -L . -mindepth 1 -maxdepth 1 -type d -printf '%f\\n'"));
  ssh->closeWriteChannel();
}

// Folder names end in "/", host names in ":", so a picked one can be typed on.
void PathEdit::withCandidates(std::function<void(const QStringList &)> done)
{
  const int start = nameStart();
  const QString prefix = text().mid(start);
  list(text().left(start), [=, this](QStringList names, const QString & error) {
    if (!error.isEmpty()) return fail(error);
    names.removeIf([&](const QString & n) { return !n.startsWith(prefix) || (n.startsWith('.') && prefix.isEmpty()); });
    for (auto & n : names) n += "/";
    if (start == 0)
      for (const auto & host : sshHosts())
        if (host.startsWith(prefix)) names << host + ":";
    done(names);
  });
}

void PathEdit::complete()
{
  if (text() == "~") return setText("~/");
  withCandidates([this](const QStringList & names) {
    if (names.isEmpty()) return;
    if (names.size() == 1) return pick(names.first());
    QString common = names.first();
    for (const auto & n : names)
      while (!n.startsWith(common)) common.chop(1);
    if (common.size() > text().size() - nameStart()) setText(text().left(nameStart()) + common);
    else showCandidates(names);
  });
}

void PathEdit::showCandidates(const QStringList & names)
{
  names_->setStringList(names);
  if (names.isEmpty()) return popup_->popup()->hide();
  popup_->complete();
  popup_->popup()->setCurrentIndex({});
}

void PathEdit::pick(const QString & name)
{
  popup_->popup()->hide();
  setText(text().left(nameStart()) + name);
  setInvalid(false);
}

void PathEdit::step(int by)
{
  auto * view = popup_->popup();
  const int n = view->model()->rowCount();
  const int row = view->currentIndex().isValid() ? view->currentIndex().row() + by : (by > 0 ? 0 : n - 1);
  view->setCurrentIndex(view->model()->index((row + n) % n, 0));
}

void PathEdit::recall(int by)
{
  if (history_.isEmpty()) return;
  at_ = std::clamp(at_ + by, 0, int(history_.size()) - 1);
  setText(shorten(history_[at_]));
  setInvalid(false);
}

void PathEdit::deleteFolder()
{
  QString path = text();
  if (path.endsWith('/')) path.chop(1);
  setText(path);
  setText(path.left(nameStart()));
  popup_->popup()->hide();
  setInvalid(false);
}

void PathEdit::accept()
{
  popup_->popup()->hide();
  if (text().trimmed().isEmpty()) return fail(tr("No such folder"));
  listed_.clear();  // ask again: the folder may be gone, or the machine off
  const QString path = expand(text());
  list(path, [this, path](const QStringList &, const QString & error) {
    error.isEmpty() ? emit accepted(path) : fail(error);
  });
}

void PathEdit::fail(const QString & why)
{
  setInvalid(true);
  setToolTip(why);
  QToolTip::showText(mapToGlobal(QPoint(0, height())), why, this);
}

void PathEdit::setInvalid(bool invalid)
{
  if (!invalid) setToolTip(expand(text()));
  if (property("invalid").toBool() == invalid) return;
  setProperty("invalid", invalid);
  style()->unpolish(this);
  style()->polish(this);
}
