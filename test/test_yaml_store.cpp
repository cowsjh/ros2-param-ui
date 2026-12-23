#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <cmath>
#include <unistd.h>

#include "../src/yaml_store.hpp"

using T = Param::Type;

namespace {
const Param * find(const std::vector<YamlNode> & nodes, const QString & node, const QString & name)
{
  for (const auto & n : nodes)
    if (n.node == node)
      for (const auto & p : n.params)
        if (p.name == name) return &p;
  return nullptr;
}

QByteArray edit(const QByteArray & text, const QString & param, const QVariant & value, QString * error = nullptr, const QString & node = "/n")
{
  QString why;
  const QByteArray out = editYaml(text, "a.yaml", {{"a.yaml", node, param, value}}, &why);
  if (error) *error = why;
  else if (!why.isEmpty()) return "ERROR " + why.toUtf8();
  return out;
}

QByteArray n(const QByteArray & body) { return "n:\n  ros__parameters:\n" + body; }

void write(const QString & path, const QByteArray & text)
{
  QVERIFY(QDir().mkpath(QFileInfo(path).path()));
  QFile f(path);
  QVERIFY(f.open(QIODevice::WriteOnly));
  f.write(text);
}

QByteArray read(const QString & path)
{
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("(missing)");
}
}  // namespace

