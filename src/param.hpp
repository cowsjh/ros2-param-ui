#pragma once
#include <QString>
#include <QStringList>
#include <QVariant>
#include <optional>
#include <vector>

// One parameter as the UI shows it; both the live and the YAML side fill this in.
struct Param {
  enum class Type { Bool, Int, Double, String, Array };
  struct Range { double min, max, step; bool declared; };  // declared: from the node's ParameterDescriptor

  QString name;  // full name, e.g. FollowPath.lookahead_dist
  Type type;
  QVariant value;
  QVariant yaml = {};  // value in the YAML file, invalid when the file has none
  std::optional<Range> range = {};
  QStringList choices = {};  // registered by the user: ROS 2 descriptors have no enum
  QString note = {};  // descriptor description or the YAML comment
  bool readOnly = false;
  bool favorite = false;
};

std::vector<Param> demoParams();
