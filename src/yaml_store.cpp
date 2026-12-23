#include "yaml_store.hpp"

#include <yaml-cpp/yaml.h>

#include <QCryptographicHash>
#include <QProcess>
#include <QRegularExpression>
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <limits>

#include "ssh.hpp"

namespace {
using T = Param::Type;

struct Leaf {
  QString node, name;
  YAML::Node value;
  int keyLine;
};

QString str(const std::string & s) { return QString::fromStdString(s); }

bool isWord(const std::string & s, std::initializer_list<const char *> words)
{
  return std::any_of(words.begin(), words.end(), [&](const char * w) { return s == w; });
}

// As ROS 2 reads a scalar without quotes: bool, then integer, then double, else string.
QVariant readPlain(const std::string & s)
{
  if (isWord(s, {"Y", "y", "yes", "Yes", "YES", "true", "True", "TRUE", "on", "On", "ON"})) return true;
  if (isWord(s, {"N", "n", "no", "No", "NO", "false", "False", "FALSE", "off", "Off", "OFF"})) return false;
  if (isWord(s, {".inf", ".Inf", ".INF", "+.inf", "+.Inf", "+.INF"})) return std::numeric_limits<double>::infinity();
  if (isWord(s, {"-.inf", "-.Inf", "-.INF"})) return -std::numeric_limits<double>::infinity();
  if (isWord(s, {".nan", ".NaN", ".NAN"})) return std::numeric_limits<double>::quiet_NaN();
  // strtod also takes "inf", "nan" and "infinity", which are words here.
  if (s.empty() || !(std::isdigit(static_cast<unsigned char>(s[0])) || s[0] == '-' || s[0] == '+' || s[0] == '.')) return str(s);
  if (s.find_first_not_of("+-0123456789.eExXabcdefABCDEF") != std::string::npos) return str(s);
  char * end = nullptr;
  errno = 0;
  const long long i = std::strtoll(s.c_str(), &end, 0);
  if (errno == 0 && end != s.c_str() && *end == 0) return qlonglong(i);
  const double d = std::strtod(s.c_str(), &end);
  if (end != s.c_str() && *end == 0) return d;
  return str(s);
}

bool isQuoted(const YAML::Node & n) { return n.Tag() == "!"; }

QVariant readScalar(const YAML::Node & n) { return isQuoted(n) ? QVariant(str(n.Scalar())) : readPlain(n.Scalar()); }

bool isSimple(const YAML::Node & n) { return n.IsScalar() && (n.Tag() == "!" || n.Tag() == "?" || n.Tag().empty()); }

T typeOf(const QVariant & v)
{
  switch (v.typeId()) {
    case QMetaType::Bool: return T::Bool;
    case QMetaType::LongLong: return T::Int;
    case QMetaType::Double: return T::Double;
    default: return T::String;
  }
}

// Fills type and value; anything ROS or this editor cannot hold becomes read-only text.
void readValue(const YAML::Node & n, Param & p)
{
  if (isSimple(n)) {
    p.value = readScalar(n);
    p.type = typeOf(p.value);
    return;
  }
  if (n.IsSequence() && std::all_of(n.begin(), n.end(), [](const YAML::Node & x) { return isSimple(x); })) {
    QVariantList items;
    bool same = true, numbers = true;
    for (const auto & x : n) {
      items << readScalar(x);
      const T t = typeOf(items.back());
      same &= t == typeOf(items.front());
      numbers &= t == T::Int || t == T::Double;
    }
    if (!same && numbers)
      for (auto & i : items) i = i.toDouble();
    if (same || numbers) {
      p.type = items.isEmpty() ? T::StringArray : T(int(typeOf(items.front())) + int(T::BoolArray));
      p.value = items;
      return;
    }
  }
  YAML::Emitter out;
  out << YAML::Flow << n;
  p.type = T::String;
  p.value = str(out.c_str()).simplified();
  p.readOnly = true;
}

void walkParams(const YAML::Node & map, const QString & node, const QString & prefix, std::vector<Leaf> & out)
{
  for (const auto & kv : map) {
    const QString name = prefix + str(kv.first.Scalar());
    if (kv.second.IsMap() && kv.second.size() > 0) walkParams(kv.second, node, name + ".", out);
    else out.push_back({node, name, kv.second, kv.first.Mark().line});
  }
}

bool walkNodes(const YAML::Node & map, const QString & prefix, std::vector<Leaf> & out)
{
  bool any = false;
  for (const auto & kv : map) {
    if (!kv.first.IsScalar() || !kv.second.IsMap()) continue;
    if (kv.first.Scalar() == "ros__parameters") {
      any = true;
      walkParams(kv.second, prefix.isEmpty() ? "/" : prefix, "", out);
    } else {
      QString key = str(kv.first.Scalar());
      while (key.startsWith('/')) key.remove(0, 1);
      any |= walkNodes(kv.second, prefix + "/" + key, out);
    }
  }
  return any;
}

std::vector<Leaf> leaves(const QByteArray & text, const QString & file, QString * error)
{
  std::vector<Leaf> out;
  try {
    const YAML::Node root = YAML::Load(text.toStdString());
    if (root.IsMap() && !walkNodes(root, "", out)) walkParams(root, file.section('/', -1), "", out);
  } catch (const YAML::Exception & e) {
    *error = str(e.what());
    out.clear();
  }
  return out;
}

struct Span { qsizetype begin, end; };

// The bytes of a value on one line, or of a sequence of such; empty when it is written some other way.
std::optional<Span> scalarSpan(const QByteArray & text, const YAML::Node & n)
{
  const qsizetype at = n.Mark().pos;
  if (at < 0 || at >= text.size()) return {};
  const char q = text[at];
  if (!isQuoted(n)) {
    const auto raw = QByteArray::fromStdString(n.Scalar());
    if (raw.isEmpty() || raw.contains('\n') || text.mid(at, raw.size()) != raw) return {};
    return Span{at, at + raw.size()};
  }
  if (q != '"' && q != '\'') return {};  // | or >
  for (qsizetype i = at + 1; i < text.size(); ++i) {
    if (text[i] == '\n') return {};
    if (q == '"' && text[i] == '\\') ++i;
    else if (text[i] == q) {
      if (q == '\'' && i + 1 < text.size() && text[i + 1] == q) ++i;
      else return Span{at, i + 1};
    }
  }
  return {};
}

std::optional<Span> valueSpan(const QByteArray & text, const YAML::Node & n)
{
  if (n.IsScalar()) return scalarSpan(text, n);
  if (!n.IsSequence()) return {};
  const qsizetype at = n.Mark().pos;
  if (at < 0 || at >= text.size()) return {};
  qsizetype end = at + 1;
  if (n.size() > 0) {
    const auto last = scalarSpan(text, n[n.size() - 1]);
    if (!last) return {};
    end = last->end;
  }
  if (text[at] != '[') return Span{at, end};
  const qsizetype close = text.indexOf(']', end);
  if (close < 0) return {};
  return Span{at, close + 1};
}

QByteArray writeScalar(const QVariant & v, char quote)
{
  if (v.typeId() == QMetaType::Double) {
    const double d = v.toDouble();
    if (std::isnan(d)) return ".nan";
    if (std::isinf(d)) return d > 0 ? ".inf" : "-.inf";
    QString s = toText(v);
    // Launch files read these files with PyYAML, which takes 1e-06 for a string but 1.0e-06 for a number.
    if (!s.contains('.')) s.replace("e", ".0e");
    return s.toUtf8();
  }
  if (v.typeId() != QMetaType::QString) return toText(v).toUtf8();
  const QString s = v.toString();
  static const QRegularExpression safe("^[A-Za-z_/][A-Za-z0-9_/.+-]*(::?[A-Za-z0-9_/.+-]+)*$");
  static const QRegularExpression control("[\\x00-\\x1f]");
  if (quote == 0 && safe.match(s).hasMatch() && readPlain(s.toStdString()).typeId() == QMetaType::QString &&
    !isWord(s.toLower().toStdString(), {"null"})) return s.toUtf8();
  if (quote == '\'' && !s.contains(control)) return "'" + QString(s).replace("'", "''").toUtf8() + "'";
  QString out = s;
  out.replace('\\', "\\\\").replace('"', "\\\"").replace('\n', "\\n").replace('\t', "\\t").replace('\r', "\\r");
  return "\"" + out.toUtf8() + "\"";
}

char quoteAt(const QByteArray & text, qsizetype at) { return text[at] == '"' || text[at] == '\'' ? text[at] : char(0); }

struct Change { Span span; QByteArray text; };

// What to replace for one new value; false when that would lose a comment or the value is written unusually.
bool planChange(const QByteArray & text, const YAML::Node & n, const QVariant & value, std::vector<Change> & out)
{
  if (n.IsScalar()) {
    const auto span = scalarSpan(text, n);
    if (!span) return false;
    out.push_back({*span, writeScalar(value, quoteAt(text, span->begin))});
    return true;
  }
  const QVariantList items = value.toList();
  if (n.IsSequence() && items.size() == qsizetype(n.size())) {
    for (qsizetype i = 0; i < items.size(); ++i) {
      if (readScalar(n[i]) == items[i]) continue;
      if (!planChange(text, n[i], items[i], out)) return false;
    }
    return true;
  }
  const auto span = valueSpan(text, n);
  if (!n.IsSequence() || !span) return false;
  const QByteArray old = text.mid(span->begin, span->end - span->begin);
  if (old.contains('#')) return false;
  const char quote = n.size() ? quoteAt(text, scalarSpan(text, n[0])->begin) : char(0);
  QByteArrayList parts;
  for (const auto & i : items) parts << writeScalar(i, quote);
  if (text[span->begin] == '[') {
    out.push_back({*span, "[" + parts.join(", ") + "]"});
    return true;
  }
  const qsizetype lineEnd = text.indexOf('\n', span->end);
  if (text.mid(span->end, (lineEnd < 0 ? text.size() : lineEnd) - span->end).contains('#')) return false;
  const qsizetype lineStart = text.lastIndexOf('\n', span->begin) + 1;
  const QByteArray nl = text.contains("\r\n") ? "\r\n" : "\n";
  const QByteArray indent = nl + text.mid(lineStart, span->begin - lineStart) + "- ";
  out.push_back({*span, parts.isEmpty() ? QByteArray("  []") : "- " + parts.join(indent)});
  return true;
}

QString commentOf(const QByteArray & text, const QByteArrayList & lines, const Leaf & leaf)
{
  auto clean = [](QByteArray s) {
    s = s.trimmed();
    while (s.startsWith('#')) s.remove(0, 1);
    return QString::fromUtf8(s.trimmed());
  };
  if (const auto span = valueSpan(text, leaf.value)) {
    const qsizetype end = text.indexOf('\n', span->end);
    const QByteArray rest = text.mid(span->end, (end < 0 ? text.size() : end) - span->end).trimmed();
    if (rest.startsWith('#')) return clean(rest);
  }
  QStringList above;
  for (int i = leaf.keyLine - 1; i >= 0 && lines[i].trimmed().startsWith('#'); --i) above.prepend(clean(lines[i]));
  return above.join(' ').simplified();
}

bool same(const QVariant & a, const QVariant & b)
{
  if (a.typeId() == QMetaType::Double && b.typeId() == QMetaType::Double && std::isnan(a.toDouble())) return std::isnan(b.toDouble());
  return a.typeId() == b.typeId() && a == b;
}

QByteArray sha(const QByteArray & text) { return QCryptographicHash::hash(text, QCryptographicHash::Sha256).toHex(); }

// Runs a bash script where the repo is and hands back its output.
void run(QObject * owner, const QString & repo, const QString & script, const QByteArray & input,
  std::function<void(int code, const QByteArray & out, const QString & error)> done)
{
  auto * p = new QProcess(owner);
  QObject::connect(p, &QProcess::finished, owner, [p, done](int code, QProcess::ExitStatus status) {
    p->deleteLater();
    QString error = QString::fromUtf8(p->readAllStandardError()).trimmed().section('\n', -1);
    if (error.isEmpty()) error = QObject::tr("Cannot read the repo");
    done(status == QProcess::NormalExit ? code : -1, p->readAllStandardOutput(), error);
  });
  startScript(*p, repo, script);
  p->write(input);
  p->closeWriteChannel();
}

QString folderOf(const QString & repo)
{
  const auto remote = RemotePath::parse(repo);
  return shellPath(remote ? remote->path : repo);
}
}  // namespace

