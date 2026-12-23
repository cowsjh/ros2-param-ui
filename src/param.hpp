#pragma once
#include <QString>
#include <QStringList>
#include <QVariant>
#include <optional>
#include <vector>

// One parameter as the UI shows it; both the live and the YAML side fill this in.
struct Param {
  enum class Type { Bool, Int, Double, String, BoolArray, IntArray, DoubleArray, StringArray };
  struct Range { double min, max, step; bool declared; };  // declared: from the node's ParameterDescriptor

  QString name = {};  // full name, e.g. FollowPath.lookahead_dist
  Type type = Type::String;
  // bool, qlonglong, double or QString; for the array types a QVariantList of those.
  QVariant value = {};
  QVariant yaml = {};  // value in the YAML file, invalid when the file has none
  QVariant committed = {};  // the YAML value in the last git commit; the same as yaml outside of git
  std::optional<Range> range = {};
  QStringList choices = {};  // registered by the user: ROS 2 descriptors have no enum
  QString note = {};  // descriptor description or the YAML comment
  int line = 0;  // of the YAML file it was read from, from 1
  bool readOnly = false;
  bool favorite = false;

  bool isArray() const { return type >= Type::BoolArray; }
  bool isNumber() const { return type == Type::Int || type == Type::Double; }
};

// Text for an editor and back. toText keeps every digit of a double ("0.1", "1e-06", whole ones as "20.0");
// fromText returns an invalid QVariant when the text does not fit the type.
QString toText(const QVariant & value);
QVariant fromText(const QString & text, Param::Type type);
// Equal, also when one side is 1 and the other 1.0 (YAML files often write a double without the dot).
bool sameValue(const QVariant & a, const QVariant & b);
// A slider range for a number whose node declares none: 0 (or -x for negatives) up to about twice the value.
std::optional<Param::Range> guessRange(const Param & param);
