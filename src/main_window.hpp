#pragma once
#include <QMainWindow>
#include <memory>
#include <vector>
#include "builder.hpp"
#include "param_row.hpp"

namespace Ui { class MainWindow; }

class PathEdit;

class MainWindow : public QMainWindow {
  Q_OBJECT
public:
  explicit MainWindow(QWidget * parent = nullptr);
  ~MainWindow() override;
  ParamRow * row(const QString & name) const;

private:
  QString repo() const;
  void setRepo(const QString & dir);
  void updateTopBar();
  void openSsh();
  void setupBuild();
  void rescan();
  void showScan(const BuildScan & scan);
  void buildOrCancel();
  void fillTree();
  void showParams(const std::vector<Param> & params);
  void applyFilter();
  void updateChanges();

  std::unique_ptr<Ui::MainWindow> ui_;
  const int domain_;
  PathEdit * repoEdit_;
  Builder builder_;
  BuildScan scan_;
  std::vector<ParamRow *> rows_;
  std::vector<std::pair<QWidget *, QString>> groups_;  // heading, group name
};