std::vector<YamlNode> parseYaml(const QByteArray & source, const QString & file, const QString & package, QString * error)
{
  QString why;
  QByteArray text = source;
  if (text.startsWith("\xEF\xBB\xBF")) text.remove(0, 3);  // yaml-cpp does not count the BOM in its positions
  const auto found = leaves(text, file, &why);
  if (error) *error = why;
  const QByteArrayList lines = text.split('\n');
  std::vector<YamlNode> nodes;
  for (const auto & leaf : found) {
    auto it = std::find_if(nodes.begin(), nodes.end(), [&](const auto & n) { return n.node == leaf.node; });
    if (it == nodes.end()) it = nodes.insert(nodes.end(), {package, file, leaf.node, {}});
    Param p;
    p.name = leaf.name;
    readValue(leaf.value, p);
    p.yaml = p.committed = p.value;
    p.note = commentOf(text, lines, leaf);
    p.line = leaf.value.Mark().line + 1;
    it->params.push_back(p);
  }
  return nodes;
}

QByteArray editYaml(const QByteArray & source, const QString & file, const std::vector<YamlEdit> & edits, QString * error)
{
  auto fail = [&](const QString & why) { *error = why; return source; };
  error->clear();
  const bool bom = source.startsWith("\xEF\xBB\xBF");
  const QByteArray text = bom ? source.mid(3) : source;
  const auto found = leaves(text, file, error);
  if (!error->isEmpty()) return source;

  std::vector<Change> changes;
  for (const auto & e : edits) {
    auto it = std::find_if(found.rbegin(), found.rend(), [&](const Leaf & l) { return l.node == e.node && l.name == e.param; });
    if (it == found.rend()) return fail(QObject::tr("%1: not in the file").arg(e.param));
    Param now;
    readValue(it->value, now);
    if (now.readOnly) return fail(QObject::tr("%1: cannot be edited here").arg(e.param));
    if (same(now.value, e.value)) continue;
    if (!planChange(text, it->value, e.value, changes))
      return fail(QObject::tr("%1: written in a way that cannot be edited without losing comments").arg(e.param));
  }
  if (changes.empty()) return source;
  std::sort(changes.begin(), changes.end(), [](const auto & a, const auto & b) { return a.span.begin > b.span.begin; });
  QByteArray result = text;
  for (const auto & c : changes) result.replace(c.span.begin, c.span.end - c.span.begin, c.text);

  // Trust the parser, not the edit: every value must be the wanted one or the one from before.
  QString why;
  const auto before = parseYaml(text, file, {}, &why), after = parseYaml(result, file, {}, &why);
  bool ok = why.isEmpty() && before.size() == after.size();
  for (size_t i = 0; ok && i < before.size(); ++i) {
    ok = before[i].node == after[i].node && before[i].params.size() == after[i].params.size();
    for (size_t j = 0; ok && j < before[i].params.size(); ++j) {
      const auto & a = before[i].params[j];
      const auto & b = after[i].params[j];
      QVariant want = a.value;
      for (const auto & e : edits)
        if (e.node == before[i].node && e.param == a.name) want = e.value;
      ok = a.name == b.name && a.note == b.note && same(b.value, want);
    }
  }
  if (!ok) return fail(QObject::tr("The edit would change more than the value"));
  return bom ? "\xEF\xBB\xBF" + result : result;
}

