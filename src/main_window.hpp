#pragma once
#include <QMainWindow>
#include <map>
#include <memory>
#include <vector>

#include "builder.hpp"
#include "param_row.hpp"
#include "ros_client.hpp"
#include "yaml_store.hpp"

namespace Ui { class MainWindow; }

class PathEdit;
class QTreeWidgetItem;

class MainWindow : public QMainWindow {
  Q_OBJECT
public:
  explicit MainWindow(const QString & robot = {}, const QString & running = {}, QWidget * parent = nullptr);
  ~MainWindow() override;

protected:
  void closeEvent(QCloseEvent * event) override;

private:
  // A node as shown: a running one, or its section in a YAML file. param.value is the live value or the unsaved edit.
  struct Model {
    QString node, package;
    QString file;  // YAML mode
    bool remote = false, present = true, loading = false, loaded = false;
    bool stale = false;  // loaded, but it has declared more since
    QString error;
    std::vector<Param> params;
    std::map<QString, QVariant> baseline;  // what undo goes back to: first seen live, or the file's value
    std::map<QString, QString> files;  // param -> YAML file holding it
    Param * find(const QString & name);
    bool changed(const Param & p) const;
    QVariant standard(const Param & p) const;  // what the Default preset sets
  };
  using Models = std::map<QString, Model>;  // by node, or by file and node

  bool live() const;
  Models & models() { return live() ? live_ : yaml_; }
  Model * current();

  QString repo() const { return repo_; }
  void setRepo(const QString & dir);
  void showRepo(const QString & text);
  bool mayDropEdits();
  void loadYaml();
  void takeYaml(const YamlRepo & repo);
  void joinYaml(Model & model);  // fills in the YAML values of a running node
  void takeNodes(const std::vector<LiveNode> & nodes);
  void loadNextNode();
  void showStatus(const RobotStatus & status);

  void updateTopBar();
  void openSsh();
  void fillTree();
  void showNode(bool again = false);
  void applyFilter();
  void updateChanges();

  void edit(const QString & key, const QString & name, const QVariant & value);
  void apply(const QString & key, const QString & name, const QVariant & value);  // edit, through its row if shown
  ParamRow * row(const QString & key, const QString & name) const;  // null when another node is shown
  void askChoices(const QString & name);
  void revertAll();
  void save();
  void fillPresets();
  void usePreset(int index);
  void showIfDefault();

  void setupBuild();
  void rescan();
  void showScan(const BuildScan & scan);
  void buildOrCancel();

  std::unique_ptr<Ui::MainWindow> ui_;
  const int domain_;
  QString repo_;
  PathEdit * repoEdit_;
  Models live_, yaml_;
  QString liveKey_, yamlKey_;  // selected node of each mode
  std::vector<YamlNode> yamlNodes_;
  QString shownKey_, shownState_;
  RobotStatus status_;
  std::vector<ParamRow *> rows_;
  std::vector<std::pair<QWidget *, QString>> groups_;  // heading, group name
  RosClient ros_;
  YamlStore store_;
  Builder builder_;
  BuildScan scan_;
};
