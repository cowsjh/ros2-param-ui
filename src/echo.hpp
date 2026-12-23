#pragma once
#include <QString>
#include <QStringList>
#include <map>
#include <memory>
#include <rclcpp/serialized_message.hpp>

// What one field of a received message holds. A field inside an array of messages has one value per element.
struct FieldValue {
  QStringList first;  // at most kKept
  qsizetype count = 0;
  bool list = false;
  static constexpr qsizetype kKept = 1000;
  QString text(qsizetype most) const;
};
using FieldValues = std::map<QString, FieldValue>;  // by path, "header.stamp.sec"

// All of these throw std::runtime_error, with a reason for the user, when the type is not installed on this PC or the
// YAML does not fit it. type: "geometry_msgs/msg/Twist", or a service: then a message is its request.
FieldValues readMessage(const rclcpp::SerializedMessage & message, const std::string & type);

QString exampleYaml(const std::string & type);  // every field with its default; a time is "now"
std::shared_ptr<void> makeMessage(const std::string & type, const QString & yaml);  // fields left out keep their default
rclcpp::SerializedMessage serialize(const std::string & type, const void * message);
QString responseYaml(const std::string & type, const void * response);