void YamlStore::load(const QString & repo, std::function<void(const YamlRepo &)> done)
{
  const int generation = ++generation_;
  const QString script = "cd " + folderOf(repo) + R"sh( || exit 3
prune='-name build -o -name install -o -name log -o -name node_modules -o -name site-packages -o -name .?*'
set -f
# Python environments bring YAML files of their own (Isaac Sim ships whole ROS packages).
ignored=$(find . \( $prune \) -prune -o \( -name COLCON_IGNORE -o -name pyvenv.cfg \) -printf '%h/\n')
find . \( $prune \) -prune -o -type f \( -name '*.yaml' -o -name '*.yml' \) -size -1025k -print | LC_ALL=C sort |
while IFS= read -r file; do
  while IFS= read -r skip; do
    [ -n "$skip" ] && case $file in "$skip"*) continue 2 ;; esac
  done <<< "$ignored"
  dir=${file%/*}
  while [ ! -f "$dir/package.xml" ] && [ "$dir" != . ]; do dir=${dir%/*}; done
  name=
  [ -f "$dir/package.xml" ] && name=$(sed -n 's:.*<name>[[:space:]]*\([^<[:space:]]*\).*:\1:p' "$dir/package.xml" | head -n 1)
  now=$(base64 -w0 "$file")
  committed=$(git -C "${file%/*}" show "HEAD:./${file##*/}" 2>/dev/null | base64 -w0)
  [ "$committed" = "$now" ] && committed=
  [ -n "$name" ] || dir=
  printf '%s\t%s\t%s\t%s\t%s\n' "$name" "${file#./}" "$now" "$committed" "${dir#./}"
