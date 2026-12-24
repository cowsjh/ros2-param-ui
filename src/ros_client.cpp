#include "ros_client.hpp"

#include <rmw/rmw.h>
#include <unistd.h>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <cmath>
#include <thread>

#include <lifecycle_msgs/srv/get_state.hpp>
#include <nav_msgs/msg/odometry.hpp>
#include <rcl_interfaces/msg/log.hpp>
#include <rcl_interfaces/msg/parameter_event.hpp>
#include <rcl_interfaces/srv/describe_parameters.hpp>
#include <rcl_interfaces/srv/get_parameters.hpp>
#include <rcl_interfaces/srv/list_parameters.hpp>
#include <rcl_interfaces/srv/set_parameters.hpp>
#include <rclcpp/rclcpp.hpp>
#include <tf2_msgs/msg/tf_message.hpp>
#include <sensor_msgs/msg/battery_state.hpp>
#include <sensor_msgs/msg/laser_scan.hpp>

using namespace std::chrono_literals;
using rcl_interfaces::msg::ParameterType;
using rcl_interfaces::msg::ParameterValue;
using T = Param::Type;

namespace {
constexpr int kAnswerMs = 8000;
constexpr int kStatusMs = 1000;

template<typename Vector>
QVariantList toList(const Vector & v)
{
  QVariantList out;
  for (const auto & x : v) {
    if constexpr (std::is_same_v<std::decay_t<decltype(x)>, std::string>) out << QString::fromStdString(x);
    else if constexpr (std::is_same_v<Vector, std::vector<int64_t>>) out << qlonglong(x);
    else if constexpr (std::is_same_v<Vector, std::vector<bool>>) out << bool(x);
    else out << x;
  }
  return out;
}

// false for a value this editor cannot hold.
bool readValue(const ParameterValue & v, Param & p)
{
  auto put = [&p](T type, const QVariant & value) { p.type = type; p.value = value; return true; };
  switch (v.type) {
    case ParameterType::PARAMETER_BOOL: return put(T::Bool, v.bool_value);
    case ParameterType::PARAMETER_INTEGER: return put(T::Int, qlonglong(v.integer_value));
    case ParameterType::PARAMETER_DOUBLE: return put(T::Double, v.double_value);
    case ParameterType::PARAMETER_STRING: return put(T::String, QString::fromStdString(v.string_value));
    case ParameterType::PARAMETER_BOOL_ARRAY: return put(T::BoolArray, toList(v.bool_array_value));
    case ParameterType::PARAMETER_INTEGER_ARRAY: return put(T::IntArray, toList(v.integer_array_value));
    case ParameterType::PARAMETER_DOUBLE_ARRAY: return put(T::DoubleArray, toList(v.double_array_value));
    case ParameterType::PARAMETER_STRING_ARRAY: return put(T::StringArray, toList(v.string_array_value));
    default: return false;
  }
}

ParameterValue writeValue(T type, const QVariant & value)
{
  ParameterValue v;
  const QVariantList list = value.toList();
  switch (type) {
    case T::Bool: v.type = ParameterType::PARAMETER_BOOL; v.bool_value = value.toBool(); break;
    case T::Int: v.type = ParameterType::PARAMETER_INTEGER; v.integer_value = value.toLongLong(); break;
    case T::Double: v.type = ParameterType::PARAMETER_DOUBLE; v.double_value = value.toDouble(); break;
    case T::String: v.type = ParameterType::PARAMETER_STRING; v.string_value = value.toString().toStdString(); break;
    case T::BoolArray:
      v.type = ParameterType::PARAMETER_BOOL_ARRAY;
      for (const auto & x : list) v.bool_array_value.push_back(x.toBool());
      break;
    case T::IntArray:
      v.type = ParameterType::PARAMETER_INTEGER_ARRAY;
      for (const auto & x : list) v.integer_array_value.push_back(x.toLongLong());
      break;
    case T::DoubleArray:
      v.type = ParameterType::PARAMETER_DOUBLE_ARRAY;
      for (const auto & x : list) v.double_array_value.push_back(x.toDouble());
      break;
    case T::StringArray:
      v.type = ParameterType::PARAMETER_STRING_ARRAY;
      for (const auto & x : list) v.string_array_value.push_back(x.toString().toStdString());
      break;
  }
  return v;
}

Param describe(const ParameterValue & value, const rcl_interfaces::msg::ParameterDescriptor & info)
{
  Param p;
  p.name = QString::fromStdString(info.name);
  p.readOnly = info.read_only;
  if (!readValue(value, p)) {
    p.readOnly = true;
    p.value = value.type == ParameterType::PARAMETER_BYTE_ARRAY ? QString("%1 bytes").arg(value.byte_array_value.size()) : QString("not set");
  }
  p.note = QString::fromStdString(info.description + (info.additional_constraints.empty() ? "" : " " + info.additional_constraints)).simplified();
  // A step of 0 means any value in the range: give the slider 100 steps.
  if (p.type == T::Double && !info.floating_point_range.empty()) {
    const auto & r = info.floating_point_range[0];
    if (r.to_value > r.from_value) p.range = Param::Range{r.from_value, r.to_value, r.step > 0 ? r.step : (r.to_value - r.from_value) / 100, true};
  }
  if (p.type == T::Int && !info.integer_range.empty()) {
    const auto & r = info.integer_range[0];
    if (r.to_value > r.from_value) p.range = Param::Range{double(r.from_value), double(r.to_value), std::max(1.0, double(r.step)), true};
  }
  return p;
}

// Package of a process of this machine: its program or script is in .../lib/<package>/.
QString packageOf(qint64 pid)
{
  QFile f(QString("/proc/%1/cmdline").arg(pid));
  if (!f.open(QIODevice::ReadOnly)) return {};
  static const QRegularExpression lib("/lib/([^/]+)/[^/]+$");
  for (const auto & arg : f.readAll().split('\0').mid(0, 2)) {
    const auto m = lib.match(QString::fromUtf8(arg));
    if (m.hasMatch()) return m.captured(1);
  }
  return {};
}

// "__node:=name" of the processes in this domain -> package. Nodes composed into a container are not found this way.
QMap<QString, QString> localPackages()
{
  QMap<QString, QString> out;
  for (const auto & pid : QDir("/proc").entryList({"[0-9]*"}, QDir::Dirs)) {
    QFile f("/proc/" + pid + "/cmdline");
    if (!f.open(QIODevice::ReadOnly)) continue;
    const QByteArray line = f.readAll();
    const QString package = line.contains("/lib/") ? packageOf(pid.toLongLong()) : QString();
    if (package.isEmpty()) continue;
    static const QRegularExpression given("__node:=([^\\0]+)");
    const auto m = given.match(QString::fromUtf8(line));
    const QString program = QString::fromUtf8(line.split('\0').value(line.split('\0').value(0).contains("/lib/" + package.toUtf8()) ? 0 : 1)).section('/', -1);
    out[m.hasMatch() ? m.captured(1) : program.section(".py", 0, 0)] = package;
  }
  return out;
}
}  // namespace

