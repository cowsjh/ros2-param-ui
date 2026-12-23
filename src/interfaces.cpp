#include "interfaces.hpp"

#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <ament_index_cpp/get_package_share_path.hpp>
#include <ament_index_cpp/get_resource.hpp>

Interface parseInterface(const QString & text, const QString & package)
{
  static const QSet<QString> plain{"bool", "byte", "char", "float32", "float64", "int8", "uint8", "int16", "uint16", "int32", "uint32", "int64", "uint64", "string", "wstring"};
  static const QRegularExpression line(R"(^([\w/]+(?:<=\d+)?(?:\[[^\]]*\])?)\s+(\w+)\s*(=?)\s*(.*)$)");
  Interface result;
  result.parts.emplace_back();
  QStringList above;
  bool top = true;
  for (QString raw : text.split('\n')) {
    raw = raw.trimmed();
    if (raw == "---") {
      result.parts.emplace_back();
      above.clear();
      top = false;
      continue;
    }
    if (raw.isEmpty() || raw.startsWith('#')) {
      if (raw.isEmpty()) {
        if (top && result.comment.isEmpty()) result.comment = above.join(' ').trimmed();
        above.clear();
      } else {
        above << raw.mid(1).trimmed();
      }
      continue;
    }
    top = false;
    const auto m = line.match(raw);
    if (!m.hasMatch()) continue;
    Field f;
    f.type = m.captured(1);
    f.name = m.captured(2);
    f.constant = !m.captured(3).isEmpty();
    f.value = m.captured(4);
    // A # inside a quoted text is part of it.
    static const QRegularExpression rest(R"(^((?:"[^"]*"|'[^']*'|[^#"'])*)(?:#(.*))?$)");
    if (const auto r = rest.match(f.value); r.hasMatch()) {
      f.comment = r.captured(2).trimmed();
      f.value = r.captured(1).trimmed();
    }
    if (f.comment.isEmpty()) f.comment = above.join(' ').trimmed();
    above.clear();
    const QString base = f.type.section('[', 0, 0).section('<', 0, 0);
    if (!plain.contains(base)) {
      const QStringList p = base.split('/');
      f.of = p.size() == 1 ? package + "/msg/" + base : p.size() == 2 ? p[0] + "/msg/" + p[1] : base;
    }
    result.parts.back().push_back(f);
  }
  return result;
}

QString packageFolder(const QString & package)
{
  try {
    return QString::fromStdString(ament_index_cpp::get_package_share_path(package.toStdString()).string());
  } catch (const std::exception &) {
    return {};
  }
}

Interface loadInterface(const QString & type)
{
  const QString package = type.section('/', 0, 0), folder = packageFolder(package);
  Interface result;
  if (folder.isEmpty()) {
    result.error = QObject::tr("The package %1 is not installed on this PC, so its fields are not known here.").arg(package);
    return result;
  }
  QFile file(folder + "/" + type.section('/', 1) + "." + type.section('/', 1, 1));
  if (!file.open(QIODevice::ReadOnly)) {
    result.error = QObject::tr("Not found on this PC: %1").arg(file.fileName());
    return result;
  }
  return parseInterface(QString::fromUtf8(file.readAll()), package);
}

QStringList interfacesOf(const QString & package)
{
  QString content;
  try {
    content = QString::fromStdString(ament_index_cpp::get_resource("rosidl_interfaces", package.toStdString()).contents);
  } catch (const std::exception &) {
    return {};
  }
  QStringList result;
  for (const QString & f : content.split('\n'))
    if (f.endsWith(".msg") || f.endsWith(".srv") || f.endsWith(".action")) result << package + "/" + f.section('.', 0, -2);
  return result;
}
