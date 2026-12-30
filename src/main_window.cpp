#include "main_window.hpp"
#include <QEvent>

void MainWindow::changeEvent(QEvent * event)
{
  QMainWindow::changeEvent(event);
  if (event->type() != QEvent::ActivationChange || !isActiveWindow()) return;
  for (auto * child : findChildren<QWidget *>()) {
    if (child->isWindow() && child->isVisible() && !child->isMinimized()) child->raise();
  }
}

#include <QButtonGroup>
#include <QCloseEvent>
#include <QDir>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QProcess>
#include <QScrollBar>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QMenu>
#include <QStandardPaths>
#include <QUrl>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QStyle>
#include <QTimer>
#include <QTreeWidgetItemIterator>
#include <algorithm>
#include <functional>
#include <set>

#include "build_dialog.hpp"
#include "compare_dialog.hpp"
#include "explorer.hpp"
#include "nav_dialog.hpp"
#include "path_delegate.hpp"
#include "path_edit.hpp"
#include "preferences.hpp"
#include "save_dialog.hpp"
#include "zoom.hpp"
#include "ssh.hpp"
#include "ui_main_window.h"

namespace {
constexpr int kRecentRepos = 8;
constexpr int kLoadsAtOnce = 3;
constexpr int kAskAgainMs = 5000;
// What an item of the list holds: a node its key and name, a group its id and its file or folder in the repo.
constexpr int kKeyRole = Qt::UserRole, kNameRole = Qt::UserRole + 1, kGroupRole = Qt::UserRole + 3, kFileRole = Qt::UserRole + 4;
constexpr int kMachineMs = 10000;
enum PresetAction { kUse, kSave, kDelete, kDefault, kCompare, kUpdate };

QString groupOf(const QString & name) { return name.section('.', 0, -2); }

QString count(qsizetype n, const char * what) { return QString("%1 %2%3").arg(n).arg(what, n == 1 ? "" : "s"); }

void restyle(QWidget * w)
{
  w->style()->unpolish(w);
  w->style()->polish(w);
  QEvent changed(QEvent::StyleChange);  // a label takes over its padding only on this
  QApplication::sendEvent(w, &changed);
}
}  // namespace

Param * MainWindow::Model::find(const QString & name)
{
  auto it = std::find_if(params.begin(), params.end(), [&](const auto & p) { return p.name == name; });
  return it == params.end() ? nullptr : &*it;
}

bool MainWindow::Model::changed(const Param & p) const
{
  const auto it = baseline.find(p.name);
  return it != baseline.end() && !sameValue(it->second, p.value);
}

bool MainWindow::Model::edited(const Param & p) const
{
  const auto it = source.find(p.name);
  return !p.readOnly && it != source.end() && !sameValue(it->second, p.value);
}

// The committed YAML value, but not where a launch file had set another one: that one stays.
QVariant MainWindow::Model::standard(const Param & p) const
{
  const auto it = baseline.find(p.name);
  const QVariant start = it == baseline.end() ? p.value : it->second;
  if (!p.committed.isValid() || p.readOnly) return start;
  return !file.isEmpty() || sameValue(start, p.yaml) ? p.committed : start;
}

MainWindow::MainWindow(const QString & robot, const QString & running, QWidget * parent)
: QMainWindow(parent), ui_(new Ui::MainWindow), domain_(qEnvironmentVariableIntValue("ROS_DOMAIN_ID"))
{
  ui_->setupUi(this);
  ui_->splitter->setSizes({px(330), 1200 - px(330)});
  ui_->repoBox->setMaximumWidth(px(420));
  ui_->presetBox->setSizeAdjustPolicy(QComboBox::AdjustToContents);
  auto onKey = [this](const QString & keys, auto percent) {
    auto * shortcut = new QShortcut(QKeySequence(keys), this);
    shortcut->setContext(Qt::ApplicationShortcut);  // in the Explorer and the plot too
    connect(shortcut, &QShortcut::activated, this, [this, percent] { zoom(percent()); });
  };
  for (const char * keys : {"Ctrl++", "Ctrl+="}) onKey(keys, [] { return zoomPercent + 10; });
  onKey("Ctrl+-", [] { return zoomPercent - 10; });
  onKey("Ctrl+0", [] { return 100; });
  ui_->splitter->setStretchFactor(1, 1);
  auto * mode = new QButtonGroup(this);
  mode->addButton(ui_->runtimeButton);
  mode->addButton(ui_->yamlButton);
  connect(ui_->runtimeButton, &QPushButton::toggled, this, [this] {
    updateTopBar();
    fillTree();
    showNode();
  });
  auto * filter = new QButtonGroup(this);
  for (auto * b : {ui_->allButton, ui_->favoriteButton, ui_->changedButton}) {
    filter->addButton(b);
    connect(b, &QPushButton::toggled, this, &MainWindow::applyFilter);
  }
  connect(ui_->searchEdit, &QLineEdit::textChanged, this, &MainWindow::applyFilter);
  ui_->nodeTree->setItemDelegate(new PathDelegate(this));
  ui_->nodeTree->setExpandsOnDoubleClick(false);  // one click on a package or file does it
  connect(ui_->nodeTree, &QTreeWidget::itemClicked, this, [](QTreeWidgetItem * item) {
    if (item->childCount()) item->setExpanded(!item->isExpanded());
  });
  connect(ui_->exploreButton, &QPushButton::clicked, this, &MainWindow::explore);
  connect(ui_->navStatus, &QPushButton::clicked, this, &MainWindow::showNav);
  ui_->machineStatus->hide();
  auto * machine = new QTimer(this);
  connect(machine, &QTimer::timeout, this, &MainWindow::lookAtMachine);
  machine->start(kMachineMs);
  retry_ = new QTimer(this);
  retry_->setSingleShot(true);
  retry_->setInterval(3000);
  connect(retry_, &QTimer::timeout, this, [this] { loadYaml(), rescan(); });
  connect(ui_->errorStatus, &QPushButton::clicked, this, &MainWindow::showErrors);
  ui_->nodeTree->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(ui_->nodeTree, &QTreeWidget::customContextMenuRequested, this, &MainWindow::showListMenu);
  auto remember = [this](QTreeWidgetItem * item) {
    if (ui_->searchEdit->text().trimmed().isEmpty() && ui_->allButton->isChecked()) open_[item->data(0, kGroupRole).toString()] = item->isExpanded();
  };
  connect(ui_->nodeTree, &QTreeWidget::itemExpanded, this, remember);
  connect(ui_->nodeTree, &QTreeWidget::itemCollapsed, this, remember);
  connect(ui_->nodeTree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem * item) {
    if (!item || item->data(0, Qt::UserRole).toString().isEmpty()) return;
    (live() ? liveKey_ : yamlKey_) = item->data(0, Qt::UserRole).toString();
    showNode();
  });
  connect(ui_->revertAllButton, &QPushButton::clicked, this, &MainWindow::revertAll);
  connect(ui_->setButton, &QPushButton::clicked, this, &MainWindow::setParams);
  connect(ui_->saveButton, &QPushButton::clicked, this, [this] { save(yaml_); });
  connect(ui_->saveRunningButton, &QPushButton::clicked, this, [this] { save(live_); });
  connect(ui_->presetBox, &QComboBox::activated, this, &MainWindow::usePreset);

  repoEdit_ = new PathEdit;
  repoEdit_->setAccessibleName(tr("YAML repo"));
  repoEdit_->setPlaceholderText(tr("Path or host:path"));
  repoEdit_->attachTo(ui_->repoBox);
  connect(repoEdit_, &PathEdit::accepted, this, &MainWindow::setRepo);
  connect(ui_->browseButton, &QPushButton::clicked, this, [this] {
    QString start = repo();
    if (RemotePath::parse(start)) start.clear();
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Repo with the YAML files"),
      start.isEmpty() ? QDir::homePath() : start);
    if (!dir.isEmpty()) setRepo(dir);
  });
  connect(ui_->repoBox, &QComboBox::activated, this, [this](int i) { setRepo(ui_->repoBox->itemData(i).toString()); });
  connect(ui_->sshButton, &QPushButton::clicked, this, &MainWindow::openSsh);

  connect(&ros_, &RosClient::nodesChanged, this, &MainWindow::takeNodes);
  connect(&ros_, &RosClient::statusChanged, this, &MainWindow::showStatus);
  connect(&ros_, &RosClient::parameterChanged, this, [this](const QString & node, const QString & name, const QVariant & value) {
    const auto it = live_.find(node);
    Param * p = it == live_.end() ? nullptr : it->second.find(name);
    if (!p) return;
    if (!it->second.edited(*p)) p->value = value;  // an edit that is not set yet stays
    it->second.source[name] = value;
    if (auto * r = live() ? row(node, name) : nullptr) r->showValue(p->value, value);
    updateChanges();
  });
  auto * settle = new QTimer(this);  // they come in bursts
  settle->setSingleShot(true);
  settle->setInterval(700);
  connect(settle, &QTimer::timeout, this, &MainWindow::loadNextNode);
  connect(&ros_, &RosClient::parametersAdded, this, [this, settle](const QString & node) {
    const auto it = live_.find(node);
    if (it == live_.end()) return;
    it->second.stale = true;
    settle->start();
  });
  setupBuild();
  // On a robot the files are there too, not in the repo last used on this PC: the repo its nodes run from, or the
  // folder last used in it.
  const QStringList recent = QSettings("param_ui", "param_ui").value("recentRepos").toStringList();
  const auto last = std::find_if(recent.begin(), recent.end(), [&](const QString & r) {
    return robot.isEmpty() ? RemotePath::parse(r) || QDir(r).exists() : running.isEmpty() ? r.startsWith(robot + ":") : r == running || r.startsWith(running + "/");
  });
  if (last != recent.end()) setRepo(*last);
  else if (!running.isEmpty()) setRepo(running);
  else showRepo(robot.isEmpty() ? QString() : robot + ":~/");
  showStatus({});
  updateTopBar();
  showNode();
}

