#pragma once
#include <QMap>
#include <QObject>
#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "echo.hpp"
#include "param.hpp"

struct LiveNode {
  QString name;  // with namespace, "/controller_server"
  QString package;  // of its process; empty when it runs elsewhere
  bool remote = false;  // on another machine
  QByteArray id;  // another one after a restart; empty when not known yet
};

struct RobotStatus {
  std::optional<double> battery;  // V
  std::optional<double> speed;  // m/s, from odometry
  std::optional<double> scan;  // Hz
  QString scanTopic;
  QString nav;  // lifecycle state of bt_navigator, empty without Nav2
  QStringList errors;  // ERROR and FATAL lines on /rosout since the start: "19:34:05  node: text", at most 500
};

// Who talks to whom. Parameter services and the parts an action consists of are left out.
struct RosGraph {
  struct End { QString node, qos; };
  struct Item { QString type; std::vector<End> out, in; };  // out: publishers or servers; in: subscribers, for an action its clients
  std::map<QString, Item> topics, services, actions;
  std::map<QString, bool> nodes;
};

// The ROS side: one node on ROS_DOMAIN_ID with its own thread. All signals and callbacks arrive in the GUI thread.
class RosClient : public QObject {
  Q_OBJECT
public:
  explicit RosClient(QObject * parent = nullptr);
  ~RosClient() override;

  RosGraph graph() const;
  bool measure(const QString & topic, const QString & type);  // the one topic measuredHz() is about; empty: none
  double measuredHz() const;
  // The next message, or the last one of a latched topic. A newer call, or one with an empty topic, drops the older.
  void once(const QString & topic, const QString & type, std::function<void(const FieldValues &, const QString & error)> done);
  void clearErrors();
  // Every message until the returned handle is dropped; got runs in the GUI thread, seconds is the arrival time. Null: unknown type.
  std::shared_ptr<void> watch(const QString & topic, const QString & type, std::function<void(double seconds, const FieldValues &)> got);
  void callService(const QString & name, const QString & type, const QString & yaml, int timeoutMs,
    std::function<void(const QString & response, const QString & error)> done);
  void publish(const QString & topic, const QString & type, const QString & yaml, std::function<void(int receivers, const QString & error)> done);
  void lifecycleState(const QString & node, std::function<void(const QString & state)> done);  // empty: no answer

  struct Transform {
    QString parent;
    bool fixed = false;  // from /tf_static
    double xyz[3] = {}, rpy[3] = {};  // m, degrees
    double hz = 0, age = 0;  // s since the last one
  };
  using Transforms = std::map<QString, Transform>;  // by child frame
  void followTransforms(const QString & who, bool on);  // received while anyone wants them
  Transforms transforms() const;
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