done
)sh";
  run(this, repo, script, {}, [this, generation, done, repo](int code, const QByteArray & out, const QString & error) {
    if (generation != generation_) return;
    YamlRepo result;
    if (code != 0) result.error = error;
    result.unreachable = code == 255 && RemotePath::parse(repo);  // ssh's own exit code
    for (const auto & line : out.split('\n')) {
      const auto f = line.split('\t');
      if (f.size() != 5) continue;
      const QString file = QString::fromUtf8(f[1]);
      QString why;
      for (auto & n : parseYaml(QByteArray::fromBase64(f[2]), file, QString::fromUtf8(f[0]), &why)) {
        n.packageDir = QString::fromUtf8(f[4]);
        result.nodes.push_back(std::move(n));
      }
      if (!f[3].isEmpty()) {
        QString ignored;
        for (const auto & old : parseYaml(QByteArray::fromBase64(f[3]), file, {}, &ignored))
          for (auto & n : result.nodes)
            for (auto & p : n.params) {
              if (n.file != file || n.node != old.node || p.readOnly) continue;
              auto it = std::find_if(old.params.begin(), old.params.end(), [&](const auto & o) { return o.name == p.name && !o.readOnly; });
              if (it != old.params.end()) p.committed = it->value;
            }
      }
      if (!why.isEmpty()) result.warnings << file + ": " + why;
    }
    std::stable_sort(result.nodes.begin(), result.nodes.end(), [](const auto & a, const auto & b) { return a.package < b.package; });
    done(result);
  });
}

