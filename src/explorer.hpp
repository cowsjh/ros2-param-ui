#pragma once
#include <QWidget>
#include <functional>
#include <map>

#include "ros_client.hpp"

class QButtonGroup;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTextBrowser;

// Topics, nodes, services, actions, packages and interfaces, each page linking to the others.
// A page is named by its link: "topic:/scan", "node:/amcl", "type:sensor_msgs/msg/LaserScan", "package:nav2_msgs" ...
class Explorer : public QWidget {
  Q_OBJECT
public:
  using Packages = std::map<QString, QString>;  // node -> package that has its YAML
  Explorer(std::function<RosGraph()> graph, std::function<Packages()> packages, QWidget * parent = nullptr);
  void open(const QString & link);

private:
  void refresh();
  void fillList();
  void showPage();
  QString page(const QString & link) const;
  QString interfacePage(const QString & type) const;

  std::function<RosGraph()> readGraph_;
  std::function<Packages()> readPackages_;
  RosGraph graph_;
  Packages packages_;
  QString link_, shown_, scrolledTo_;
  QStringList back_;
  QButtonGroup * kinds_;
  QLineEdit * search_;
  QListWidget * list_;
  QPushButton * backButton_;
  QTextBrowser * text_;
};
