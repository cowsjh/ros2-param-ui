#pragma once
#include <QString>
#include <QStringList>
#include <vector>

// One line of a .msg/.srv/.action file.
struct Field {
  QString type;  // as shown, "float32[]"
  QString of;  // the interface behind it, "geometry_msgs/msg/Pose"; empty for a plain value
  QString name;
  QString value;  // of a constant, or the default
  bool constant = false;
  QString comment;
};

struct Interface {
  QString comment;  // at the top of the file
  std::vector<std::vector<Field>> parts;  // msg: 1, srv: request, response; action: goal, result, feedback
  QString error;
};

Interface parseInterface(const QString & text, const QString & package);
Interface loadInterface(const QString & type);  // "nav_msgs/msg/Odometry", from the packages installed on this PC
QStringList interfacesOf(const QString & package);
QString packageFolder(const QString & package);  // its share folder on this PC, or empty