MainWindow::~MainWindow() = default;

bool MainWindow::live() const { return ui_->runtimeButton->isChecked(); }

MainWindow::Model * MainWindow::current()
{
  const auto it = models().find(live() ? liveKey_ : yamlKey_);
  return it == models().end() ? nullptr : &it->second;
}

qsizetype MainWindow::countEdits(const Models & models)
{
  qsizetype n = 0;
  for (const auto & [key, m] : models)
    if (m.present) n += std::count_if(m.params.begin(), m.params.end(), [&m = m](const auto & p) { return m.edited(p); });
  return n;
}

bool MainWindow::mayDrop(const Models & models, const QString & question)
{
  const auto n = countEdits(models);
  return n == 0 || QMessageBox::question(this, windowTitle(), question.arg(count(n, "change")),
    QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Discard;
}

void MainWindow::closeEvent(QCloseEvent * event)
{
  event->setAccepted(mayDrop(live_, tr("Drop %1 not set in the nodes?")) && mayDrop(yaml_, tr("Drop %1 not saved to YAML?")));
}

void MainWindow::setRepo(const QString & dir)
{
  if (mayDrop(yaml_, tr("Drop %1 not saved to YAML?"))) {
    QSettings settings("param_ui", "param_ui");
    QStringList recent = settings.value("recentRepos").toStringList();
    recent.removeAll(dir);
    recent.prepend(dir);
    settings.setValue("recentRepos", recent.mid(0, kRecentRepos));
    yaml_.clear();
    repo_ = dir;
  }
  showRepo(repo_);
}

// text: the repo in use, or the start of a path to complete.
void MainWindow::showRepo(const QString & text)
{
  QStringList recent = QSettings("param_ui", "param_ui").value("recentRepos").toStringList();
  {
    QSignalBlocker block(ui_->repoBox);
    ui_->repoBox->clear();
    recent.removeIf([](const QString & r) { return !RemotePath::parse(r) && !QDir(r).exists(); });
    recent = recent.mid(0, kRecentRepos);
    for (const auto & r : recent) ui_->repoBox->addItem(PathEdit::shorten(r), r);
    ui_->repoBox->setCurrentIndex(int(recent.indexOf(repo_)));
    repoEdit_->setHistory(recent, text);
  }
  ui_->sshButton->setVisible(RemotePath::parse(repo()).has_value());
  ui_->repoBox->setToolTip(repo());
  livePreset_ = yamlPreset_ = {};
  fillPresets();
  loadYaml();
  rescan();
  lookAtMachine();
}

void MainWindow::loadYaml()
{
  retry_->stop();
  if (!repo().isEmpty()) store_.load(repo(), [this](const YamlRepo & r) { takeYaml(r); });
}

void MainWindow::takeYaml(const YamlRepo & loaded)
{
  if (!loaded.error.isEmpty()) {
    showBuild(loaded.error, "failed");
    if (loaded.unreachable) retry_->start();
    return;
  }
  yamlNodes_ = loaded.nodes;
  Models old;
  std::swap(old, yaml_);
  for (const auto & n : loaded.nodes) {
    const QString key = n.file + "\n" + n.node;
    Model m;
    m.node = n.node;
    m.package = n.package;
    m.packageDir = n.packageDir;
    m.file = n.file;
    m.loaded = true;
    m.params = n.params;
    for (auto & p : m.params) {
      loadPreferences(m.node, p);
      m.baseline[p.name] = m.source[p.name] = p.yaml;
      m.files[p.name] = {n.file, n.node};
      // An edit that is not in the file yet stays.
      const auto before = old.find(key);
      const Param * was = before == old.end() ? nullptr : before->second.find(p.name);
      if (was && before->second.edited(*was)) p.value = was->value;
    }
    yaml_[key] = std::move(m);
  }
  for (auto & [key, m] : live_) joinYaml(m);
  if (!loaded.warnings.isEmpty()) {
    ui_->logView->appendPlainText(tr("Not readable as YAML, left out:\n") + loaded.warnings.join('\n'));
    ui_->logButton->setText(tr("Log •"));
  }
  fillTree();
  showNode(true);
}

void MainWindow::joinYaml(Model & m)
{
  QString package, packageDir;
  m.files.clear();
  for (auto & p : m.params) p.yaml = p.committed = {};
  // Several files may have this node (another robot, a lesson): the one that agrees most with the values it started
  // with is the one it was started from.
  // A /** block names no node: it is taken when this node has every parameter in it, after the blocks with its name.
  auto wildcard = [&m](const YamlNode & y) {
    const auto own = std::count_if(y.params.begin(), y.params.end(), [](const auto & p) { return p.name != "use_sim_time"; });
    return y.node == "/**" && own > 1 && std::all_of(y.params.begin(), y.params.end(), [&](const auto & p) { return m.find(p.name); });
  };
  std::vector<std::pair<std::pair<bool, qsizetype>, const YamlNode *>> found;  // by name?, values that agree
  for (const auto & y : yamlNodes_) {
    const bool named = y.node == m.node;
    if (!named && !wildcard(y)) continue;
    found.push_back({{named, std::count_if(y.params.begin(), y.params.end(), [&](const auto & from) {
      const auto it = m.baseline.find(from.name);
      return it != m.baseline.end() && sameValue(it->second, from.value);
    })}, &y});
  }
  std::stable_sort(found.begin(), found.end(), [](const auto & a, const auto & b) { return a.first > b.first; });
  m.from = found.empty() ? QString() : found.front().second->file;
  for (const auto & [agree, file] : found) {
    const YamlNode & y = *file;
    if (package.isEmpty()) package = y.package, packageDir = y.packageDir;
    for (const auto & from : y.params) {
      Param * p = m.find(from.name);
      if (!p || m.files.count(p->name) || from.readOnly) continue;
      p->yaml = from.value;
      p->committed = from.committed;
      m.files[p->name] = {y.file, y.node};
      if (p->note.isEmpty()) p->note = from.note;
    }
  }
  if (!package.isEmpty()) m.package = package;
  m.packageDir = packageDir;
}

void MainWindow::takeNodes(const std::vector<LiveNode> & nodes)
{
  std::map<QString, bool> before;
  for (auto & [key, m] : live_) before[key] = std::exchange(m.present, false);
  for (const auto & n : nodes) {
    Model & m = live_[n.name];
    m.node = n.name;
    m.remote = n.remote;
    m.present = true;
    m.package = n.package;
    const bool restarted = !n.id.isEmpty() && !m.id.isEmpty() && n.id != m.id;
    if (!n.id.isEmpty()) m.id = n.id;
    if (!before[n.name] || restarted) {  // perhaps with other values
      m.loaded = false;
      m.error.clear();
    }
    joinYaml(m);
  }
  updateTopBar();
  if (live()) {
    fillTree();
    showNode();
  }
  loadNextNode();
}

// A few nodes at a time, the selected one first: a Pi on Wi-Fi should not get all questions at once.
void MainWindow::loadNextNode()
{
  Model * next = nullptr;
  int busy = 0;
  for (auto & [key, m] : live_) {
    busy += m.loading;
    if (!m.loading && m.present && (m.stale || (!m.loaded && m.error.isEmpty())) && (!next || key == liveKey_)) next = &m;
  }
  if (!next || busy >= kLoadsAtOnce) return;
  next->loading = true;
  next->stale = false;
  ros_.load(next->node, [this, key = next->node, id = next->id](const std::vector<Param> & params, const QString & error) {
    Model & m = live_[key];
    m.loading = false;
    if (!id.isEmpty() && id != m.id) return loadNextNode();  // the answer of the node before the restart
    m.error = error;
    if (!error.isEmpty())  // it may only have been busy
      QTimer::singleShot(kAskAgainMs, this, [this, key] {
        live_[key].stale = true;
        loadNextNode();
      });
    if (error.isEmpty()) {
      m.loaded = true;
      // A new process has new start values. One that was only out of reach keeps them.
      if (!m.startId.isEmpty() && m.startId != m.id) m.baseline.clear();
      m.startId = m.id;
      Model old;
      std::swap(old.params, m.params);
      std::swap(old.source, m.source);
      m.params = params;
      for (auto & p : m.params) {
        loadPreferences(m.node, p);
        m.baseline.emplace(p.name, p.value);  // the first value seen stays the one to go back to
        m.source[p.name] = p.value;
        const Param * was = old.find(p.name);
        if (was && was->type == p.type && !p.readOnly && old.edited(*was)) p.value = was->value;  // not set yet: stays
      }
      joinYaml(m);
      fillTree();
    }
    if (live() && key == liveKey_) showNode(true);
    updateChanges();
    loadNextNode();
  });
  loadNextNode();
}

void MainWindow::showStatus(const RobotStatus & s)
{
  status_ = s;
  const auto nodes = std::count_if(live_.begin(), live_.end(), [](const auto & m) { return m.second.present; });
  ui_->linkStatus->setText(nodes ? count(nodes, "node") : tr("No nodes"));
  ui_->batteryStatus->setText(s.battery ? QString("%1 V").arg(*s.battery, 0, 'f', 1) : QString());
  ui_->speedStatus->setText(s.speed ? QString("%1 m/s").arg(*s.speed, 0, 'f', 2) : QString());
  ui_->scanStatus->setText(s.scan ? QString("%1 %2 Hz").arg(s.scanTopic).arg(*s.scan, 0, 'f', 2) : QString());
  ui_->navStatus->setText(s.nav.isEmpty() ? QString() : "Nav2 " + s.nav);
  ui_->errorStatus->setText(s.errors.isEmpty() ? QString() : count(s.errors.size(), "error"));
  ui_->errorStatus->setVisible(live() && !s.errors.isEmpty());
  QStringList last;
  for (const auto & e : s.errors.mid(qMax<qsizetype>(0, s.errors.size() - 10))) last << (e.size() > 150 ? e.left(150) + "…" : e).toHtmlEscaped();
  ui_->errorStatus->setToolTip("<p style='white-space:pre'>" + last.join('\n') + "\n\n" + tr("Click for the full text") + "</p>");
  if (errorText_ && errorText_->toPlainText() != s.errors.join('\n')) {
    errorText_->setPlainText(s.errors.join('\n'));
    errorText_->moveCursor(QTextCursor::End);
  }
  ui_->navStatus->setVisible(live() && !s.nav.isEmpty());
  for (auto * l : {ui_->linkStatus, ui_->batteryStatus, ui_->speedStatus, ui_->scanStatus})
    l->setVisible(live() && !l->text().isEmpty());
}

void MainWindow::updateTopBar()
{
  ui_->domainLabel->setText(RosClient::thisMachineOnly() ? tr("Domain %1, this PC only").arg(domain_) : tr("Domain %1").arg(domain_));
  // Runtime shows what belongs to the nodes, YAML what belongs to the files.
  for (QWidget * w : std::initializer_list<QWidget *>{ui_->domainLabel, ui_->exploreButton, ui_->nodeStatus, ui_->setButton}) w->setVisible(live());
  for (QWidget * w : std::initializer_list<QWidget *>{ui_->repoBox, ui_->browseButton, ui_->buildStatus, ui_->saveRunningButton, ui_->saveButton,
      ui_->buildButton, ui_->logButton, ui_->settingsButton}) w->setVisible(!live());
  ui_->buildBar->setVisible(!live() && building_.isValid());
  ui_->logView->setVisible(!live() && ui_->logButton->isChecked());
  const bool real = live() && std::any_of(live_.begin(), live_.end(), [](const auto & m) { return m.second.present && m.second.remote; });
  if (ui_->topBar->property("real").toBool() != real) {
    ui_->topBar->setProperty("real", real);
    restyle(ui_->topBar);
    for (auto * w : ui_->topBar->findChildren<QWidget *>()) restyle(w);
  }
  showStatus(status_);
}

void MainWindow::fillTree()
{
  QSignalBlocker block(ui_->nodeTree);
  const int scroll = ui_->nodeTree->verticalScrollBar()->value();
  ui_->nodeTree->clear();

  std::map<std::pair<bool, QString>, std::vector<std::pair<QString, const Model *>>> packages;  // unknown ones last
  for (const auto & [key, m] : models())
    if (m.present) packages[{m.package.isEmpty(), m.package}].push_back({key, &m});
  QString & selected = live() ? liveKey_ : yamlKey_;
  if (!models().count(selected) && !packages.empty()) selected = packages.begin()->second.front().first;

  auto group = [](auto * parent, const QString & name, const QString & path, const QString & id, const QString & file) {
    auto * item = new QTreeWidgetItem(parent, {name});
    item->setFlags(Qt::ItemIsEnabled);
    item->setData(0, PathDelegate::kPathRole, path);
    item->setData(0, kGroupRole, id);
    item->setData(0, kFileRole, file);
    item->setToolTip(0, file);
    return item;
  };
  for (const auto & [package, nodes] : packages) {
    const QString name = !package.first ? package.second : live() ? tr("Other nodes") : tr("Not in a package");
    const QString dir = nodes.front().second->packageDir;
    auto * top = group(ui_->nodeTree, name, live() ? QString() : dir, name, dir);
    std::map<QString, QTreeWidgetItem *> files;
    for (const auto & [key, m] : nodes) {
      const QString file = m->yamlFile();
      const QString path = m->packageDir.isEmpty() ? file : file.mid(m->packageDir.size() + 1);
      const QString folder = path.contains('/') ? path.section('/', 0, -2) : QString();
      const bool isNode = m->node.startsWith('/');  // else a YAML file without nodes: it is its own entry
      QTreeWidgetItem * parent = top;
      if (!live() && isNode) {
        auto & f = files[file];
        if (!f) f = group(top, file.section('/', -1), folder, name + "\n" + file, file);
        if (key == selected) open_.emplace(name + "\n" + file, true);
        parent = f;
      }
      const QString text = isNode ? m->node.mid(1) : m->node;
      auto * item = new QTreeWidgetItem(parent, {text});
      item->setData(0, kKeyRole, key);
      item->setData(0, kNameRole, text);
      item->setData(0, PathDelegate::kPathRole, isNode ? QString() : folder);
      item->setToolTip(0, file.isEmpty() ? m->node : file);
      if (key == selected) ui_->nodeTree->setCurrentItem(item);
    }
  }
  applyFilter();
  ui_->nodeTree->doItemsLayout();  // else the scroll bar has no range yet
  ui_->nodeTree->verticalScrollBar()->setValue(scroll);
  updateChanges();
}

// Builds the rows of the selected node, unless they are there already.
void MainWindow::showNode(bool again)
{
  Model * m = current();
  const QString key = live() ? liveKey_ : yamlKey_;
  const QString state = QString("%1|%2|%3|%4|%5").arg(live()).arg(key, m ? m->error : "").arg(m && m->loaded).arg(m && m->present);
  if (state == shownState_ && !again) return;
  const int scroll = key == shownKey_ ? ui_->scrollArea->verticalScrollBar()->value() : 0;
  shownState_ = state;
  shownKey_ = key;
  rows_.clear();
  groups_.clear();
  while (auto * item = ui_->rowLayout->takeAt(0)) {
    if (item->widget()) {
      item->widget()->hide();
      item->widget()->deleteLater();  // may be the row whose signal brought us here
    }
    delete item;
  }

  QString message;
  if (!m && live()) message = RosClient::thisMachineOnly() ?
    tr("No nodes on domain %1. ROS_AUTOMATIC_DISCOVERY_RANGE is LOCALHOST and ROS_STATIC_PEERS is empty,\nso only this PC is searched, not a robot.").arg(domain_) :
    tr("No nodes on domain %1.").arg(domain_);
  else if (!m) message = repo().isEmpty() ? tr("Choose a repo above.") : tr("No YAML files found in this repo.");
  else if (!m->error.isEmpty()) message = m->error;
  else if (!m->loaded) message = tr("Loading…");
  else if (!m->present) message = tr("This node is gone.");
  const auto remote = RemotePath::parse(repo());
  ui_->nodeTitle->setText(!m ? QString() : m->node.startsWith('/') ? m->node.mid(1) : m->node);
  ui_->nodePath->setText(!m ? QString() : m->file.isEmpty() ? m->package : (remote ? remote->host + ": " : QString()) + m->file);
  if (!message.isEmpty()) {
    auto * l = new QLabel(message);
    l->setProperty("role", "muted");
    ui_->rowLayout->addWidget(l);
  }

  if (m && m->loaded && m->present) {
    // The node's own parameters first, then one section per prefix (plugin).
    std::vector<QString> order{""};
    for (const auto & p : m->params)
      if (std::find(order.begin(), order.end(), groupOf(p.name)) == order.end()) order.push_back(groupOf(p.name));
    for (const auto & g : order) {
      if (!g.isEmpty()) {
        auto * head = new QLabel(g);
        head->setProperty("role", "group");
        ui_->rowLayout->addWidget(head);
        groups_.push_back({head, g});
      }
      for (const auto & p : m->params) {
        if (groupOf(p.name) != g) continue;
        auto * r = new ParamRow(p, m->baseline[p.name], m->source[p.name], live() ? tr("now") : "yaml");
        connect(r, &ParamRow::edited, this, [this, key](const QString & name, const QVariant & v) { edit(key, name, v); });
        connect(r, &ParamRow::menuRequested, this, &MainWindow::showParamMenu);
        connect(r, &ParamRow::preferencesChanged, this, [this, r](const QString & name) {
          Param * p = current() ? current()->find(name) : nullptr;
          if (!p) return;
          p->favorite = r->param().favorite;
          p->range = r->param().range;
          keepPreferences(current()->node, *p);
        });
        ui_->rowLayout->addWidget(r);
        rows_.push_back(r);
      }
    }
  }
  ui_->rowLayout->addStretch();
  applyFilter();
  updateChanges();
  QMetaObject::invokeMethod(this, [this, scroll] { ui_->scrollArea->verticalScrollBar()->setValue(scroll); }, Qt::QueuedConnection);
}

bool MainWindow::passes(const Model & m, const Param & p) const
{
  if (ui_->favoriteButton->isChecked()) return p.favorite;
  return !ui_->changedButton->isChecked() || m.changed(p) || m.edited(p) || (p.yaml.isValid() && !sameValue(p.yaml, p.value));
}

void MainWindow::applyFilter()
{
  const QString find = ui_->searchEdit->text().trimmed();
  auto has = [&find](const Param & p) { return p.name.contains(find, Qt::CaseInsensitive); };
  auto named = [&find](const Model & m) {
    return m.node.contains(find, Qt::CaseInsensitive) || m.yamlFile().section('/', -1).contains(find, Qt::CaseInsensitive);
  };
  // Found by its name or file, not by a parameter: all its parameters stay.
  const bool whole = current() && named(*current()) && std::none_of(rows_.begin(), rows_.end(), [&](auto * r) { return has(r->param()); });
  for (auto * r : rows_) {
    const auto & p = r->param();
    const Param * known = current() ? current()->find(p.name) : nullptr;
    const bool pass = known && passes(*current(), *known);
    // ROS adds a dozen read-only qos_overrides to every node: only for those who search for them.
    const bool noise = find.isEmpty() && p.name.startsWith("qos_overrides.");
    r->setVisible(pass && !noise && (whole || has(p)));
  }
  for (auto & [head, name] : groups_)
    head->setVisible(std::any_of(rows_.begin(), rows_.end(), [&, g = name](auto * r) {
      return !r->isHidden() && groupOf(r->param().name) == g;
    }));
  // Search and filter cover every node: those without a match leave the list, and groups open to show the others.
  const bool all = ui_->allButton->isChecked();
  QTreeWidgetItem * first = nullptr;
  bool selected = false;
  QSignalBlocker block(ui_->nodeTree);
  std::function<bool(QTreeWidgetItem *)> show = [&](QTreeWidgetItem * item) {
    bool match = false;
    const QString id = item->data(0, kGroupRole).toString();
    if (id.isEmpty()) {
      const auto it = models().find(item->data(0, kKeyRole).toString());
      if (all && find.isEmpty()) match = true;
      else if (it != models().end()) {
        const Model & m = it->second;
        const bool byName = find.isEmpty() || named(m);
        match = (all && byName) || std::any_of(m.params.begin(), m.params.end(), [&](const Param & p) { return passes(m, p) && (byName || has(p)); });
      }
      if (match && !first) first = item;
      selected |= match && item == ui_->nodeTree->currentItem();
    } else {
      for (int i = 0; i < item->childCount(); ++i) match |= show(item->child(i));
      const auto open = open_.find(id);
      item->setExpanded(!find.isEmpty() || !all || (open == open_.end() ? !item->parent() : open->second));  // files start closed
    }
    item->setHidden(!match);
    return match;
  };
  for (int i = 0; i < ui_->nodeTree->topLevelItemCount(); ++i) show(ui_->nodeTree->topLevelItem(i));
  if (all || selected || !first) return;
  ui_->nodeTree->setCurrentItem(first);  // the node on the right has nothing to show: go to one that has
  (live() ? liveKey_ : yamlKey_) = first->data(0, kKeyRole).toString();
  showNode();
}

void MainWindow::updateChanges()
{
  qsizetype all = 0, here = 0, edits = 0;
  std::map<QString, qsizetype> byKey;
  for (const auto & [key, m] : models())
    for (const auto & p : m.params) {
      const bool edited = m.present && m.edited(p), changed = edited || (m.present && m.changed(p));
      edits += edited;
      if (changed) ++all, ++byKey[key];
      if (key == shownKey_ && (changed || (p.yaml.isValid() && !sameValue(p.yaml, p.value)))) ++here;
    }
  const bool savable = std::any_of(live_.begin(), live_.end(), [](const auto & node) {
    const Model & m = node.second;
    return m.present && std::any_of(m.params.begin(), m.params.end(), [&m](const auto & p) { return p.yaml.isValid() && !p.readOnly && !sameValue(p.yaml, m.source.at(p.name)); });
  });
  ui_->changesLabel->setText(live() && edits ? tr("%1 not set").arg(edits) : all ? count(all, "change") : tr("No changes"));
  ui_->changedButton->setText(here ? tr("Changed %1").arg(here) : tr("Changed"));
  ui_->revertAllButton->setEnabled(all);
  ui_->revertAllButton->setToolTip(edits ? tr("Drop the edits") : tr("Bring back the start values, to set them"));
  ui_->setButton->setEnabled(edits);
  ui_->saveButton->setEnabled(edits);
  ui_->saveRunningButton->setEnabled(savable);
  showPreset();
  for (QTreeWidgetItemIterator it(ui_->nodeTree); *it; ++it) {
    const QString key = (*it)->data(0, kKeyRole).toString();
    if (key.isEmpty()) continue;
    const auto n = byKey[key];
    (*it)->setText(0, (*it)->data(0, kNameRole).toString() + (n ? QString("  • %1").arg(n) : QString()));
  }
}

ParamRow * MainWindow::row(const QString & key, const QString & name) const
{
  if (key != shownKey_) return nullptr;
  auto it = std::find_if(rows_.begin(), rows_.end(), [&](auto * r) { return r->param().name == name; });
  return it == rows_.end() ? nullptr : *it;
}

void MainWindow::edit(const QString & key, const QString & name, const QVariant & value)
{
  const auto it = models().find(key);
  Param * p = it == models().end() ? nullptr : it->second.find(name);
  if (!p) return;
  p->value = value;
  if (!preset().name.isEmpty() && place(it->second.node, name) == it) {  // not the same node in another file
    const std::pair<QString, QString> id{it->second.node, name};
    const auto held = preset().values.find(id);
    if (sameValue(value, held == preset().values.end() ? it->second.source.at(name) : held->second)) preset().edits.erase(id);
    else preset().edits.insert(id);
  }
  ui_->nodeStatus->clear();
  updateChanges();
}

void MainWindow::setParams()
{
  std::vector<std::pair<QString, Param>> todo;
  for (const auto & [key, m] : live_)
    if (m.present) for (const auto & p : m.params) if (m.edited(p)) todo.push_back({key, p});
  struct Result { qsizetype left, set = 0; QStringList errors; };
  auto result = std::make_shared<Result>(Result{qsizetype(todo.size()), 0, {}});
  say(tr("Setting…"));
  for (const auto & [key, param] : todo)
    ros_.set(key, param, param.value, [this, key = key, name = param.name, value = param.value, result](const QString & error) {
      Model & m = live_[key];
      if (error.isEmpty()) m.source[name] = value, ++result->set;
      else result->errors << name + ": " + error;
      if (Param * p = m.find(name)) {
        if (!error.isEmpty() && sameValue(p->value, value)) p->value = m.source[name];
        if (auto * r = live() ? row(key, name) : nullptr) {
          r->showValue(p->value, m.source[name]);
          if (!error.isEmpty()) r->showError(error);
        }
      }
      updateChanges();
      if (--result->left == 0) say(tr("%1 set").arg(result->set) + (result->errors.isEmpty() ? QString() : tr(", not set: ") + result->errors.join("; ")));
    });
}

void MainWindow::zoom(int percent)
{
  const double before = zoomFactor();
  setZoom(percent);
  QSettings("param_ui", "param_ui").setValue("zoom", zoomPercent);
  ui_->repoBox->setMaximumWidth(px(420));
  // The window grows and shrinks along, as far as the screen allows; beyond that the rows scroll sideways.
  const double ratio = zoomFactor() / before;
  auto sizes = ui_->splitter->sizes();
  if (!isMaximized() && !isFullScreen()) {
    const QSize wanted = (QSizeF(size()) * ratio).toSize().boundedTo(screen()->availableSize());
    resize(ratio > 1 ? wanted.expandedTo(size()) : wanted);
    sizes = ui_->splitter->sizes();
  }
  const int list = qRound(sizes[0] * ratio);
  ui_->splitter->setSizes({list, sizes[0] + sizes[1] - list});
  say(tr("Zoom %1 %").arg(zoomPercent));
}

void MainWindow::say(const QString & text)
{
  if (!live()) return showBuild(text);
  ui_->nodeStatus->setText(text);
  ui_->nodeStatus->setToolTip(text);
}

void MainWindow::apply(const QString & key, const QString & name, const QVariant & value)
{
  if (auto * r = row(key, name)) r->setValue(value);
  else edit(key, name, value);
}

void MainWindow::revertAll()
{
  std::vector<std::tuple<QString, QString, QVariant>> edits, changes;
  for (const auto & [key, m] : models())
    for (const auto & p : m.params) {
      if (m.present && m.edited(p)) edits.push_back({key, p.name, m.source.at(p.name)});
      if (m.present && m.changed(p)) changes.push_back({key, p.name, m.baseline.at(p.name)});
    }
  const auto & back = edits.empty() ? changes : edits;
  holdPreset({});
  for (const auto & [key, name, value] : back) apply(key, name, value);
  showPreset();
  applyFilter();
}

void MainWindow::askChoices(const QString & name)
{
  Param * p = current() ? current()->find(name) : nullptr;
  if (!p) return;
  bool ok = false;
  const QString text = QInputDialog::getText(this, tr("Choices"), tr("Values to choose from for %1, separated by commas.\nEmpty: a text field again.").arg(name),
    QLineEdit::Normal, p->choices.join(", "), &ok);
  if (!ok) return;
  p->choices.clear();
  for (const auto & v : fromText(text, Param::Type::StringArray).toList()) p->choices << v.toString();
  keepPreferences(current()->node, *p);
  showNode(true);
}

void MainWindow::keepPreferences(const QString & node, const Param & p)
{
  savePreferences(node, p);
  // The same node in the other mode, or in another file: else its next change would save the old ones again.
  for (auto * all : {&live_, &yaml_})
    for (auto & [_, other] : *all)
      if (Param * o = other.node == node ? other.find(p.name) : nullptr; o && o != &p) loadPreferences(node, *o);
}

void MainWindow::save(const Models & models)
{
  std::vector<SaveDialog::Item> items;
  for (const auto & [key, m] : models)
    for (const auto & p : m.params) {
      const QVariant value = &models == &live_ ? m.source.at(p.name) : p.value;
      if (!m.present || !p.yaml.isValid() || p.readOnly || sameValue(p.yaml, value)) continue;
      // Values that differ for another reason (a launch file set them) are offered, not ticked.
      items.push_back({{m.files.at(p.name).file, m.files.at(p.name).node, p.name, value}, p.yaml, !sameValue(value, m.baseline.at(p.name)),
        p.committed.isValid() && sameValue(value, p.committed)});
    }
  SaveDialog dialog(PathEdit::shorten(repo()), items, this);
  if (dialog.exec() != QDialog::Accepted) return;
  ui_->saveButton->setEnabled(false);
  showBuild(tr("Saving…"));
  store_.save(repo(), dialog.chosen(), [this](const QStringList & errors) {
    if (!errors.isEmpty()) QMessageBox::warning(this, tr("Not saved"), errors.join('\n'));
    loadYaml();
    rescan();
  });
}

void MainWindow::fillPresets()
{
  auto * box = ui_->presetBox;
  QSignalBlocker block(box);
  box->clear();
  const QStringList names = presetNames(repo());
  box->addItem(tr("Default"), kDefault);
  box->setItemData(0, tr("The YAML values of the last git commit; values a launch file set stay as they started"), Qt::ToolTipRole);
  for (const auto & n : names) {
    box->addItem(n, kUse);
    box->setItemData(box->count() - 1, n, kNameRole);
  }
  for (auto * p : {&livePreset_, &yamlPreset_})
    if (!names.contains(p->name)) *p = {};
  box->insertSeparator(box->count());
  box->addItem(tr("Save as preset…"), kSave);
  if (!names.isEmpty()) box->addItem(tr("Delete preset…"), kDelete);
  box->addItem(tr("Compare…"), kCompare);
  box->setPlaceholderText(tr("Custom"));
  showPreset();
}

void MainWindow::holdPreset(const QString & name)
{
  preset() = {name, {}, {}};
  if (!name.isEmpty())
    for (const auto & v : loadPreset(repo(), name)) preset().values[{v.node, v.param}] = v.value;
}

// Several files may have the node: the one it runs from, else the one selected, else the first.
MainWindow::Models::iterator MainWindow::place(const QString & node, const QString & param)
{
  auto fits = [&](auto it) { return it != models().end() && it->second.present && it->second.find(param); };
  if (!live()) {
    if (const auto run = live_.find(node); run != live_.end())
      if (const auto at = run->second.files.find(param); at != run->second.files.end())
        if (const auto it = yaml_.find(at->second.file + "\n" + at->second.node); fits(it)) return it;
    if (const auto it = yaml_.find(yamlKey_); fits(it) && it->second.node == node) return it;
  }
  return std::find_if(models().begin(), models().end(), [&](auto & m) { return m.second.node == node && m.second.present && m.second.find(param); });
}

// The preset in use keeps its name while its values are edited, until another is chosen. Without one: Default or Custom.
void MainWindow::showPreset()
{
  auto * box = ui_->presetBox;
  QSignalBlocker block(box);
  int at = -1;
  for (int i = 0; i < box->count(); ++i) {
    if (box->itemData(i).toInt() != kUse || !box->itemData(i, kNameRole).isValid()) continue;
    const QString name = box->itemData(i, kNameRole).toString();
    if (name == preset().name) at = i;
    box->setItemText(i, name == preset().name && !preset().edits.empty() ? tr("%1 (edited)").arg(name) : name);
  }
  if (const int old = box->findData(kUpdate); old >= 0) box->removeItem(old);
  if (at >= 0 && !preset().edits.empty()) box->insertItem(box->findData(kSave), tr("Update %1").arg(preset().name), kUpdate);
  if (at < 0) {
    const bool same = std::all_of(models().begin(), models().end(), [](const auto & e) {
      const Model & m = e.second;
      return !m.present || std::all_of(m.params.begin(), m.params.end(), [&m](const auto & p) { return p.readOnly || sameValue(p.value, m.standard(p)); });
    });
    if (same) at = 0;
  }
  box->setCurrentIndex(at);
}

void MainWindow::usePreset(int index)
{
  const int action = ui_->presetBox->itemData(index).toInt();
  const QString name = ui_->presetBox->itemData(index, kNameRole).toString();
  if (action != kUse && action != kDefault) showPreset();  // these leave the preset in use as it is
  if (action == kCompare) return compare();
  if (action == kUpdate) {
    const QString used = preset().name;
    auto values = loadPreset(repo(), used);
    for (const auto & [node, param] : preset().edits) {
      const auto it = place(node, param);
      if (it == models().end()) continue;
      const Param * p = it->second.find(param);
      auto old = std::find_if(values.begin(), values.end(), [&](const auto & v) { return v.node == node && v.param == param; });
      if (old == values.end()) old = values.insert(old, {node, param, p->type, {}});
      old->type = p->type;
      old->value = p->value;
    }
    savePreset(repo(), used, values);
    const auto n = qsizetype(preset().edits.size());
    livePreset_ = yamlPreset_ = {};  // the other mode does not have the new values
    holdPreset(used);
    showPreset();
    return say(tr("%1 updated: %2").arg(used, count(n, "value")));
  }
  bool ok = false;
  if (action == kSave) {
    std::vector<PresetValue> values;
    std::map<std::pair<QString, QString>, std::pair<bool, size_t>> have;  // changed?, where
    for (auto it = models().begin(); it != models().end(); ++it)
      for (const auto & p : it->second.params) {
        const bool changed = it->second.changed(p);
        if (p.readOnly || !(p.favorite || changed)) continue;
        // Several files may have the node: a changed value comes first, then the one from the file it runs from.
        const PresetValue v{it->second.node, p.name, p.type, p.value};
        const auto [old, added] = have.insert({{v.node, v.param}, {changed, values.size()}});
        if (added) values.push_back(v);
        else if (changed > old->second.first || (changed == old->second.first && place(v.node, v.param) == it)) values[old->second.second] = v, old->second.first = changed;
      }
    if (values.empty()) {
      QMessageBox::information(this, tr("Preset"), tr("A preset holds the favorites and the changed values. There are none yet."));
      return;
    }
    const QString as = QInputDialog::getText(this, tr("Save as preset"), tr("Name for these %1:").arg(count(qsizetype(values.size()), "value")), QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok || as.isEmpty()) return;
    if (as.compare(tr("Default"), Qt::CaseInsensitive) == 0) {
      QMessageBox::information(this, tr("Preset"), tr("Default is always there and cannot be replaced. Choose another name."));
      return;
    }
    savePreset(repo(), as, values);
    holdPreset(as);
    return fillPresets();
  }
  if (action == kDelete) {
    const QString which = QInputDialog::getItem(this, tr("Delete preset"), tr("Preset:"), presetNames(repo()), 0, false, &ok);
    if (ok) deletePreset(repo(), which);
    return fillPresets();
  }

  std::vector<std::tuple<QString, QString, QVariant>> todo;
  int missing = 0, dropped = 0;
  if (action == kDefault)
    for (const auto & [key, m] : models())
      for (const auto & p : m.params) {
        if (!m.present || p.readOnly || sameValue(p.value, m.standard(p))) continue;
        todo.push_back({key, p.name, m.standard(p)});
      }
  else {
    std::set<std::pair<QString, QString>> wanted;
    for (const auto & v : loadPreset(repo(), name)) {
      auto it = place(v.node, v.param);
      if (it == models().end()) { ++missing; continue; }
      const Param * p = it->second.find(v.param);
      if (p->readOnly || p->type != v.type) { ++missing; continue; }
      wanted.insert({it->first, v.param});
      if (!sameValue(p->value, v.value)) todo.push_back({it->first, v.param, v.value});
    }
    // Only this preset: edits from before, such as those of another preset, do not stay under its name.
    for (const auto & [key, m] : models())
      for (const auto & p : m.params)
        if (m.present && m.edited(p) && !wanted.count({key, p.name})) todo.push_back({key, p.name, m.source.at(p.name)}), ++dropped;
  }
  for (const auto & [key, param, value] : todo) apply(key, param, value);
  applyFilter();
  holdPreset(action == kDefault ? QString() : name);
  showPreset();
  say((live() ? tr("%1: %2 to set") : tr("%1: %2 to save")).arg(action == kDefault ? tr("Last git commit") : name, count(countEdits(models()), "value")) +
    (missing ? tr(", %1 not found").arg(missing) : QString()) + (dropped ? tr(", %1 dropped").arg(count(dropped, "other edit")) : QString()));
}

// A terminal on the machine the repo is on, already in the repo.
void MainWindow::showListMenu(const QPoint & at)
{
  const auto * item = ui_->nodeTree->itemAt(at);
  if (!item) return;
  const auto model = models().find(item->data(0, kKeyRole).toString());
  const bool isNode = model != models().end();
  const QString path = isNode ? model->second.yamlFile() : item->data(0, kFileRole).toString();
  const QString node = isNode && model->second.node.startsWith('/') ? model->second.node : QString();
  QMenu menu(this);
  if (path.isEmpty()) {
    menu.addAction(isNode ? tr("No YAML file for this node") : tr("Several places: open one of its files"))->setEnabled(false);
  } else {
    addOpenActions(menu, path, node, 0);
  }
  menu.exec(ui_->nodeTree->viewport()->mapToGlobal(at));
}

void MainWindow::addOpenActions(QMenu & menu, const QString & path, const QString & node, int line)
{
  const bool folder = !path.endsWith(".yaml") && !path.endsWith(".yml");
  const bool code = !QStandardPaths::findExecutable("code").isEmpty();
  const auto remote = RemotePath::parse(repo());
  if (code || !remote)
    menu.addAction((folder ? tr("Open folder") : tr("Open file")) + (code ? tr(" in VS Code") : QString()), this, [=, this] { openFile(path, node, line, false); });
  if (!folder) menu.addAction(remote ? tr("Edit in a terminal on %1").arg(remote->host) : tr("Edit in a terminal"), this, [=, this] { openFile(path, node, line, true); });
  menu.addAction(tr("Copy path"), this, [=, this] { QApplication::clipboard()->setText(repo() + "/" + path); });
}

void MainWindow::showParamMenu(const QString & name, const QPoint & at)
{
  const Model * m = current();
  const Param * p = m ? current()->find(name) : nullptr;
  if (!p) return;
  QMenu menu(this);
  if (const auto place = m->files.find(name); place != m->files.end()) {
    int line = 0;
    for (const auto & n : yamlNodes_)
      if (n.file == place->second.file && n.node == place->second.node)
        for (const auto & y : n.params) if (y.name == name) line = y.line;
    addOpenActions(menu, place->second.file, place->second.node, line);
  } else {
    menu.addAction(tr("Not in a YAML file of this repo"))->setEnabled(false);
  }
  menu.addSeparator();
  menu.addAction(tr("Copy name"), this, [name] { QApplication::clipboard()->setText(name); });
  if (live() && !p->readOnly)
    menu.addAction(tr("Copy as ros2 command"), this, [text = "ros2 param set " + m->node + " " + shellQuote(name) + " " + shellQuote(toText(p->value))] { QApplication::clipboard()->setText(text); });
  if (p->type == Param::Type::String && !p->readOnly) menu.addAction(tr("Set choices…"), this, [this, name] { askChoices(name); });
  menu.exec(at);
}

void MainWindow::showNav()
{
  if (!nav_) {
    nav_ = new NavDialog(ros_, [this](const QString & node, const QString & name) {
      const auto it = live_.find(node);
      const Param * p = it == live_.end() ? nullptr : it->second.find(name);
      return p ? p->value : QVariant();
    }, [this] { return status_.errors; }, this);
  }
  nav_->show();
  nav_->raise();
}

void MainWindow::compare()
{
  using Values = CompareDialog::Values;
  auto collect = [this](std::function<QVariant(const Model &, const Param &)> value) {
    return [this, value] {
      Values all;
      for (const auto & [_, m] : models())
        if (m.present) for (const auto & p : m.params) if (const QVariant v = value(m, p); v.isValid()) all[{m.node, p.name}] = v;
      return all;
    };
  };
  std::vector<CompareDialog::Side> sides{
    {live() ? tr("Running now") : tr("Edited"), collect([this](const Model & m, const Param & p) { return live() ? m.source.at(p.name) : p.value; })},
    {tr("YAML file"), collect([](const Model &, const Param & p) { return p.yaml; })},
    {tr("Last git commit"), collect([](const Model &, const Param & p) { return p.committed; })}};
  if (live()) sides.push_back({tr("When first seen"), collect([](const Model & m, const Param & p) { const auto it = m.baseline.find(p.name); return it == m.baseline.end() ? QVariant() : it->second; })});
  for (const QString & name : presetNames(repo()))
    sides.push_back({tr("Preset %1").arg(name), [this, name] {
      Values all;
      for (const auto & v : loadPreset(repo(), name)) all[{v.node, v.param}] = v.value;
      return all;
    }});
  auto * dialog = new CompareDialog(std::move(sides), this);
  connect(dialog, &CompareDialog::chosen, this, [this](const QString & node, const QString & param) {
    for (const auto & [key, m] : models()) {
      if (m.node != node) continue;
      (live() ? liveKey_ : yamlKey_) = key;
      ui_->allButton->setChecked(true);
      ui_->searchEdit->setText(param);
      fillTree();
      showNode();
      return;
    }
  });
  dialog->show();
}

void MainWindow::lookAtMachine()
{
  const auto remote = RemotePath::parse(repo());
  if (!remote) {
    cpu_ = {};
    return ui_->machineStatus->clear(), ui_->machineStatus->hide();
  }
  if (machine_) return;  // the last look is still out
  machine_ = new QProcess(this);
  connect(machine_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
    if (e == QProcess::FailedToStart) machine_->deleteLater(), machine_ = nullptr;
  });
  connect(machine_, &QProcess::finished, this, [this, host = remote->host](int code) {
    const QStringList v = QString::fromUtf8(machine_->readAllStandardOutput()).split('\n');
    machine_->deleteLater();
    machine_ = nullptr;
    const auto now = RemotePath::parse(repo());
    auto * label = ui_->machineStatus;
    label->setVisible(code == 0 && v.size() >= 5 && now && now->host == host);
    if (label->isHidden()) return;
    const int disk = v[0].section(' ', 0, 0).toInt(), degrees = qRound(v[1].toDouble() / 1000);
    const double free = v[0].section(' ', 1, 1).toDouble() / 1048576, memory = v[2].toDouble();
    const std::pair<double, double> cpu{v[3].section(' ', 0, 0).toDouble(), v[3].section(' ', 1, 1).toDouble()};
    const double busy = cpu_.second > 0 && cpu.second > cpu_.second ? 100 * (cpu.first - cpu_.first) / (cpu.second - cpu_.second) : -1;
    cpu_ = cpu;
    QStringList text{tr("Disk %1%").arg(disk)};
    if (degrees > 0) text << tr("%1 °C").arg(degrees);
    const bool alert = disk >= 90 || degrees >= 80 || memory >= 90;
    if (label->property("alert").toBool() != alert) label->setProperty("alert", alert), restyle(label);  // before the text: it changes the size
    label->setText(text.join("  "));
    label->setToolTip(tr("%1\nDisk: %2 GB free\nMemory: %3% used").arg(host).arg(free, 0, 'f', 1).arg(memory, 0, 'f', 0) + (busy >= 0 ? tr("\nCPU: %1%").arg(busy, 0, 'f', 0) : QString()));
  });
  // One line each: disk % and free KB, m°C, memory %, busy and all CPU ticks.
  startScript(*machine_, repo(), "df -Pk / | awk 'NR == 2 { print $5 + 0, $4 }'\n"
    "cat /sys/class/thermal/thermal_zone0/temp 2>/dev/null || echo 0\n"
    "awk '/^MemTotal/ { t = $2 } /^MemAvailable/ { a = $2 } END { print 100 * (t - a) / t }' /proc/meminfo\n"
    "awk '/^cpu / { for (i = 2; i <= 9; ++i) s += $i; print s - $5 - $6, s }' /proc/stat\n");
  QTimer::singleShot(kMachineMs - 1000, machine_, &QProcess::kill);
}