// Messages per second over the last few seconds, from the times they came in.
class Rate {
public:
  void add()
  {
    const auto now = Clock::now();
    std::lock_guard lock(mutex_);
    while (times_.size() > 2 && now - times_.front() > std::chrono::seconds(5)) times_.pop_front();
    times_.push_back(now);
  }
  double hz()
  {
    std::lock_guard lock(mutex_);
    if (times_.size() < 2) return 0;
    const std::chrono::duration<double> span = times_.back() - times_.front(), quiet = Clock::now() - times_.back();
    const double period = span.count() / double(times_.size() - 1);
    return quiet.count() > std::max(2.0, 2 * period) ? 0 : 1 / period;
  }

private:
  using Clock = std::chrono::steady_clock;
  std::mutex mutex_;
  std::deque<Clock::time_point> times_;
};

struct Frame {
  geometry_msgs::msg::TransformStamped last;
  bool fixed = false;
  Rate rate;
  std::chrono::steady_clock::time_point at;
};

struct RosClient::Impl {
  RosClient * q;
  rclcpp::Node::SharedPtr node;
  std::unique_ptr<rclcpp::executors::SingleThreadedExecutor> executor;  // needs rclcpp::init first
  std::thread thread;
  QTimer poll;
  std::map<std::string, rclcpp::ClientBase::SharedPtr> clients;
  std::vector<rclcpp::SubscriptionBase::SharedPtr> fixed;
  struct Followed { std::string topic; rclcpp::SubscriptionBase::SharedPtr from; };
  std::map<std::string, Followed> found;  // by message type
  std::vector<LiveNode> nodes;
  QMap<QString, QString> packages;
  RobotStatus status;
  Rate scans;
  std::mutex framesLock;
  std::map<QString, Frame> frames;
  std::vector<rclcpp::SubscriptionBase::SharedPtr> tf;
  QSet<QString> tfUsers;
  std::shared_ptr<Rate> measured;
  rclcpp::SubscriptionBase::SharedPtr measuring, onceFrom;
  int onceCall = 0;
  int tick = 0;

