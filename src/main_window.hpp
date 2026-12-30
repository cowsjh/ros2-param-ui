#pragma once
#include <QElapsedTimer>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPointer>
#include <map>
#include <set>
#include <memory>
#include <vector>

#include "builder.hpp"
#include "param_row.hpp"
#include "ros_client.hpp"
#include "yaml_store.hpp"

namespace Ui { class MainWindow; }

class PathEdit;
class Explorer;
class NavDialog;
class QMenu;
class QProcess;
class QTreeWidgetItem;

class MainWindow : public QMainWindow {
  Q_OBJECT
public:
  explicit MainWindow(const QString & robot = {}, const QString & running = {}, QWidget * parent = nullptr);
  ~MainWindow() override;

protected:
  void changeEvent(QEvent * event) override;
  void closeEvent(QCloseEvent * event) override;

private:
  // A node as shown: a running one, or its section in a YAML file. param.value is what the window shows, an edit too.
  struct Model {
    QString node, package, packageDir;
    QString from;  // live: the YAML file it was started from, as far as the values tell
    QString file;  // YAML mode
    bool remote = false, present = true, loading = false, loaded = false;
    bool stale = false;  // loaded, but it has declared more since
    QString error;
    QByteArray id, startId;  // of the running node, and of the one the start values are from
    std::vector<Param> params;
    std::map<QString, QVariant> source;  // what the node or the file has now
    std::map<QString, QVariant> baseline;  // the start: first seen live, or the file's value
    struct Place { QString file, node; };
    std::map<QString, Place> files;  // param -> where the YAML has it; node may be the wildcard /**
    Param * find(const QString & name);
    QString yamlFile() const { return file.isEmpty() ? from : file; }  // empty: none
    bool changed(const Param & p) const;  // since the start
    bool edited(const Param & p) const;  // not set in the node, or not saved to the file, yet
    QVariant standard(const Param & p) const;  // what the Default preset sets
  };
  using Models = std::map<QString, Model>;  // by node, or by file and node

  bool live() const;
  Models & models() { return live() ? live_ : yaml_; }
  Model * current();

  QString repo() const { return repo_; }
  void setRepo(const QString & dir);
  void showRepo(const QString & text);
  bool mayDrop(const Models & models, const QString & question);
  void loadYaml();
  void takeYaml(const YamlRepo & repo);
  void joinYaml(Model & model);  // fills in the YAML values of a running node
  void takeNodes(const std::vector<LiveNode> & nodes);
  void loadNextNode();
  void showStatus(const RobotStatus & status);

  void updateTopBar();
  void openSsh();
  void showErrors();
  void explore();
  void showListMenu(const QPoint & at);
  void showParamMenu(const QString & name, const QPoint & at);
  void addOpenActions(QMenu & menu, const QString & path, const QString & node, int line);
  void openFile(const QString & path, const QString & node, int line, bool terminal);  // path: in the repo; line 0: at the node's section
  void showNav();
  void compare();
  void lookAtMachine();  // disk, CPU and temperature of the robot, over ssh
  void fillTree();
  void showNode(bool again = false);
  void applyFilter();
  bool passes(const Model & model, const Param & p) const;  // All, Favorites or Changed
  void updateChanges();

  void edit(const QString & key, const QString & name, const QVariant & value);
  void apply(const QString & key, const QString & name, const QVariant & value);  // edit, through its row if shown
  ParamRow * row(const QString & key, const QString & name) const;  // null when another node is shown
  void askChoices(const QString & name);
  void keepPreferences(const QString & node, const Param & p);  // favorite, range and choices
  void revertAll();
  void setParams();  // sends the edits to the nodes
  void save(const Models & models);  // edits of the files, or values of the running nodes
  void say(const QString & text);
  void fillPresets();
  void usePreset(int index);
  void showPreset();
  void zoom(int percent);
  void holdPreset(const QString & name);  // the preset in use; empty: none
  Models::iterator place(const QString & node, const QString & param);

  void setupBuild();
  void rescan();
  void showScan(const BuildScan & scan);
  void buildOrCancel();
  void showBuild(const QString & text, const char * state = "");  // state: ok, warning, failed
  void showProgress();
  QString unsaved() const;  // a remark when edits are not in the files
  static qsizetype countEdits(const Models & models);

  std::unique_ptr<Ui::MainWindow> ui_;
  const int domain_;
  QString repo_;
  PathEdit * repoEdit_;
  Models live_, yaml_;
  struct PresetInUse {
    QString name;  // empty: none
    std::map<std::pair<QString, QString>, QVariant> values;  // by node and parameter
    std::set<std::pair<QString, QString>> edits;  // differ from the preset
  };
  PresetInUse livePreset_, yamlPreset_;  // each mode has its own
  PresetInUse & preset() { return live() ? livePreset_ : yamlPreset_; }
  QString liveKey_, yamlKey_;  // selected node of each mode
  std::vector<YamlNode> yamlNodes_;
  std::map<QString, bool> open_;  // list groups the user opened or closed
  QString shownKey_, shownState_;
  RobotStatus status_;
  Explorer * explorer_ = nullptr;
  NavDialog * nav_ = nullptr;
  QProcess * machine_ = nullptr;
  QTimer * retry_;  // reads the repo again after ssh got no connection
  std::pair<double, double> cpu_;  // busy, all, of the last look
  QPointer<QPlainTextEdit> errorText_;  // while its window is open
  std::vector<ParamRow *> rows_;
  std::vector<std::pair<QWidget *, QString>> groups_;  // heading, group name
  RosClient ros_;
  YamlStore store_;
  Builder builder_;
  BuildScan scan_;
  QElapsedTimer building_;
  qsizetype toBuild_ = 0;
};
