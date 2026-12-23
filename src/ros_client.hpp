#pragma once
#include <QMap>
#include <QObject>
#include <functional>
#include <memory>
#include <vector>

#include "param.hpp"

struct LiveNode {
  QString name;  // with namespace, "/controller_server"
  QString package;  // of its process; empty when it runs elsewhere
  bool remote = false;  // on another machine
};

struct RobotStatus {
  std::optional<double> battery;  // V
  std::optional<double> speed;  // m/s, from odometry
  std::optional<double> scan;  // Hz
  QString scanTopic;
  QString nav;  // lifecycle state of bt_navigator, empty without Nav2
  QStringList errors;  // ERROR and FATAL lines on /rosout since the start: "19:34:05  node: text", at most 500
};

// The ROS side: one node on ROS_DOMAIN_ID with its own thread. All signals and callbacks arrive in the GUI thread.
class RosClient : public QObject {
  Q_OBJECT
public:
  explicit RosClient(QObject * parent = nullptr);
  ~RosClient() override;

  void clearErrors();
  static bool thisMachineOnly();  // the ROS settings keep it from finding nodes elsewhere
  void load(const QString & node, std::function<void(const std::vector<Param> &, const QString & error)> done);
  void set(const QString & node, const Param & param, const QVariant & value, std::function<void(const QString & error)> done);

signals:
  void nodesChanged(const std::vector<LiveNode> & nodes);  // those with parameters
  void parameterChanged(const QString & node, const QString & name, const QVariant & value);  // by anyone
  void parametersAdded(const QString & node);  // Nav2 servers declare most of theirs when they are configured
  void statusChanged(const RobotStatus & status);

private:
  struct Impl;
  std::unique_ptr<Impl> d_;
};