  template<typename F>
  void gui(F && f) { QMetaObject::invokeMethod(q, std::forward<F>(f), Qt::QueuedConnection); }

  // Calls a service; done runs once in the GUI thread, with null after kAnswerMs without an answer.
  template<typename Service>
  void call(const std::string & name, typename Service::Request::SharedPtr request,
    std::function<void(typename Service::Response::SharedPtr)> done)
  {
    auto & slot = clients[name];
    if (!slot) slot = node->create_client<Service>(name);
    auto client = std::static_pointer_cast<rclcpp::Client<Service>>(slot);
    auto once = std::make_shared<bool>(false);
    auto finish = [once, done](typename Service::Response::SharedPtr r) {
      if (std::exchange(*once, true)) return;
      done(r);
    };
    auto id = std::make_shared<std::optional<int64_t>>();
    QTimer::singleShot(kAnswerMs, q, [client, finish, once, id] {
      if (!*once && *id) client->remove_pending_request(**id);
      finish(nullptr);
    });
    // A request sent before the two sides have found each other is lost, so wait for that first.
    auto * ready = new QTimer(q);
    auto send = [this, client, request, finish, ready, once, id] {
      if (!*once && !client->service_is_ready()) return;
      ready->deleteLater();
      ready->stop();
      if (*once) return;
      *id = client->async_send_request(request, [this, finish](typename rclcpp::Client<Service>::SharedFuture f) {
        gui([finish, r = f.get()] { finish(r); });
      }).request_id;
    };
    QObject::connect(ready, &QTimer::timeout, q, send);
    ready->start(50);
  }

  // The first topic of a type, the usual name if there is one. lost: nobody publishes it any more.
  template<typename Message>
  void follow(const std::map<std::string, std::vector<std::string>> & topics, const std::string & type, const std::string & usual,
    std::function<void(const Message &, const std::string & topic)> got, std::function<void()> lost)
  {
    if (const auto it = found.find(type); it != found.end()) {
      if (node->count_publishers(it->second.topic)) return;
      found.erase(it);
      lost();
    }
    std::string topic;
    for (const auto & [name, types] : topics) {
      if (std::find(types.begin(), types.end(), type) == types.end() || !node->count_publishers(name)) continue;
      if (name == usual || topic.empty()) topic = name;
    }
    if (topic.empty()) return;
    found[type] = {topic, node->create_subscription<Message>(topic, rclcpp::SensorDataQoS().keep_last(1),
      [got, topic](const typename Message::ConstSharedPtr m) { got(*m, topic); })};
  }

  void look();
  void lookNodes(const std::map<std::string, std::vector<std::string>> & services);
};

bool RosClient::measure(const QString & topic, const QString & type)
{
  d_->measuring.reset();
  d_->measured.reset();
  if (topic.isEmpty()) return true;
  auto rate = std::make_shared<Rate>();
  try {
    // Best effort gets along with every publisher and never makes a reliable one wait for this program.
    d_->measuring = d_->node->create_generic_subscription(topic.toStdString(), type.toStdString(), rclcpp::QoS(200).best_effort(),
      [rate](std::shared_ptr<const rclcpp::SerializedMessage>) { rate->add(); });
  } catch (const std::exception &) {
    return false;
  }
  d_->measured = rate;
  return true;
}

