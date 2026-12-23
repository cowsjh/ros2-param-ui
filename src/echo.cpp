#include "echo.hpp"

#include <QObject>

#include <algorithm>
#include <builtin_interfaces/msg/time.hpp>
#include <charconv>
#include <chrono>
#include <mutex>
#include <rclcpp/serialization.hpp>
#include <rclcpp/typesupport_helpers.hpp>
#include <rosidl_typesupport_introspection_cpp/field_types.hpp>
#include <rosidl_typesupport_introspection_cpp/message_introspection.hpp>
#include <rosidl_typesupport_introspection_cpp/service_introspection.hpp>
#include <stdexcept>
#include <utility>
#include <vector>
#include <yaml-cpp/yaml.h>

namespace {
namespace ros = rosidl_typesupport_introspection_cpp;

template<typename T>
QString number(const void * at)
{
  const T value = *static_cast<const T *>(at);
  if constexpr (std::is_floating_point_v<T>) {
    char text[64];
    const auto end = std::to_chars(text, text + sizeof(text), value).ptr;  // as short as it can be without losing any
    return QString::fromLatin1(text, end - text);
  } else {
    return QString::number(value);
  }
}

QString quoted(QString s)
{
  if (s.size() > 500) s = s.left(500) + "…";
  return '"' + s.replace('\n', "\\n") + '"';
}

QString plain(uint8_t type, const void * at)
{
  switch (type) {
    case ros::ROS_TYPE_FLOAT: return number<float>(at);
    case ros::ROS_TYPE_DOUBLE: return number<double>(at);
    case ros::ROS_TYPE_BOOLEAN: return *static_cast<const bool *>(at) ? "true" : "false";
    case ros::ROS_TYPE_CHAR:
    case ros::ROS_TYPE_OCTET:
    case ros::ROS_TYPE_UINT8: return number<uint8_t>(at);
    case ros::ROS_TYPE_INT8: return number<int8_t>(at);
    case ros::ROS_TYPE_UINT16: return number<uint16_t>(at);
    case ros::ROS_TYPE_INT16: return number<int16_t>(at);
    case ros::ROS_TYPE_UINT32: return number<uint32_t>(at);
    case ros::ROS_TYPE_INT32: return number<int32_t>(at);
    case ros::ROS_TYPE_UINT64: return number<uint64_t>(at);
    case ros::ROS_TYPE_INT64: return number<int64_t>(at);
    case ros::ROS_TYPE_STRING: return quoted(QString::fromStdString(*static_cast<const std::string *>(at)));
    case ros::ROS_TYPE_WSTRING: return quoted(QString::fromStdU16String(*static_cast<const std::u16string *>(at)));
    default: return "?";
  }
}

// Room for one plain value of any type.
struct Slot {
  std::string s;
  std::u16string w;
  alignas(std::max_align_t) uint8_t raw[16];
  void * at(uint8_t type) { return type == ros::ROS_TYPE_STRING ? static_cast<void *>(&s) : type == ros::ROS_TYPE_WSTRING ? static_cast<void *>(&w) : raw; }
};

void walk(const void * message, const ros::MessageMembers & type, const QString & prefix, bool list, FieldValues & out)
{
  for (uint32_t i = 0; i < type.member_count_; ++i) {
    const auto & m = type.members_[i];
    const void * at = static_cast<const uint8_t *>(message) + m.offset_;
    const QString path = prefix + QString::fromUtf8(m.name_);
    const auto * inner = m.type_id_ == ros::ROS_TYPE_MESSAGE ? static_cast<const ros::MessageMembers *>(m.members_->data) : nullptr;
    if (!m.is_array_) {
      if (inner) {
        walk(at, *inner, path + ".", list, out);
        continue;
      }
      auto & v = out[path];
      v.list = list;
      if (v.count++ < FieldValue::kKept) v.first << plain(m.type_id_, at);
      continue;
    }
    const size_t size = m.array_size_ && !m.is_upper_bound_ ? m.array_size_ : m.size_function(at);
    const size_t shown = std::min<size_t>(size, FieldValue::kKept);
    if (inner) {
      for (size_t k = 0; k < shown; ++k) walk(m.get_const_function(at, k), *inner, path + ".", true, out);
      out[path].first = {QObject::tr("%1 items").arg(size)};
      out[path].count = 1;
      continue;
    }
    auto & v = out[path];
    v.list = true;
    v.count += qsizetype(size);
    // Copied out one by one: a vector<bool> has no addresses to point at.
    Slot slot;
    void * to = slot.at(m.type_id_);
    for (size_t k = 0; k < shown && v.first.size() < FieldValue::kKept; ++k) {
      m.fetch_function(at, k, to);
      v.first << plain(m.type_id_, to);
    }
  }
}
struct Type {
  const ros::MessageMembers * message = nullptr;  // of a service: its request
  const ros::MessageMembers * response = nullptr;
  const rosidl_message_type_support_t * support = nullptr;  // for (de)serializing a message
};

// Libraries stay loaded: messages, publishers and clients point into them.
const Type & typeOf(const std::string & name)
{
  static std::mutex mutex;
  static std::map<std::string, Type> types;
  static std::vector<std::shared_ptr<rcpputils::SharedLibrary>> libraries;
  std::lock_guard lock(mutex);
  if (const auto it = types.find(name); it != types.end()) return it->second;
  const char * const plain = "rosidl_typesupport_cpp", * const details = "rosidl_typesupport_introspection_cpp";
  auto load = [&](const char * which) -> rcpputils::SharedLibrary & { return *libraries.emplace_back(rclcpp::get_typesupport_library(name, which)); };
  Type t;
  if (name.find("/srv/") != std::string::npos) {
    const auto * s = static_cast<const ros::ServiceMembers *>(rclcpp::get_service_typesupport_handle(name, details, load(details))->data);
    // The parts of a service point at generic handles until they are asked for the introspection ones.
    t.message = s->request_members_;
    t.response = s->response_members_;
  } else {
    t.message = static_cast<const ros::MessageMembers *>(rclcpp::get_message_typesupport_handle(name, details, load(details))->data);
    t.support = rclcpp::get_message_typesupport_handle(name, plain, load(plain));
  }
  return types[name] = t;
}

std::shared_ptr<void> create(const ros::MessageMembers & type)
{
  auto * at = new std::max_align_t[type.size_of_ / sizeof(std::max_align_t) + 1];
  type.init_function(at, rosidl_runtime_cpp::MessageInitialization::ALL);
  return {static_cast<void *>(at), [&type](void * p) {
    type.fini_function(p);
    delete[] static_cast<std::max_align_t *>(p);
  }};
}

const ros::MessageMembers * inside(const ros::MessageMember & m)
{
  return m.type_id_ == ros::ROS_TYPE_MESSAGE ? static_cast<const ros::MessageMembers *>(m.members_->data) : nullptr;
}

bool isTime(const ros::MessageMembers & type)
{
  return std::string(type.message_namespace_) == "builtin_interfaces::msg" && std::string(type.message_name_) == "Time";
}

bool isPadding(const ros::MessageMember & m) { return std::string(m.name_) == "structure_needs_at_least_one_member"; }

QString yamlValue(uint8_t type, const void * at)
{
  if (type == ros::ROS_TYPE_STRING || type == ros::ROS_TYPE_WSTRING) {
    QString s = type == ros::ROS_TYPE_STRING ? QString::fromStdString(*static_cast<const std::string *>(at)) : QString::fromStdU16String(*static_cast<const std::u16string *>(at));
    return '"' + s.replace('\\', "\\\\").replace('"', "\\\"").replace('\n', "\\n") + '"';
  }
  const QString text = plain(type, at);
  return text == "inf" ? ".inf" : text == "-inf" ? "-.inf" : text.contains("nan") ? ".nan" : text;
}

QString print(const void * message, const ros::MessageMembers & type, int depth, bool example)
{
  QString out;
  const QString indent(depth * 2, ' ');
  for (uint32_t i = 0; i < type.member_count_; ++i) {
    const auto & m = type.members_[i];
    if (isPadding(m)) continue;
    const void * at = static_cast<const uint8_t *>(message) + m.offset_;
    const auto * inner = inside(m);
    out += indent + m.name_ + ":";
    if (!m.is_array_) {
      if (!inner) out += " " + yamlValue(m.type_id_, at) + "\n";
      else if (example && isTime(*inner)) out += " now\n";
      else {
        const QString text = print(at, *inner, depth + 1, example);
        out += text.isEmpty() ? " {}\n" : "\n" + text;
      }
      continue;
    }
    const size_t size = m.array_size_ && !m.is_upper_bound_ ? m.array_size_ : m.size_function(at);
    if (!inner || size == 0) {
      QStringList all;
      Slot slot;
      for (size_t k = 0; !inner && k < size; ++k) {
        m.fetch_function(at, k, slot.at(m.type_id_));
        all << yamlValue(m.type_id_, slot.at(m.type_id_));
      }
      out += " [" + all.join(", ") + "]\n";
      continue;
    }
    out += "\n";
    for (size_t k = 0; k < size; ++k) {
      QString text = print(m.get_const_function(at, k), *inner, depth + 1, example);
      out += text.isEmpty() ? indent + "- {}\n" : text.replace(depth * 2, 1, '-');
    }
  }
  return out;
}

template<typename T>
void whole(const YAML::Node & n, void * to)
{
  const auto number = n.as<long long>();  // not as<T>(): that takes a byte for a letter
  if (!std::in_range<T>(number)) throw std::runtime_error("is out of range");
  *static_cast<T *>(to) = T(number);
}

void take(uint8_t type, const YAML::Node & n, void * to)
{
  if (!n.IsScalar()) throw std::runtime_error("needs a single value");
  switch (type) {
    case ros::ROS_TYPE_FLOAT: *static_cast<float *>(to) = n.as<float>(); break;
    case ros::ROS_TYPE_DOUBLE: *static_cast<double *>(to) = n.as<double>(); break;
    case ros::ROS_TYPE_BOOLEAN: *static_cast<bool *>(to) = n.as<bool>(); break;
    case ros::ROS_TYPE_CHAR:
    case ros::ROS_TYPE_OCTET:
    case ros::ROS_TYPE_UINT8: whole<uint8_t>(n, to); break;
    case ros::ROS_TYPE_INT8: whole<int8_t>(n, to); break;
    case ros::ROS_TYPE_UINT16: whole<uint16_t>(n, to); break;
    case ros::ROS_TYPE_INT16: whole<int16_t>(n, to); break;
    case ros::ROS_TYPE_UINT32: whole<uint32_t>(n, to); break;
    case ros::ROS_TYPE_INT32: whole<int32_t>(n, to); break;
    case ros::ROS_TYPE_UINT64: *static_cast<uint64_t *>(to) = n.as<unsigned long long>(); break;
    case ros::ROS_TYPE_INT64: whole<int64_t>(n, to); break;
    case ros::ROS_TYPE_STRING: *static_cast<std::string *>(to) = n.as<std::string>(); break;
    case ros::ROS_TYPE_WSTRING: *static_cast<std::u16string *>(to) = QString::fromStdString(n.as<std::string>()).toStdU16String(); break;
    default: throw std::runtime_error("has a type this program cannot write");
  }
}

void fill(void * message, const ros::MessageMembers & type, const YAML::Node & node, const std::string & path)
{
  if (!node.IsDefined() || node.IsNull()) return;
  if (isTime(type) && node.IsScalar() && node.Scalar() == "now") {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto s = std::chrono::duration_cast<std::chrono::seconds>(now);
    auto & t = *static_cast<builtin_interfaces::msg::Time *>(message);
    t.sec = int32_t(s.count());
    t.nanosec = uint32_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now - s).count());
    return;
  }
  if (!node.IsMap()) throw std::runtime_error((path.empty() ? "The message" : path) + " needs fields, \"name: value\"");
  for (const auto & kv : node) {
    const std::string name = kv.first.as<std::string>(), full = path.empty() ? name : path + "." + name;
    const auto * end = type.members_ + type.member_count_;
    const auto * m = std::find_if(type.members_, end, [&](const auto & x) { return name == x.name_; });
    if (m == end) throw std::runtime_error("There is no field " + full);
    void * at = static_cast<uint8_t *>(message) + m->offset_;
    const auto * inner = inside(*m);
    if (inner && !m->is_array_) {
      fill(at, *inner, kv.second, full);
      continue;
    }
    std::string where = full;
    try {
      if (!m->is_array_) {
        take(m->type_id_, kv.second, at);
        continue;
      }
      if (!kv.second.IsSequence()) throw std::runtime_error("needs a list, [a, b]");
      const size_t size = kv.second.size();
      const bool fixed = m->array_size_ && !m->is_upper_bound_;
      if (fixed ? size != m->array_size_ : m->is_upper_bound_ && size > m->array_size_)
        throw std::runtime_error("needs " + std::string(fixed ? "" : "at most ") + std::to_string(m->array_size_) + " values");
      if (!fixed) m->resize_function(at, size);
      Slot slot;
      for (size_t k = 0; k < size; ++k) {
        where = full + "[" + std::to_string(k) + "]";
        if (inner) {
          fill(m->get_function(at, k), *inner, kv.second[k], where);
          continue;
        }
        take(m->type_id_, kv.second[k], slot.at(m->type_id_));
        m->assign_function(at, k, slot.at(m->type_id_));
      }
    } catch (const YAML::Exception &) {
      throw std::runtime_error(where + " has a value of the wrong type");
    } catch (const std::runtime_error & e) {
      const std::string why = e.what();
      const bool said = why.rfind("There is", 0) == 0 || why.rfind(full, 0) == 0;
      throw std::runtime_error(said ? why : where + " " + why);
    }
  }
}
}  // namespace

