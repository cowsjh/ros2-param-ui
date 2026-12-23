#pragma once
#include <QElapsedTimer>
#include <QSet>
#include <QWidget>
#include <functional>
#include <map>

#include "ros_client.hpp"

class QButtonGroup;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTextBrowser;
class Plot;

// Topics, nodes, services, actions, packages and interfaces, each page linking to the others.
// A page is named by its link: "topic:/scan", "node:/amcl", "type:sensor_msgs/msg/LaserScan", "package:nav2_msgs" ...
class Explorer : public QWidget {
  Q_OBJECT
public:
  using Packages = std::map<QString, QString>;  // node -> package that has its YAML
  Explorer(RosClient & ros, std::function<Packages()> packages, QWidget * parent = nullptr);
  void open(const QString & link);

protected:
  void showEvent(QShowEvent *) override { refresh(); }
  void hideEvent(QHideEvent *) override
  {
    measure();
    ros_.followTransforms("explorer", false);
  }

private:
  void refresh();
  void fillList();
  void showPage();
  void measure(bool evenIfLarge = false);
  void showRate();
  void receive(const QString & path = {});  // one message; path: only this field of it
  QString page(const QString & link) const;
  QString transformPage(const QString & frame) const;
  void showMenu(const QPoint & at);
  QString interfacePage(const QString & type, bool live = false) const;  // live: with the values received

  RosClient & ros_;
  std::function<Packages()> readPackages_;
  RosGraph graph_;
  Packages packages_;
  QString link_, shown_, scrolledTo_;
  QStringList back_;
  QButtonGroup * kinds_;
  QLineEdit * search_;
  QListWidget * list_;
  QPushButton * backButton_;
  QPushButton * send_;
  QLabel * rate_;
  QString measuring_;  // topic
  QElapsedTimer since_;
  FieldValues values_;
  QSet<QString> full_;  // fields whose arrays are shown whole
  QString received_;
  QTextBrowser * text_;
  Plot * plot_ = nullptr;
};
