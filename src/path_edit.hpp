#pragma once
#include <QLineEdit>
#include <QStringList>
#include <functional>

class QComboBox;
class QCompleter;
class QStringListModel;

// Folder path entry that behaves like a shell prompt: Tab completes (again: walks the candidates), Up/Down recall
// earlier paths, Ctrl+W deletes one folder, Enter accepts. Shift+Tab leaves the field.
// "host:path" is a folder on another machine, over ssh; host names complete from ~/.ssh/config.
class PathEdit : public QLineEdit {
  Q_OBJECT
public:
  explicit PathEdit(QWidget * parent = nullptr);
  void attachTo(QComboBox * box);  // become the text field of a drop-down
  void setHistory(const QStringList & paths, const QString & current);  // newest first; current: the path in use
  static QString expand(const QString & text);  // "~/git/" -> "/home/me/git"; host:path only loses its last slash
  static QString shorten(const QString & path);  // "/home/me/git" -> "~/git"

signals:
  void accepted(const QString & path);  // an existing folder: absolute, or host:path

protected:
  bool event(QEvent * event) override;
  void focusOutEvent(QFocusEvent * event) override;
  void wheelEvent(QWheelEvent * event) override;

private:
  int nameStart() const;  // where the last, unfinished name begins
  // Folders in `folder` (as typed), error empty when it could be read. Over ssh `done` comes later, and not at all if
  // the text has changed by then.
  void list(const QString & folder, std::function<void(const QStringList & names, const QString & error)> done);
  void withCandidates(std::function<void(const QStringList &)> done);
  void complete();
  void showCandidates(const QStringList & names);
  void pick(const QString & name);
  void step(int by);
  void recall(int by);
  void deleteFolder();
  void accept();
  void setInvalid(bool invalid);
  void fail(const QString & why);

  QCompleter * popup_;
  QStringListModel * names_;
  QStringList history_;
  QString current_;
  int at_ = 0;
  QString listed_;  // the remote folder in listedNames_, so typing on does not ask again
  QStringList listedNames_;
};