void RosClient::once(const QString & topic, const QString & type, std::function<void(const FieldValues &, const QString &)> done)
{
  const int call = ++d_->onceCall;
  d_->onceFrom.reset();
  if (topic.isEmpty()) return;
  auto finish = [this, call, done](const FieldValues & values, const QString & error) {
    if (call != d_->onceCall) return;  // a second message, or no longer asked for
    ++d_->onceCall;
    d_->onceFrom.reset();
    done(values, error);
  };
  // As strict as all of the publishers allow, else a latched message (a map) would not come.
  const auto publishers = d_->node->get_publishers_info_by_topic(topic.toStdString());
  auto all = [&](auto is) { return !publishers.empty() && std::all_of(publishers.begin(), publishers.end(), is); };
  rclcpp::QoS qos(1);
  if (!all([](const auto & p) { return p.qos_profile().reliability() == rclcpp::ReliabilityPolicy::Reliable; })) qos.best_effort();
  if (all([](const auto & p) { return p.qos_profile().durability() == rclcpp::DurabilityPolicy::TransientLocal; })) qos.transient_local();
  try {
    auto got = std::make_shared<std::atomic<bool>>(false);
    d_->onceFrom = d_->node->create_generic_subscription(topic.toStdString(), type.toStdString(), qos,
      [this, finish, got, type = type.toStdString()](std::shared_ptr<const rclcpp::SerializedMessage> message) {
        if (got->exchange(true)) return;
        FieldValues values;
        QString error;
        try {
          values = readMessage(*message, type);
        } catch (const std::exception & e) {
          error = QString::fromUtf8(e.what());
        }
        d_->gui([finish, values, error] { finish(values, error); });
      });
  } catch (const std::exception & e) {
    finish({}, QString::fromUtf8(e.what()));
  }
}

double RosClient::measuredHz() const { return d_->measured ? d_->measured->hz() : 0; }

RosGraph RosClient::graph() const
{
  RosGraph g;
  auto & node = *d_->node;
  auto ends = [](const std::vector<rclcpp::TopicEndpointInfo> & all) {
    std::vector<RosGraph::End> result;
    for (const auto & e : all) {
      const QString ns = QString::fromStdString(e.node_namespace()), name = QString::fromStdString(e.node_name());
      if (name.startsWith("param_ui_")) continue;
      QStringList qos{e.qos_profile().reliability() == rclcpp::ReliabilityPolicy::Reliable ? "reliable" : "best effort"};
      if (e.qos_profile().durability() == rclcpp::DurabilityPolicy::TransientLocal) qos << "transient local";
      result.push_back({ns + (ns.endsWith('/') ? "" : "/") + name, qos.join(", ")});
    }
    return result;
  };
  for (const auto & [n, types] : node.get_topic_names_and_types()) {
    const QString name = QString::fromStdString(n), type = QString::fromStdString(types.front());
    const bool feedback = name.endsWith("/_action/feedback");
    if (name.contains("/_") && !feedback) continue;
    RosGraph::Item item{type, ends(node.get_publishers_info_by_topic(n)), ends(node.get_subscriptions_info_by_topic(n))};
    if (item.out.empty() && item.in.empty()) continue;  // only this program
    if (feedback) {
      item.type.remove(QRegularExpression("_FeedbackMessage$"));
      g.actions[name.chopped(int(strlen("/_action/feedback")))] = item;
    } else {
      g.topics[name] = item;
    }
  }
  for (const auto & full : node.get_node_names()) {
    const QString name = QString::fromStdString(full);
    if (name.section('/', -1).startsWith("param_ui_") || name.section('/', -1).startsWith('_')) continue;
    g.nodes[name] = true;
    const auto cut = full.rfind('/');
    try {
      for (const auto & [s, types] : node.get_service_names_and_types_by_node(full.substr(cut + 1), cut == 0 ? "/" : full.substr(0, cut))) {
        const QString service = QString::fromStdString(s), type = QString::fromStdString(types.front());
        if (service.contains("/_") || type.startsWith("rcl_interfaces/srv/") || type.startsWith("type_description_interfaces/")) continue;
        g.services[service].type = type;
        g.services[service].out.push_back({name, {}});
      }
    } catch (const std::exception &) {
      // it has just gone
    }
  }
  return g;
}

