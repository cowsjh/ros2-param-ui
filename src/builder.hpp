#pragma once
#include <QMap>
#include <QObject>
#include <QStringList>
#include <functional>
#include <vector>

class QProcess;

struct BuildSettings {
  int workers = 0;  // packages at once (--parallel-workers); 0 = colcon's default
  int jobs = 0;  // compile jobs per package (MAKEFLAGS); 0 = colcon's default
  QString extra;  // more colcon arguments, as typed
  QString setup;  // sourced first; empty = the ROS found on that machine
};

// What a repo's workspaces look like: which packages have a YAML in src that differs from the installed copy.
// With --symlink-install the two are one file, so nothing is ever stale.
struct BuildScan {
  struct Workspace {
    QString path;
    bool linked = false, merged = false;
    QMap<QString, QStringList> stale = {};  // package -> files
  };
  std::vector<Workspace> workspaces;  // built ones only
  QString setup;
  QString error;

  QStringList stalePackages() const;
  bool linked() const;
  static BuildScan parse(const QString & output);
};

// Runs colcon where the repo is, here or over ssh. Never writes to install/ itself.
class Builder : public QObject {
  Q_OBJECT
public:
  using QObject::QObject;
  ~Builder() override { cancel(); }
  static QString scanScript(const QString & dir);
  static QString buildScript(const BuildScan & scan, const BuildSettings & settings);  // empty: nothing to build

  void scan(const QString & repo, std::function<void(const BuildScan &)> done);  // a newer scan drops the older one
  void build(const QString & repo, const QString & script);
  bool running() const { return build_; }
  void cancel();

signals:
  void output(const QString & text);
  void finished(bool ok, bool cancelled);

private:
  QProcess * start(const QString & repo, const QString & script, bool terminal);

  QProcess * scan_ = nullptr;
  QProcess * build_ = nullptr;
  bool remote_ = false;
  bool cancelled_ = false;
};