void MainWindow::openFile(const QString & path, const QString & node, int at, bool terminal)
{
  const auto remote = RemotePath::parse(repo());
  const QString in = remote ? remote->path : repo();
  // VS Code wants an absolute path, and only the machine it is on knows where ~ and the node's section are.
  auto * p = new QProcess(this);
  connect(p, &QProcess::errorOccurred, p, &QObject::deleteLater);
  connect(p, &QProcess::finished, this, [=, this](int code) {
    p->deleteLater();
    const QStringList out = QString::fromUtf8(p->readAllStandardOutput()).split('\n');
    if (code != 0 || out.size() < 2 || !out[0].startsWith('/')) {
      QMessageBox::warning(this, windowTitle(), tr("Cannot open %1.").arg(path) + "\n" + QString::fromUtf8(p->readAllStandardError()).trimmed());
      return;
    }
    const QString file = out[0], line = at > 0 ? QString::number(at) : out[1].isEmpty() ? "1" : out[1];
    bool started = false;
    if (terminal) {
      const QString edit = "nano +" + line + " " + shellQuote(file);
      started = QProcess::startDetached("x-terminal-emulator", remote ? QStringList{"-e", "ssh", "-t", remote->host, edit} : QStringList{"-e", "nano", "+" + line, file});
    } else if (!QStandardPaths::findExecutable("code").isEmpty()) {
      const bool folder = file.endsWith('/');
      started = QProcess::startDetached("code", (remote ? QStringList{"--remote", "ssh-remote+" + remote->host} : QStringList{}) +
        (folder ? QStringList{file} : QStringList{"--goto", file + ":" + line}));
    } else {
      started = QDesktopServices::openUrl(QUrl::fromLocalFile(file));
    }
    if (!started) QMessageBox::warning(this, windowTitle(), tr("No program found to open %1.").arg(path));
  });
  startScript(*p, repo(), "cd " + shellPath(in) + " || exit 3; f=$PWD/" + shellQuote(path) + "; [ -e \"$f\" ] || { echo 'No such file' >&2; exit 1; }\n"
    "[ -d \"$f\" ] && f=$f/; printf '%s\\n' \"$f\"\n"
    "n=" + shellQuote(node.section('/', -1)) + "; [ -z \"$n\" ] || awk -v n=\"$n\" '{ k = $1; gsub(/[\"\\047:]/, \"\", k); sub(/^\\//, \"\", k) } k == n { print NR; exit }' \"$f\"\necho\n");
}