void RosClient::clearErrors()
{
  d_->status.errors.clear();
  emit statusChanged(d_->status);
}

std::shared_ptr<void> RosClient::watch(const QString & topic, const QString & type, std::function<void(double, const FieldValues &)> got)
{
  auto alive = std::make_shared<rclcpp::SubscriptionBase::SharedPtr>();
  try {
    *alive = d_->node->create_generic_subscription(topic.toStdString(), type.toStdString(), rclcpp::QoS(50).best_effort(),
      [this, got, weak = std::weak_ptr(alive), type = type.toStdString()](std::shared_ptr<const rclcpp::SerializedMessage> message) {
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        try {
          d_->gui([got, weak, seconds, values = readMessage(*message, type)] { if (weak.lock()) got(seconds, values); });
        } catch (const std::exception &) {
          // the page of the topic says why it cannot be read
        }
      });
  } catch (const std::exception &) {
    return nullptr;
  }
  return alive;
}

void RosClient::callService(const QString & name, const QString & type, const QString & yaml, int timeoutMs,
  std::function<void(const QString &, const QString &)> done)
{
  struct Call {
    std::shared_ptr<void> request;
    rclcpp::GenericClient::SharedPtr client;
    std::optional<int64_t> id;
    bool over = false;
  };
  auto call = std::make_shared<Call>();
  auto finish = [call, done](const QString & response, const QString & error) {
    if (std::exchange(call->over, true)) return;
    if (call->id) call->client->remove_pending_request(*call->id);
    done(response, error);
  };
  try {
    call->request = makeMessage(type.toStdString(), yaml);
    call->client = d_->node->create_generic_client(name.toStdString(), type.toStdString());
  } catch (const std::exception & e) {
    return finish({}, QString::fromUtf8(e.what()));
  }
  QTimer::singleShot(timeoutMs, this, [finish, call] {
    finish({}, call->id ? tr("No answer in time. The call may still have had its effect.") : tr("The service is not there"));
  });
  auto * ready = new QTimer(this);
  connect(ready, &QTimer::timeout, this, [this, call, finish, ready, type = type.toStdString()] {
    if (!call->over && !call->client->service_is_ready()) return;
    ready->stop();
    ready->deleteLater();
    if (call->over) return;
    call->id = call->client->async_send_request(call->request.get(), [this, finish, type](rclcpp::GenericClient::SharedFuture f) {
      const QString text = responseYaml(type, f.get().get());
      d_->gui([finish, text] { finish(text, {}); });
    }).request_id;
  });
  ready->start(50);
}

void RosClient::publish(const QString & topic, const QString & type, const QString & yaml, std::function<void(int, const QString &)> done)
{
  rclcpp::GenericPublisher::SharedPtr publisher;
  try {
    makeMessage(type.toStdString(), yaml);  // to find mistakes before anything is created
    rclcpp::QoS qos(10);  // reliable, so every subscriber takes it
    const auto all = d_->node->get_subscriptions_info_by_topic(topic.toStdString());
    if (std::any_of(all.begin(), all.end(), [](const auto & s) { return s.qos_profile().durability() == rclcpp::DurabilityPolicy::TransientLocal; }))
      qos.transient_local();
    publisher = d_->node->create_generic_publisher(topic.toStdString(), type.toStdString(), qos);
  } catch (const std::exception & e) {
    return done(0, QString::fromUtf8(e.what()));
  }
  // Sent before the two sides have found each other it would be lost.
  auto * ready = new QTimer(this);
  auto tries = std::make_shared<int>(0);
  connect(ready, &QTimer::timeout, this, [=, this] {
    const size_t want = d_->node->count_subscribers(topic.toStdString()), have = publisher->get_subscription_count();
    if (++*tries < 40 && (have == 0 || have < want)) return;
    ready->stop();
    ready->deleteLater();
    if (have == 0) return done(0, tr("Nobody subscribes to %1").arg(topic));
    publisher->publish(serialize(type.toStdString(), makeMessage(type.toStdString(), yaml).get()));  // made now for "now"
    QTimer::singleShot(1000, this, [publisher] {});  // it has to live until the message is out
    done(int(have), {});
  });
  ready->start(50);
}

