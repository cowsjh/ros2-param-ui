#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include "../src/builder.hpp"

// Real colcon on a throw-away workspace with two packages that only install a config folder.
class TestBuilder : public QObject {
  Q_OBJECT
  QTemporaryDir repo_;
  Builder builder_;

  void write(const QString & file, const QByteArray & text)
  {
    const QString path = repo_.path() + "/" + file;
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(text);
  }
  QByteArray read(const QString & file)
  {
    QFile f(repo_.path() + "/" + file);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
  }
  BuildScan scan()
  {
    BuildScan result;
    bool done = false;
    builder_.scan(repo_.path(), [&](const BuildScan & s) { result = s; done = true; });
    [&] { QTRY_VERIFY(done); }();
    return result;
  }
  bool build(const QString & script)
  {
    QSignalSpy finished(&builder_, &Builder::finished);
    builder_.build(repo_.path(), script);
    return finished.wait(60000) && finished[0][0].toBool();
  }

private slots:
  void initTestCase()
  {
    if (QStandardPaths::findExecutable("colcon").isEmpty()) QSKIP("colcon is not installed");
    for (QByteArray p : {"nav", "arm"}) {
      write("ws/src/" + p + "/package.xml", "<package format=\"3\"><name>my_" + p + "</name><version>0.0.1</version>"
        "<description>x</description><maintainer email=\"a@example.com\">x</maintainer><license>x</license>"
        "<buildtool_depend>ament_cmake</buildtool_depend><export><build_type>ament_cmake</build_type></export></package>");
      write("ws/src/" + p + "/CMakeLists.txt", "cmake_minimum_required(VERSION 3.22)\nproject(my_" + p + " NONE)\n"
        "find_package(ament_cmake REQUIRED)\ninstall(DIRECTORY config DESTINATION share/${PROJECT_NAME})\nament_package()\n");
      write("ws/src/" + p + "/config/a.yaml", "speed: 1 # keep\n");
    }
  }

  void onlyPackagesWithChangedYamlAreBuilt()
  {
    QVERIFY(scan().workspaces.empty());  // never built
    const QString ws = repo_.path() + "/ws";
    const QString setup = scan().setup;
    QVERIFY(build("source " + setup + " && cd " + ws + " && colcon build 2>&1"));
    QVERIFY(scan().stalePackages().isEmpty());
    QVERIFY(Builder::buildScript(scan(), {}).isEmpty());

    write("ws/src/nav/config/a.yaml", "speed: 2 # keep\n");
    const BuildScan changed = scan();
    QCOMPARE(changed.stalePackages(), QStringList{"my_nav"});
    QCOMPARE(changed.workspaces[0].stale["my_nav"], QStringList{"config/a.yaml"});

    const QString script = Builder::buildScript(changed, {.workers = 2, .jobs = 1, .extra = "--event-handlers console_direct+", .setup = {}});
    QVERIFY2(script.contains("MAKEFLAGS=-j1 colcon build --packages-select 'my_nav' --parallel-workers 2 "
      "'--event-handlers' 'console_direct+'"), qPrintable(script));
    QString log;
    auto c = connect(&builder_, &Builder::output, this, [&](const QString & s) { log += s; });
    QVERIFY2(build(script), qPrintable(log));
    disconnect(c);
    QVERIFY(log.contains("my_nav") && !log.contains("my_arm"));
    QCOMPARE(read("ws/install/my_nav/share/my_nav/config/a.yaml"), "speed: 2 # keep\n");
    QVERIFY(scan().stalePackages().isEmpty());
  }

  void linkedWorkspaceNeedsNoBuild()
  {
    const QString ws = repo_.path() + "/ws";
    QVERIFY(QDir(ws + "/install").removeRecursively() && QDir(ws + "/build").removeRecursively());
    QVERIFY(build("source " + scan().setup + " && cd " + ws + " && colcon build --symlink-install 2>&1"));
    write("ws/src/nav/config/a.yaml", "speed: 3\n");
    QVERIFY(scan().linked());
    QVERIFY(scan().stalePackages().isEmpty());

    // Packages next to install/ instead of in src/ (a repo that was built in its own folder).
    QVERIFY(QDir(ws + "/install").removeRecursively() && QDir(ws + "/build").removeRecursively());
    QVERIFY(QDir().rename(ws + "/src/nav", ws + "/nav") && QDir(ws + "/src").removeRecursively());
    QVERIFY(build("source " + scan().setup + " && cd " + ws + " && colcon build --symlink-install 2>&1"));
    QVERIFY(scan().linked());
  }

  void cancelStopsTheWholeGroup()
  {
    QSignalSpy finished(&builder_, &Builder::finished);
    QSignalSpy output(&builder_, &Builder::output);
    builder_.build(repo_.path(), "echo up; sleep 98765 | cat");
    QTRY_VERIFY(output.count() > 0);
    builder_.cancel();
    QVERIFY(finished.wait(5000));
    QVERIFY(!finished[0][0].toBool() && finished[0][1].toBool());
    QVERIFY(QProcess::execute("pgrep", {"-x", "-f", "sleep 98765"}) != 0);
  }

  void missingRepoIsAnError() { builder_.scan("/no/such", [this](const BuildScan & s) { error_ = s.error; }); QTRY_VERIFY(!error_.isEmpty()); }

private:
  QString error_;
};

QTEST_GUILESS_MAIN(TestBuilder)
#include "test_builder.moc"