QString FieldValue::text(qsizetype most) const
{
  if (!list) return first.value(0);
  const QString shown = first.mid(0, most).join(", ");
  return count > std::min(most, first.size()) ? "[" + shown + ", …] " + QObject::tr("%1 values").arg(count) : "[" + shown + "]";
}

FieldValues readMessage(const rclcpp::SerializedMessage & message, const std::string & type)
{
  const Type & t = typeOf(type);
  const auto data = create(*t.message);
  rclcpp::SerializationBase(t.support).deserialize_message(&message, data.get());
  FieldValues result;
  walk(data.get(), *t.message, {}, false, result);
  return result;
}

rclcpp::SerializedMessage serialize(const std::string & type, const void * message)
{
  rclcpp::SerializedMessage result;
  rclcpp::SerializationBase(typeOf(type).support).serialize_message(message, &result);
  return result;
}

QString exampleYaml(const std::string & type)
{
  const Type & t = typeOf(type);
  return print(create(*t.message).get(), *t.message, 0, true);
}

QString responseYaml(const std::string & type, const void * response)
{
  return print(response, *typeOf(type).response, 0, false);
}

std::shared_ptr<void> makeMessage(const std::string & type, const QString & yaml)
{
  const Type & t = typeOf(type);
  const auto data = create(*t.message);
  YAML::Node node;
  try {
    node = YAML::Load(yaml.toStdString());
  } catch (const YAML::Exception & e) {
    throw std::runtime_error("Not YAML: " + e.msg + " in line " + std::to_string(e.mark.line + 1));
  }
  fill(data.get(), *t.message, node, "");
  return data;
}