void RosClient::lifecycleState(const QString & node, std::function<void(const QString &)> done)
{
  using lifecycle_msgs::srv::GetState;
  d_->call<GetState>(node.toStdString() + "/get_state", std::make_shared<GetState::Request>(),
    [done](GetState::Response::SharedPtr r) { done(r ? QString::fromStdString(r->current_state.label) : QString()); });
}

void RosClient::followTransforms(const QString & who, bool wanted)
{
  if (wanted) d_->tfUsers << who;
  else d_->tfUsers.remove(who);
  const bool on = !d_->tfUsers.isEmpty();
  if (on != d_->tf.empty()) return;
  d_->tf.clear();
  if (!on) return;
  {
    std::lock_guard lock(d_->framesLock);
    d_->frames.clear();
  }
  auto take = [this](const tf2_msgs::msg::TFMessage & m, bool fixed) {
    std::lock_guard lock(d_->framesLock);
    for (const auto & t : m.transforms) {
      Frame & f = d_->frames[QString::fromStdString(t.child_frame_id)];
      f.last = t;
      f.fixed = fixed;
      f.at = std::chrono::steady_clock::now();
      f.rate.add();
    }
  };
  using Message = tf2_msgs::msg::TFMessage::ConstSharedPtr;
  d_->tf.push_back(d_->node->create_subscription<tf2_msgs::msg::TFMessage>("/tf", rclcpp::QoS(200).best_effort(), [take](const Message m) { take(*m, false); }));
  d_->tf.push_back(d_->node->create_subscription<tf2_msgs::msg::TFMessage>("/tf_static", rclcpp::QoS(200).transient_local(), [take](const Message m) { take(*m, true); }));
}

RosClient::Transforms RosClient::transforms() const
{
  Transforms result;
  std::lock_guard lock(d_->framesLock);
  for (auto & [child, f] : d_->frames) {
    Transform t;
    t.parent = QString::fromStdString(f.last.header.frame_id);
    t.fixed = f.fixed;
    const auto & p = f.last.transform.translation;
    const auto & q = f.last.transform.rotation;
    t.xyz[0] = p.x, t.xyz[1] = p.y, t.xyz[2] = p.z;
    constexpr double degrees = 180 / M_PI;
    t.rpy[0] = degrees * std::atan2(2 * (q.w * q.x + q.y * q.z), 1 - 2 * (q.x * q.x + q.y * q.y));
    t.rpy[1] = degrees * std::asin(std::clamp(2 * (q.w * q.y - q.z * q.x), -1.0, 1.0));
    t.rpy[2] = degrees * std::atan2(2 * (q.w * q.z + q.x * q.y), 1 - 2 * (q.y * q.y + q.z * q.z));
    t.hz = f.rate.hz();
    t.age = std::chrono::duration<double>(std::chrono::steady_clock::now() - f.at).count();
    result[child] = t;
  }
  return result;
}

bool RosClient::thisMachineOnly()
{
  const QByteArray range = qgetenv("ROS_AUTOMATIC_DISCOVERY_RANGE");
  return (range == "LOCALHOST" || range == "OFF") && qEnvironmentVariableIsEmpty("ROS_STATIC_PEERS");
}

