#include "preferences.hpp"

#include <QSettings>
#include <QUrl>

namespace {
QString key(const QString & s) { return QString::fromLatin1(QUrl::toPercentEncoding(s)); }
QString paramGroup(const QString & node, const QString & name) { return "param/" + key(node) + "/" + key(name); }
QString presetGroup(const QString & repo) { return "preset/" + key(repo); }
}  // namespace

void loadPreferences(const QString & node, Param & p)
{
  QSettings s("param_ui", "param_ui");
  s.beginGroup(paramGroup(node, p.name));
  p.favorite = s.value("favorite").toBool();
  p.choices = s.value("choices").toStringList();
  if (p.range && p.range->declared) return;
  p.range = guessRange(p);
  if (!p.range || !s.contains("max")) return;
  const double min = s.value("min").toDouble(), max = s.value("max").toDouble();
  if (max > min) p.range = Param::Range{min, max, p.type == Param::Type::Int ? std::max(1.0, double(qlonglong((max - min) / 100))) : (max - min) / 100, false};
}

void savePreferences(const QString & node, const Param & p)
{
  QSettings s("param_ui", "param_ui");
  s.remove(paramGroup(node, p.name));
  s.beginGroup(paramGroup(node, p.name));
  if (p.favorite) s.setValue("favorite", true);
  if (!p.choices.isEmpty()) s.setValue("choices", p.choices);
  if (!p.range || p.range->declared) return;
  const auto guess = guessRange(p);
  if (guess && guess->min == p.range->min && guess->max == p.range->max) return;
  s.setValue("min", p.range->min);
  s.setValue("max", p.range->max);
}

QStringList presetNames(const QString & repo)
{
  QSettings s("param_ui", "param_ui");
  s.beginGroup(presetGroup(repo));
  QStringList names;
  for (const auto & k : s.childKeys()) names << QUrl::fromPercentEncoding(k.toLatin1());
  return names;
}

std::vector<PresetValue> loadPreset(const QString & repo, const QString & name)
{
  std::vector<PresetValue> out;
  const auto lines = QSettings("param_ui", "param_ui").value(presetGroup(repo) + "/" + key(name)).toStringList();
  for (qsizetype i = 0; i + 3 < lines.size(); i += 4) {
    const auto type = Param::Type(lines[i + 2].toInt());
    const QVariant v = fromText(lines[i + 3], type);
    if (v.isValid()) out.push_back({lines[i], lines[i + 1], type, v});
  }
  return out;
}

void savePreset(const QString & repo, const QString & name, const std::vector<PresetValue> & values)
{
  QStringList lines;
  for (const auto & v : values) lines << v.node << v.param << QString::number(int(v.type)) << toText(v.value);
  QSettings("param_ui", "param_ui").setValue(presetGroup(repo) + "/" + key(name), lines);
}

void deletePreset(const QString & repo, const QString & name)
{
  QSettings("param_ui", "param_ui").remove(presetGroup(repo) + "/" + key(name));
}