void YamlStore::save(const QString & repo, const std::vector<YamlEdit> & edits, std::function<void(const QStringList &)> done)
{
  QByteArray names;
  QMap<QString, std::vector<YamlEdit>> byFile;
  for (const auto & e : edits) byFile[e.file].push_back(e);
  for (const auto & f : byFile.keys()) names += f.toUtf8() + "\n";

  // Only files inside the repo, and never a build product: the next build would overwrite it.
  const QString check = R"sh(
root=$(pwd -P)
usable() {
  case /$1 in */install/*|*/build/*|*/../*) return 1 ;; esac
  real=$(readlink -f -- "$1") && [ -f "$real" ] || return 1
  case $real in "$root"/install/*|"$root"/build/*) return 1 ;; "$root"/*) return 0 ;; esac
  return 1
}
)sh";
  const QString read = "cd " + folderOf(repo) + " || exit 3" + check + R"sh(
while IFS= read -r file; do usable "$file" && printf '%s\t%s\n' "$file" "$(base64 -w0 "$real")"; done; true
)sh";
  const QString write = "cd " + folderOf(repo) + " || exit 3" + check + R"sh(
while IFS=$'\t' read -r file old new data; do
  usable "$file" || { printf '%s\tNot a file of this repo\n' "$file"; continue; }
  sum() { sha256sum < "$1" | cut -c1-64; }
  [ "$(sum "$real")" = "$old" ] || { printf '%s\tChanged meanwhile, load it again\n' "$file"; continue; }
  tmp=$(mktemp "${real%/*}/.param_ui.XXXXXX" 2>/dev/null) || { printf '%s\tCannot write to the folder\n' "$file"; continue; }
  if printf %s "$data" | base64 -d > "$tmp" 2>/dev/null && [ "$(sum "$tmp")" = "$new" ] && sync "$tmp" &&
    chmod --reference="$real" "$tmp" && mv -f "$tmp" "$real" 2>/dev/null; then printf '%s\t\n' "$file"
  else rm -f "$tmp"; printf '%s\tCould not be written, is the disk full?\n' "$file"; fi
done; true
)sh";
  run(this, repo, read, names, [=, this](int code, const QByteArray & out, const QString & error) {
    QStringList errors;
    if (code != 0) return done({error});
    QByteArray input;
    QStringList sent;
    QMap<QString, QByteArray> texts;
    for (const auto & line : out.split('\n')) {
      const auto f = line.split('\t');
      if (f.size() == 2) texts[QString::fromUtf8(f[0])] = QByteArray::fromBase64(f[1]);
    }
    for (auto it = byFile.begin(); it != byFile.end(); ++it) {
      if (!texts.contains(it.key())) {
        errors << it.key() + ": " + tr("Not a file of this repo");
        continue;
      }
      const QByteArray & text = texts[it.key()];
      QString why;
      const QByteArray result = editYaml(text, it.key(), it.value(), &why);
      if (!why.isEmpty()) errors << it.key() + ": " + why;
      if (result == text) continue;
      sent << it.key();
      input += it.key().toUtf8() + "\t" + sha(text) + "\t" + sha(result) + "\t" + result.toBase64() + "\n";
    }
    if (sent.isEmpty()) return done(errors);
    run(this, repo, write, input, [=](int, const QByteArray & report, const QString & error) {
      QStringList all = errors, missing = sent;
      for (const auto & line : report.split('\n')) {
        const auto f = QString::fromUtf8(line).split('\t');
        if (f.size() != 2) continue;
        missing.removeAll(f[0]);
        if (!f[1].isEmpty()) all << f[0] + ": " + f[1];
      }
      for (const auto & m : missing) all << m + ": " + error;
      done(all);
    });
  });
}