void MainWindow::showErrors()
{
  if (errorText_) return errorText_->window()->activateWindow();
  auto * dialog = new QDialog(this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle(tr("Errors since this window was opened"));
  dialog->resize(900, 360);
  errorText_ = new QPlainTextEdit;
  errorText_->setObjectName("errorText");
  errorText_->setReadOnly(true);
  auto * buttons = new QDialogButtonBox(QDialogButtonBox::Close);
  connect(buttons->addButton(tr("Clear"), QDialogButtonBox::ActionRole), &QPushButton::clicked, this, [this] { ros_.clearErrors(); });
  connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
  auto * layout = new QVBoxLayout(dialog);
  layout->addWidget(errorText_);
  layout->addWidget(buttons);
  showStatus(status_);
  dialog->show();
}

void MainWindow::explore()
{
  if (!explorer_) {
    explorer_ = new Explorer(ros_, [this] {
      Explorer::Packages packages;
      for (const auto & [key, m] : live_) if (m.present) packages[m.node] = m.package;
      return packages;
    }, this);
  }
  explorer_->show();
  explorer_->activateWindow();
}

void MainWindow::openSsh()
{
  const auto remote = RemotePath::parse(repo());
  if (!remote) return;
  const QString shell = "cd " + shellPath(remote->path) + "; exec \"$SHELL\" -l";
  // No "--" before the host: terminator trips over it, and parse() already refuses a host that starts with "-".
  if (!QProcess::startDetached("x-terminal-emulator", {"-e", "ssh", "-t", remote->host, shell}))
    QMessageBox::warning(this, windowTitle(), tr("No terminal program found (x-terminal-emulator)."));
}

void MainWindow::setupBuild()
{
  connect(ui_->logButton, &QPushButton::toggled, this, &MainWindow::updateTopBar);
  connect(ui_->buildButton, &QPushButton::clicked, this, &MainWindow::buildOrCancel);
  connect(ui_->settingsButton, &QPushButton::clicked, this, [this] { BuildDialog(repo(), scan_, this).exec(); });
  connect(&builder_, &Builder::output, this, [this](const QString & text) {
    ui_->logView->moveCursor(QTextCursor::End);
    ui_->logView->insertPlainText(text);
    ui_->logView->ensureCursorVisible();
  });
  auto * clock = new QTimer(this);
  connect(clock, &QTimer::timeout, this, &MainWindow::showProgress);
  clock->start(500);
  connect(&builder_, &Builder::finished, this, [this](bool ok, bool cancelled) {
    const QString took = tr("%1 s").arg(building_.elapsed() / 1000);
    building_.invalidate();
    ui_->buildBar->hide();
    ui_->repoBox->setEnabled(true);
    ui_->browseButton->setEnabled(true);
    ui_->settingsButton->setEnabled(true);
    ui_->buildButton->setText(tr("Build"));
    if (cancelled) return showBuild(tr("Build cancelled"), "warning");
    if (!ok) return showBuild(tr("Build failed after %1, see the log").arg(took), "failed");
    builder_.scan(repo(), [this, took, n = toBuild_](const BuildScan & scan) {
      showScan(scan);
      if (scan.error.isEmpty() && scan.stalePackages().isEmpty())
        showBuild(unsaved() + tr("✓ Built %1 in %2. Restart the nodes").arg(count(n, "package"), took), unsaved().isEmpty() ? "ok" : "warning");
    });
  });
}

void MainWindow::showBuild(const QString & text, const char * state)
{
  ui_->buildStatus->setText(text);
  ui_->buildStatus->setToolTip(text);
  if (ui_->buildStatus->property("state").toString() == state) return;
  ui_->buildStatus->setProperty("state", state);
  restyle(ui_->buildStatus);
}

// colcon tells when a package is done, not how far it is: with one package the bar only moves.
void MainWindow::showProgress()
{
  if (!builder_.running()) return;
  const auto done = ui_->logView->toPlainText().count("Finished <<<");
  ui_->buildBar->setRange(0, toBuild_ > 1 ? int(toBuild_) : 0);
  ui_->buildBar->setValue(int(done));
  showBuild(tr("Building %1/%2, %3 s").arg(done).arg(toBuild_).arg(building_.elapsed() / 1000));
  ui_->buildStatus->setToolTip(scan_.stalePackages().join(", "));
}

QString MainWindow::unsaved() const
{
  const auto n = countEdits(yaml_);
  return n ? tr("%1 not saved: Save to YAML first. ").arg(count(n, "change")) : QString();
}

void MainWindow::rescan()
{
  scan_ = {};
  showBuild({});
  ui_->buildButton->setEnabled(!repo().isEmpty());
  ui_->settingsButton->setEnabled(!repo().isEmpty());
  if (!repo().isEmpty()) builder_.scan(repo(), [this](const BuildScan & scan) { showScan(scan); });
}

void MainWindow::showScan(const BuildScan & scan)
{
  scan_ = scan;
  const QStringList stale = scan.stalePackages();
  QString text;
  if (!scan.error.isEmpty()) text = scan.error;
  else if (scan.workspaces.empty()) text = tr("No built workspace: run colcon build once first");
  else if (!stale.isEmpty()) text = tr("To build: %1").arg(stale.join(", "));
  else if (scan.linked()) text = tr("YAML is linked into install: no build needed");
  else text = tr("Build is up to date");
  showBuild(text, scan.error.isEmpty() ? "" : "failed");
  ui_->buildButton->setText(stale.isEmpty() ? tr("Build") : tr("Build %1").arg(stale.size()));
}

// Looks again first: a file may have been edited outside since the last look.
void MainWindow::buildOrCancel()
{
  if (builder_.running()) return builder_.cancel();
  ui_->buildButton->setEnabled(false);
  showBuild(tr("Looking for changed YAML…"));
  building_.start();
  ui_->buildBar->setRange(0, 0);
  ui_->buildBar->show();
  builder_.scan(repo(), [this](const BuildScan & scan) {
    ui_->buildButton->setEnabled(true);
    showScan(scan);
    const QString script = scan.error.isEmpty() ? Builder::buildScript(scan, loadBuildSettings(repo())) : QString();
    if (script.isEmpty()) {
      building_.invalidate();
      ui_->buildBar->hide();
      if (scan.error.isEmpty() && !scan.workspaces.empty())
        showBuild(unsaved() + (scan.linked() ? tr("✓ No build needed: YAML is linked into install") : tr("✓ No build needed: install has the same YAML")),
          unsaved().isEmpty() ? "ok" : "warning");
      return;
    }
    ui_->repoBox->setEnabled(false);  // the result belongs to this repo
    ui_->browseButton->setEnabled(false);
    ui_->settingsButton->setEnabled(false);
    ui_->buildButton->setText(tr("Cancel"));
    toBuild_ = scan.stalePackages().size();
    building_.start();
    ui_->logButton->setChecked(true);
    ui_->logView->setPlainText("$ " + script + "\n");
    builder_.build(repo(), script);
    showProgress();
  });
}
