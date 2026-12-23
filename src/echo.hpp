#pragma once
#include <QString>
#include <QStringList>
#include <map>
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

// Throws when the type is not installed on this PC.
FieldValues readMessage(const rclcpp::SerializedMessage & message, const std::string & type);