RosClient::RosClient(QObject * parent) : QObject(parent), d_(new Impl)
{
  d_->q = this;
  if (!rclcpp::ok()) rclcpp::init(0, nullptr, rclcpp::InitOptions(), rclcpp::SignalHandlerOptions::None);
  auto options = rclcpp::NodeOptions().start_parameter_services(false).start_parameter_event_publisher(true).enable_rosout(false);
  d_->node = std::make_shared<rclcpp::Node>("param_ui_" + std::to_string(getpid()), options);

  d_->fixed.push_back(d_->node->create_subscription<rcl_interfaces::msg::ParameterEvent>("/parameter_events", rclcpp::ParameterEventsQoS(),
    [this](const rcl_interfaces::msg::ParameterEvent::ConstSharedPtr e) {
      if (!e->new_parameters.empty() || !e->deleted_parameters.empty())
        d_->gui([this, node = QString::fromStdString(e->node)] { emit parametersAdded(node); });
      for (const auto & c : e->changed_parameters) {
        Param p;
        if (!readValue(c.value, p)) continue;
        d_->gui([this, node = QString::fromStdString(e->node), name = QString::fromStdString(c.name), v = p.value] {
          emit parameterChanged(node, name, v);
        });
      }
    }));
  d_->fixed.push_back(d_->node->create_subscription<rcl_interfaces::msg::Log>("/rosout", rclcpp::QoS(100),
    [this](const rcl_interfaces::msg::Log::ConstSharedPtr m) {
      if (m->level < rcl_interfaces::msg::Log::ERROR) return;
      d_->gui([this, at = qint64(m->stamp.sec), text = QString::fromStdString(m->name + ": " + m->msg)] {
        d_->status.errors << QDateTime::fromSecsSinceEpoch(at).toString("HH:mm:ss  ") + text;
        if (d_->status.errors.size() > 500) d_->status.errors.removeFirst();
      });
    }));

  d_->executor = std::make_unique<rclcpp::executors::SingleThreadedExecutor>();
  d_->executor->add_node(d_->node);
  d_->thread = std::thread([this] { d_->executor->spin(); });
  connect(&d_->poll, &QTimer::timeout, this, [this] { d_->look(); });
  d_->poll.start(kStatusMs);
}

RosClient::~RosClient()
{
  d_->executor->cancel();
  if (d_->thread.joinable()) d_->thread.join();
}

void RosClient::Impl::look()
{
  const auto topics = node->get_topic_names_and_types();
  const auto services = node->get_service_names_and_types();
  lookNodes(services);

  follow<sensor_msgs::msg::BatteryState>(topics, "sensor_msgs/msg/BatteryState", "/battery_state", [this](const auto & m, const auto &) {
    gui([this, v = double(m.voltage)] { status.battery = v; });
  }, [this] { status.battery.reset(); });
  follow<nav_msgs::msg::Odometry>(topics, "nav_msgs/msg/Odometry", "/odom", [this](const auto & m, const auto &) {
    gui([this, v = std::hypot(m.twist.twist.linear.x, m.twist.twist.linear.y)] { status.speed = v; });
  }, [this] { status.speed.reset(); });
  follow<sensor_msgs::msg::LaserScan>(topics, "sensor_msgs/msg/LaserScan", "/scan", [this](const auto &, const auto & topic) {
    scans.add();
    gui([this, topic] { status.scanTopic = QString::fromStdString(topic); });
  }, [this] { status.scanTopic.clear(), status.scan.reset(); });
  if (!status.scanTopic.isEmpty()) status.scan = scans.hz();

  const std::string nav = "/bt_navigator/get_state";
  if (!services.count(nav) || !node->count_services(nav)) status.nav.clear();
  else if (tick % 3 == 0)
    call<lifecycle_msgs::srv::GetState>(nav, std::make_shared<lifecycle_msgs::srv::GetState::Request>(),
      [this](auto r) { status.nav = r ? QString::fromStdString(r->current_state.label) : QString("no answer"); });
  ++tick;
  emit q->statusChanged(status);
}

