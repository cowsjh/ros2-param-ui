#pragma once
#include <QDialog>
#include <functional>
#include <map>

#include "ros_client.hpp"

class QLabel;
class QPushButton;
class QTreeWidget;

// The nodes Nav2's lifecycle managers look after, with their states and errors, and a restart without a new launch.
class NavDialog : public QDialog {
  Q_OBJECT
public:
  // value: of a parameter of a running node, invalid when it is not known.
  NavDialog(RosClient & ros, std::function<QVariant(const QString & node, const QString & name)> value,
    std::function<QStringList()> errors, QWidget * parent = nullptr);

protected:
  void showEvent(QShowEvent * event) override;
  void hideEvent(QHideEvent * event) override;

private:
  void refresh();
  void showState(const QString & node);
  void cleanUp(QStringList nodes, std::function<void(const QString & failed)> done);  // the last one first
  void command(QStringList managers, QList<int> commands);  // for each manager in turn, all of its commands

  RosClient & ros_;
  std::function<QVariant(const QString &, const QString &)> value_;
  std::function<QStringList()> errors_;
  std::map<QString, QString> types_;  // manager -> type of its service
  std::map<QString, QStringList> managed_;  // manager -> nodes
  std::map<QString, QString> states_;
  QTreeWidget * list_;
  QLabel * transform_;
  QLabel * state_;
  QPushButton * restart_;
  QPushButton * stop_;
  bool busy_ = false;
};
