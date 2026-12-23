#pragma once
#include <QMap>
#include <QObject>
#include <functional>
#include <vector>

#include "param.hpp"

// The parameters of one node in one YAML file.
struct YamlNode {
  QString package;  // from the nearest package.xml above the file, "" when there is none
  QString file;  // relative to the repo
  QString node;  // "/controller_server", "/local_costmap/local_costmap"; the file name for a YAML without ros__parameters
  std::vector<Param> params;  // value and yaml both hold the file's value, note its comment
  QString packageDir = {};  // the folder of that package.xml, relative to the repo
};

struct YamlEdit {
  QString file;
  QString node;  // as in YamlNode
  QString param;  // full dotted name
  QVariant value;
};

struct YamlRepo {
  std::vector<YamlNode> nodes;
  QStringList warnings;  // files that could not be parsed, "path: reason"
  QString error;  // the repo itself could not be read
  bool unreachable = false;  // because ssh got no connection
};

// Pure text functions, no I/O.
std::vector<YamlNode> parseYaml(const QByteArray & text, const QString & file, const QString & package, QString * error);
// The same text with only the edited scalars (or flow/block sequences) replaced: comments, order, quoting style and
// line ends stay. On any problem returns the text unchanged and sets error.
QByteArray editYaml(const QByteArray & text, const QString & file, const std::vector<YamlEdit> & edits, QString * error);

// Reads and writes the YAML files of a repo (a folder, or host:path over ssh). Never touches build/, install/, log/.
class YamlStore : public QObject {
  Q_OBJECT
public:
  using QObject::QObject;
  void load(const QString & repo, std::function<void(const YamlRepo &)> done);  // a newer load drops the older one
  // Reads each file again, edits it, checks the result parses to the wanted values and replaces the file in one step.
  // errors: "path: reason" for files left as they were.
  void save(const QString & repo, const std::vector<YamlEdit> & edits, std::function<void(const QStringList & errors)> done);

private:
  int generation_ = 0;
};