class TestYamlStore : public QObject {
  Q_OBJECT
private slots:
  void readsRosTypes()
  {
    QString error;
    const auto nodes = parseYaml(n("    b: yes\n    i: -1\n    d: 1e-3\n    inf: .inf\n    s: \"1.0\"\n    w: inf\n    u: $(find-pkg-share x)/a\n"
      "    is: [1, 2]\n    ds: [1, 2.5]\n    ss: ['a', b]\n    e: []\n    poses: [[1, 2], [3, 4]]\n    nothing:\n    date: 2026-12-04\n"), "a.yaml", "p", &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    auto check = [&](const char * name, T type, const QVariant & v) {
      const Param * p = find(nodes, "/n", name);
      QVERIFY2(p, name);
      QVERIFY2(p->type == type && p->value == v && p->yaml == v && !p->readOnly, name);
    };
    check("b", T::Bool, true);
    check("i", T::Int, qlonglong(-1));
    check("d", T::Double, 0.001);
    check("inf", T::Double, INFINITY);
    check("s", T::String, "1.0");
    check("w", T::String, "inf");
    check("u", T::String, "$(find-pkg-share x)/a");
    check("is", T::IntArray, QVariantList{1LL, 2LL});
    check("ds", T::DoubleArray, QVariantList{1.0, 2.5});
    check("ss", T::StringArray, QVariantList{"a", "b"});
    check("e", T::StringArray, QVariantList{});
    check("date", T::String, "2026-12-04");
    QVERIFY(find(nodes, "/n", "poses")->readOnly);
    QVERIFY(find(nodes, "/n", "nothing")->readOnly);
  }

  void namesNodes()
  {
    QString error;
    const auto nodes = parseYaml("local:\n  local:\n    ros__parameters:\n      # why\n      # so\n      a.b: 1\n      p:\n        q: 2  # inline '#' 메모\n"
      "/**:\n  ros__parameters: {r: \"x # y\"}\n/ns/m:\n  ros__parameters:\n    z: true\n", "a.yaml", "p", &error);
    QCOMPARE(find(nodes, "/local/local", "a.b")->note, "why so");
    QCOMPARE(find(nodes, "/local/local", "p.q")->note, "inline '#' 메모");
    QCOMPARE(find(nodes, "/**", "r")->note, "");
    QVERIFY(find(nodes, "/ns/m", "z"));
    QVERIFY(find(parseYaml("arena:\n  size: 2\n", "config/way.yaml", "p", &error), "way.yaml", "arena.size"));
    parseYaml("a: [1\nb: }", "a.yaml", "p", &error);
    QVERIFY(!error.isEmpty());
  }

  void keepsEverythingElse()
  {
    QCOMPARE(edit(n("    # 한글 주석\n    v: 0.15   # 최고 속도\n    w: 1\n"), "v", 0.2), n("    # 한글 주석\n    v: 0.2   # 최고 속도\n    w: 1\n"));
    QCOMPARE(edit("\xEF\xBB\xBF" + n("    v: 1\r\n    w: 'a'\r\n"), "w", "it's"), "\xEF\xBB\xBF" + n("    v: 1\r\n    w: 'it''s'\r\n"));
    QCOMPARE(edit(n("    v: 1.5\n"), "v", 20.0), n("    v: 20.0\n"));
    QCOMPARE(edit(n("    v: 1.5\n"), "v", 1e-6), n("    v: 1.0e-06\n"));  // PyYAML needs the dot
    QCOMPARE(edit(n("    v: \"a\"\n"), "v", "b\\\"c"), n("    v: \"b\\\\\\\"c\"\n"));
    QCOMPARE(edit(n("    v: scan\n"), "v", "nav2::A"), n("    v: nav2::A\n"));
    for (const char * s : {"1.0", "yes", "a: b", "a #b", "", "null", "- x", "[a]"})
      QCOMPARE(edit(n("    v: scan\n"), "v", s), n("    v: \"" + QByteArray(s) + "\"\n"));
    QCOMPARE(edit(n("    m: {a: 1, b: 2} # c\n"), "m.a", 5LL), n("    m: {a: 5, b: 2} # c\n"));
    QCOMPARE(edit("a:\n  size: 2 # m\n", "a.size", 3LL, nullptr, "a.yaml"), "a:\n  size: 3 # m\n");
    QCOMPARE(edit(n("    v: yes # as typed\n"), "v", true), n("    v: yes # as typed\n"));
  }

  void sequences()
  {
    QCOMPARE(edit(n("    v: [\"a\", \"b\"] # c\n"), "v", QVariantList{"a", "x"}), n("    v: [\"a\", \"x\"] # c\n"));
    QCOMPARE(edit(n("    v: [\"a\"] # c\n"), "v", QVariantList{"a", "x"}), n("    v: [\"a\", \"x\"] # c\n"));
    QCOMPARE(edit(n("    v: []\n"), "v", QVariantList{"a"}), n("    v: [a]\n"));
    QCOMPARE(edit(n("    v:\n    - 1.0 # one\n    - 2.0\n    w: 1\n"), "v", QVariantList{1.0, 3.0}), n("    v:\n    - 1.0 # one\n    - 3.0\n    w: 1\n"));
    QCOMPARE(edit(n("    v:\n      - a\n      - b\n    w: 1\n"), "v", QVariantList{"a", "b", "c"}), n("    v:\n      - a\n      - b\n      - c\n    w: 1\n"));
    QCOMPARE(edit(n("    v:\n    - a\n    w: 1\n"), "v", QVariantList{}), n("    v:\n      []\n    w: 1\n"));
  }

  void refusesWhatItCannotKeep()
  {
    QString error;
    for (const auto & [text, name, value] : std::vector<std::tuple<QByteArray, QString, QVariant>>{
        {n("    v:\n    - a # why\n    - b\n"), "v", QVariantList{"a"}},
        {n("    v: |\n      long\n"), "v", "x"},
        {n("    v: &x 1\n    w: *x\n"), "v", 2LL},
        {n("    v: 1\n"), "nope", 2LL},
        {n("    v:\n"), "v", 2LL}}) {
      QCOMPARE(edit(text, name, value, &error), text);
      QVERIFY2(!error.isEmpty(), text);
    }
  }

  // Every parameter of the robot's own files: saving it as it is changes nothing, a new value changes one line.
  void realFiles()
  {
    const QString src = QDir::homePath() + "/git/autobot-smrt-rycl/ros_ws/src/";
    if (!QFile::exists(src)) QSKIP("the repo is not on this machine");
    int edited = 0;
    for (const char * file : {"navigation/config/nav2_params.yaml", "bringup/config/controllers.yaml", "bringup/config/joint_limits.yaml"}) {
      const QByteArray text = read(src + file);
      QString error;
      const auto nodes = parseYaml(text, file, "p", &error);
      QVERIFY2(error.isEmpty() && !nodes.empty(), qPrintable(error));
      for (const auto & node : nodes)
        for (const auto & p : node.params) {
          if (p.readOnly) continue;
          QCOMPARE(editYaml(text, file, {{file, node.node, p.name, p.value}}, &error), text);
          QVariant v = p.value;
          if (p.type == T::Bool) v = !v.toBool();
          else if (p.type == T::Int) v = v.toLongLong() + 1;
          else if (p.type == T::Double) v = v.toDouble() + 0.125;
          else if (p.type == T::String) v = v.toString() + " x";
          else continue;
          const QByteArray out = editYaml(text, file, {{file, node.node, p.name, v}}, &error);
          QVERIFY2(error.isEmpty(), qPrintable(p.name + ": " + error));
          const auto a = text.split('\n'), b = out.split('\n');
          QCOMPARE(a.size(), b.size());
          int lines = 0;
          for (int i = 0; i < a.size(); ++i) lines += a[i] != b[i];
          QCOMPARE(lines, 1);
          ++edited;
        }
    }
    QVERIFY(edited > 200);
  }

  void loadAndSave()
  {
    QTemporaryDir dir, outside;
    const QString d = dir.path() + "/";
    write(d + "ws/src/nav/package.xml", "<package><name>my_nav</name></package>");
    const QString file = "ws/src/nav/config/a b.yaml";
    write(d + file, n("    v: 1 # keep\n"));
    QVERIFY(QFile::setPermissions(d + file, QFile::ReadOwner | QFile::WriteOwner));
    write(d + "ws/install/my_nav/a.yaml", n("    v: 1\n"));
    write(d + "skip/COLCON_IGNORE", "");
    write(d + "skip/a.yaml", n("    v: 1\n"));
    write(d + "venv/pyvenv.cfg", "");
    write(d + "venv/share/a.yaml", n("    v: 1\n"));
    write(d + ".hidden/a.yaml", n("    v: 1\n"));
    write(d + "bad.yaml", "a: [1\nb: }");
    write(outside.path() + "/o.yaml", n("    v: 1\n"));
    write(d + "bin/ssh", "#!/bin/sh\nwhile [ \"$1\" != -- ]; do shift; done\nexec sh -c \"$3\"\n");
    QFile::setPermissions(d + "bin/ssh", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    qputenv("PATH", (d + "bin:").toLocal8Bit() + qgetenv("PATH"));

    auto git = [&](const QStringList & args) { return QProcess::execute("git", QStringList{"-C", dir.path(), "-c", "user.name=x", "-c", "user.email=x@example.com"} + args); };
    QCOMPARE(git({"init", "-q"}) + git({"add", file}) + git({"commit", "-qm", "x"}), 0);

    YamlStore store;
    std::optional<YamlRepo> repo;
    std::optional<QStringList> errors;
    auto save = [&](const QString & where, const QString & f, const QVariant & v) {
      errors.reset();
      store.save(where, {{f, "/n", "v", v}}, [&](const QStringList & e) { errors = e; });
    };
    qlonglong value = 1;
    for (const QString & where : {dir.path(), "pi:" + dir.path()}) {
      repo.reset();
      store.load(where, [&](const YamlRepo & r) { repo = r; });
      QTRY_VERIFY(repo);
      QVERIFY2(repo->error.isEmpty(), qPrintable(repo->error));
      QCOMPARE(repo->nodes.size(), 1u);
      QCOMPARE(repo->nodes[0].package, "my_nav");
      QCOMPARE(repo->nodes[0].file, file);
      QCOMPARE(repo->nodes[0].params[0].value.toLongLong(), value);
      QCOMPARE(repo->nodes[0].params[0].committed.toLongLong(), 1);
      QCOMPARE(repo->warnings.size(), 1);
      save(where, file, ++value);
      QTRY_VERIFY(errors);
      QVERIFY2(errors->isEmpty(), qPrintable(errors->join('\n')));
      QCOMPARE(read(d + file), n("    v: " + QByteArray::number(value) + " # keep\n"));
      QVERIFY(!(QFile::permissions(d + file) & QFile::ReadGroup));
    }
    for (const QString & f : {QString("ws/install/my_nav/a.yaml"), "../" + QDir(outside.path()).dirName() + "/o.yaml"}) {
      save(dir.path(), f, 9LL);
      QTRY_VERIFY(errors);
      QCOMPARE(errors->size(), 1);
    }
    QCOMPARE(read(outside.path() + "/o.yaml"), n("    v: 1\n"));

    if (geteuid() != 0) {
      const QByteArray before = read(d + file);
      const QString folder = d + "ws/src/nav/config";
      QFile::setPermissions(folder, QFile::ReadOwner | QFile::ExeOwner);
      save(dir.path(), file, 9LL);
      QTRY_VERIFY(errors);
      QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
      QCOMPARE(errors->size(), 1);
      QCOMPARE(read(d + file), before);
    }
    QCOMPARE(QDir(d + "ws/src/nav/config").entryList(QDir::Files | QDir::Hidden).size(), 1);  // no temporary left
    repo.reset();
    store.load("/no/such", [&](const YamlRepo & r) { repo = r; });
    QTRY_VERIFY(repo);
    QVERIFY(!repo->error.isEmpty());
  }
};

QTEST_GUILESS_MAIN(TestYamlStore)
#include "test_yaml_store.moc"