void RosClient::Impl::lookNodes(const std::map<std::string, std::vector<std::string>> & services)
{
  // Fast DDS puts a machine id into bytes 2-3 of every endpoint id, so a node elsewhere can be told from one here.
  const bool fast = std::string(rmw_get_implementation_identifier()).find("fastrtps") != std::string::npos;
  std::map<std::string, std::array<uint8_t, 2>> machine;
  std::map<std::string, QByteArray> ids;
  for (const auto & e : node->get_publishers_info_by_topic("/parameter_events")) {
    const auto & gid = e.endpoint_gid();
    const std::string name = (e.node_namespace() == "/" ? "" : e.node_namespace()) + "/" + e.node_name();
    const QByteArray id(reinterpret_cast<const char *>(gid.data()), qsizetype(gid.size()));
    if (QByteArray & known = ids[name]; known.isEmpty() || id < known) known = id;  // of two with one name always the same
    if (fast) machine[name] = {gid[2], gid[3]};
  }
  const auto own = machine.find(node->get_fully_qualified_name());

  const std::string suffix = "/list_parameters";
  std::vector<LiveNode> now;
  bool unknown = false;
  for (const auto & [name, types] : services) {
    if (name.size() <= suffix.size() || name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0) continue;
    if (types.empty() || types[0] != "rcl_interfaces/srv/ListParameters") continue;
    if (!node->count_services(name)) continue;  // only clients are left, such as the ones here: the node has gone
    const std::string full = name.substr(0, name.size() - suffix.size());
    const std::string last = full.substr(full.rfind('/') + 1);
    if (last.empty() || last[0] == '_' || last.rfind("param_ui_", 0) == 0 || last.rfind("launch_ros_", 0) == 0) continue;
    LiveNode n;
    n.name = QString::fromStdString(full);
    if (const auto id = ids.find(full); id != ids.end()) n.id = id->second;
    const auto m = machine.find(full);
    n.remote = fast ? own != machine.end() && m != machine.end() && m->second != own->second : !thisMachineOnly();
    if (!n.remote) n.package = packages.value(QString::fromStdString(last));
    unknown |= !n.remote && n.package.isEmpty();
    now.push_back(n);
  }
  auto equal = [](const LiveNode & a, const LiveNode & b) { return a.name == b.name && a.package == b.package && a.remote == b.remote && a.id == b.id; };
  if (std::equal(now.begin(), now.end(), nodes.begin(), nodes.end(), equal)) return;
  if (unknown) {
    packages = localPackages();
    for (auto & n : now)
      if (!n.remote) n.package = packages.value(n.name.section('/', -1));
  }
  nodes = now;
  emit q->nodesChanged(nodes);
}

void RosClient::load(const QString & node, std::function<void(const std::vector<Param> &, const QString &)> done)
{
  using namespace rcl_interfaces::srv;
  const std::string base = node.toStdString();
  const QString silent = tr("%1 does not answer").arg(node);
  d_->call<ListParameters>(base + "/list_parameters", std::make_shared<ListParameters::Request>(), [=, this](ListParameters::Response::SharedPtr list) {
    if (!list) return done({}, silent);
    auto ask = std::make_shared<GetParameters::Request>();
    ask->names = list->result.names;
    d_->call<GetParameters>(base + "/get_parameters", ask, [=, this](GetParameters::Response::SharedPtr values) {
      if (!values) return done({}, silent);
      auto info = std::make_shared<DescribeParameters::Request>();
      info->names = ask->names;
      d_->call<DescribeParameters>(base + "/describe_parameters", info, [=](DescribeParameters::Response::SharedPtr descriptors) {
        if (!descriptors) return done({}, silent);
        // An undeclared name in the list makes the whole answer empty.
        if (values->values.size() != ask->names.size() || descriptors->descriptors.size() != ask->names.size())
          return done({}, tr("%1 changed its parameters while they were read").arg(node));
        std::vector<Param> params;
        for (size_t i = 0; i < ask->names.size(); ++i) {
          params.push_back(describe(values->values[i], descriptors->descriptors[i]));
          params.back().name = QString::fromStdString(ask->names[i]);
        }
        std::sort(params.begin(), params.end(), [](const auto & a, const auto & b) { return a.name < b.name; });
        done(params, {});
      });
    });
  });
}

void RosClient::set(const QString & node, const Param & param, const QVariant & value, std::function<void(const QString &)> done)
{
  using rcl_interfaces::srv::SetParameters;
  auto request = std::make_shared<SetParameters::Request>();
  request->parameters.resize(1);
  request->parameters[0].name = param.name.toStdString();
  request->parameters[0].value = writeValue(param.type, value);
  d_->call<SetParameters>(node.toStdString() + "/set_parameters", request, [done, node](SetParameters::Response::SharedPtr r) {
    if (!r) return done(tr("No answer from the node: the value may or may not be set"));
    if (r->results.empty()) return done(tr("The node refused the value"));
    const auto & result = r->results[0];
    if (result.successful) return done({});
    done(result.reason.empty() ? tr("The node refused the value") : QString::fromStdString(result.reason));
  });
}
