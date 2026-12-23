#include "param.hpp"

#include <QLocale>
#include <cmath>

namespace {
// Comma-separated; an item with a comma, a quote or outer spaces is written in double quotes.
QString quoteItem(const QString & s)
{
  if (!s.isEmpty() && !s.contains(',') && !s.contains('"') && s.trimmed() == s) return s;
  return '"' + QString(s).replace('"', "\"\"") + '"';
}

std::optional<QStringList> splitItems(const QString & text)
{
  QStringList items;
  if (text.trimmed().isEmpty()) return items;
  QString item;
  bool quoted = false, wasQuoted = false;
  auto push = [&] { items << (wasQuoted ? item : item.trimmed()); item.clear(); wasQuoted = false; };
  for (int i = 0; i < text.size(); ++i) {
    const QChar c = text[i];
    if (quoted) {
      if (c != '"') item += c;
      else if (i + 1 < text.size() && text[i + 1] == '"') { item += c; ++i; }
      else quoted = false;
    } else if (c == '"' && item.trimmed().isEmpty() && !wasQuoted) {
      item.clear();
      quoted = wasQuoted = true;
    } else if (c == ',') {
      push();
    } else if (!(wasQuoted && c.isSpace())) {
      item += c;
    }
  }
  if (quoted) return {};
  push();
  return items;
}
}  // namespace

QString toText(const QVariant & v)
{
  if (v.typeId() == QMetaType::QVariantList) {
    QStringList items;
    for (const auto & x : v.toList()) items << (x.typeId() == QMetaType::QString ? quoteItem(x.toString()) : toText(x));
    return items.join(", ");
  }
  if (v.typeId() == QMetaType::Double) {
    const QString s = QString::number(v.toDouble(), 'g', QLocale::FloatingPointShortest);
    return s.contains('.') || s.contains('e') || !std::isfinite(v.toDouble()) ? s : s + ".0";
  }
  return v.toString();
}

QVariant fromText(const QString & text, Param::Type type)
{
  using T = Param::Type;
  bool ok = false;
  const QString s = text.trimmed();
  switch (type) {
    case T::Bool:
      if (s == "true" || s == "false") return s == "true";
      return {};
    case T::Int: {
      const qlonglong v = s.toLongLong(&ok);
      return ok ? QVariant(v) : QVariant();
    }
    case T::Double: {
      const double v = s.toDouble(&ok);
      return ok ? QVariant(v) : QVariant();
    }
    case T::String:
      return text;
    default:
      break;
  }
  const auto items = splitItems(text);
  if (!items) return {};
  QVariantList list;
  for (const auto & i : *items) {
    const QVariant v = fromText(i, T(int(type) - int(T::BoolArray)));
    if (!v.isValid()) return {};
    list << v;
  }
  return list;
}

bool sameValue(const QVariant & a, const QVariant & b)
{
  if (a.typeId() == QMetaType::QVariantList && b.typeId() == QMetaType::QVariantList) {
    const auto x = a.toList(), y = b.toList();
    return std::equal(x.begin(), x.end(), y.begin(), y.end(), sameValue);
  }
  auto number = [](const QVariant & v) { return v.typeId() == QMetaType::Double || v.typeId() == QMetaType::LongLong; };
  if (a.typeId() != b.typeId() && number(a) && number(b)) return a.toDouble() == b.toDouble();
  if (a.typeId() == QMetaType::Double && b.typeId() == QMetaType::Double && std::isnan(a.toDouble())) return std::isnan(b.toDouble());
  return a.typeId() == b.typeId() && a == b;
}

std::optional<Param::Range> guessRange(const Param & p)
{
  if (!p.isNumber()) return {};
  const double v = p.value.toDouble();
  if (!std::isfinite(v) || std::abs(v) > 1e6) return {};
  const bool isInt = p.type == Param::Type::Int;
  double top = 1;
  if (v != 0) {  // next 1, 2 or 5 times a power of ten at or above 2|v|
    const double want = 2 * std::abs(v), ten = std::pow(10, std::floor(std::log10(want)));
    for (double m : {1.0, 2.0, 5.0, 10.0})
      if (m * ten >= want * (1 - 1e-9)) { top = m * ten; break; }
  }
  if (isInt) top = std::max(top, 10.0);
  const double step = isInt ? std::max(1.0, std::floor(top / 100)) : top / 100;
  return Param::Range{v < 0 ? -top : 0, top, step, false};
}
