#include "echo.hpp"

#include <QObject>

#include <charconv>
#include <memory>
#include <rclcpp/serialization.hpp>
#include <rclcpp/typesupport_helpers.hpp>
#include <rosidl_typesupport_introspection_cpp/field_types.hpp>
#include <rosidl_typesupport_introspection_cpp/message_introspection.hpp>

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
    std::string s;
    std::u16string w;
    alignas(std::max_align_t) uint8_t raw[16];
    void * to = m.type_id_ == ros::ROS_TYPE_STRING ? static_cast<void *>(&s) : m.type_id_ == ros::ROS_TYPE_WSTRING ? static_cast<void *>(&w) : raw;
    for (size_t k = 0; k < shown && v.first.size() < FieldValue::kKept; ++k) {
      m.fetch_function(at, k, to);
      v.first << plain(m.type_id_, to);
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
  const auto library = rclcpp::get_typesupport_library(type, "rosidl_typesupport_cpp");
  const auto details = rclcpp::get_typesupport_library(type, "rosidl_typesupport_introspection_cpp");
  const auto & members = *static_cast<const ros::MessageMembers *>(
    rclcpp::get_message_typesupport_handle(type, "rosidl_typesupport_introspection_cpp", *details)->data);
  const rclcpp::SerializationBase serialization(rclcpp::get_message_typesupport_handle(type, "rosidl_typesupport_cpp", *library));

  const auto storage = std::make_unique<std::max_align_t[]>(members.size_of_ / sizeof(std::max_align_t) + 1);
  void * at = storage.get();
  members.init_function(at, rosidl_runtime_cpp::MessageInitialization::ALL);
  const std::unique_ptr<void, void (*)(void *)> end(at, members.fini_function);
  serialization.deserialize_message(&message, at);
  FieldValues result;
  walk(at, members, {}, false, result);
  return result;
}
