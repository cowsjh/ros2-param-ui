#include <QAbstractItemView>
#include <QComboBox>
#include <QCompleter>
#include <QDir>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QWindow>

#include "../src/path_edit.hpp"
#include "../src/ssh.hpp"

class TestPathEdit : public QObject {
  Q_OBJECT
  QTemporaryDir home_;

private slots:
  void initTestCase()
  {
    qputenv("HOME", home_.path().toLocal8Bit());
    for (auto d : {"git/robot-nav/src", "git/robot-arm", "git/.hidden", "docs", ".ssh", "bin", "it's here/x"})
      QVERIFY(QDir(home_.path()).mkpath(d));
    QFile config(home_.path() + "/.ssh/config");
    QVERIFY(config.open(QIODevice::WriteOnly));
    config.write("Host pi.local\n  User me\nHost *\n");
    // Stands in for ssh: runs the command here, except that the host "off" cannot be reached.
    QFile ssh(home_.path() + "/bin/ssh");
    QVERIFY(ssh.open(QIODevice::WriteOnly));
    ssh.write("#!/bin/sh\nwhile [ \"$1\" != -- ]; do shift; done\n"
      "[ \"$2\" = off ] && { echo 'ssh: no route' >&2; exit 255; }\ncd && exec sh -c \"$3\"\n");
    ssh.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    qputenv("PATH", (home_.path() + "/bin:").toLocal8Bit() + qgetenv("PATH"));
  }

  // Keys go to the window, so the drop-down gets its chance to take them, as in the app.
  void tabCompletesLikeAShellInsideADropDown()
  {
    QWidget window;
    auto * box = new QComboBox(&window);
    box->setEditable(true);
    box->addItems({"first", "second"});
    auto * e = new PathEdit;
    e->attachTo(box);
    new QPushButton("next", &window);
    window.show();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    e->setFocus();
    e->clear();
    QSignalSpy accepted(e, &PathEdit::accepted);
    QSignalSpy switched(box, &QComboBox::activated);
    auto * w = window.windowHandle();
    auto type = [w](const char * s) { for (; *s; ++s) QTest::keyClick(w, *s); };

    type("~/g");
    QTest::keyClick(w, Qt::Key_Tab);
    QCOMPARE(e->text(), "~/git/");  // one match
    type("r");
    QTest::keyClick(w, Qt::Key_Tab);
    QCOMPARE(e->text(), "~/git/robot-");  // common part of two
    QTest::keyClick(w, Qt::Key_Tab);  // list opens
    auto * list = e->findChild<QCompleter *>()->popup();
    QVERIFY(list->isVisible());
    QCOMPARE(list->model()->rowCount(), 2);
    QTest::keyClick(list, Qt::Key_Tab);
    QTest::keyClick(list, Qt::Key_Tab);
    QCOMPARE(list->currentIndex().data().toString(), "robot-nav/");
    QTest::keyClick(list, Qt::Key_Return);  // picks, does not accept yet
    QCOMPARE(e->text(), "~/git/robot-nav/");
    QCOMPARE(accepted.count(), 0);
    QVERIFY(!list->isVisible());
    QTest::keyClick(w, Qt::Key_Return);
    QCOMPARE(accepted.count(), 1);
    QCOMPARE(accepted[0][0].toString(), home_.path() + "/git/robot-nav");
    QTest::keyClick(w, Qt::Key_Down);
    QCOMPARE(switched.count(), 0);  // arrows only recall text
    QVERIFY(e->hasFocus());
  }

  void hiddenOnlyWhenAsked()
  {
    PathEdit e;
    QTest::keyClicks(&e, "~/git/.");
    QTest::keyClick(&e, Qt::Key_Tab);
    QCOMPARE(e.text(), "~/git/.hidden/");
  }

  void sshPath()
  {
    PathEdit e;
    QSignalSpy accepted(&e, &PathEdit::accepted);
    QTest::keyClicks(&e, "pi");
    QTest::keyClick(&e, Qt::Key_Tab);
    QCOMPARE(e.text(), "pi.local:");  // from ~/.ssh/config
    QTest::keyClicks(&e, "~/gi");
    QTest::keyClick(&e, Qt::Key_Tab);
    QTRY_COMPARE(e.text(), "pi.local:~/git/");
    QTest::keyClicks(&e, "robot-n");
    QTest::keyClick(&e, Qt::Key_Tab);
    QTRY_COMPARE(e.text(), "pi.local:~/git/robot-nav/");
    QTest::keyClick(&e, Qt::Key_Return);
    QTRY_COMPARE(accepted.count(), 1);
    QCOMPARE(accepted[0][0].toString(), "pi.local:~/git/robot-nav");

    e.setText("pi.local:~/it's here/");  // quoting
    QTest::keyClick(&e, Qt::Key_Tab);
    QTRY_COMPARE(e.text(), "pi.local:~/it's here/x/");
    e.setText("pi.local:$(touch ~/owned)");
    QTest::keyClick(&e, Qt::Key_Return);
    QTRY_VERIFY(e.property("invalid").toBool());
    QVERIFY(!QFile::exists(home_.path() + "/owned"));
    e.setText("off:~/git");
    QTest::keyClick(&e, Qt::Key_Return);
    QTRY_COMPARE(e.toolTip(), "ssh: no route");
    QCOMPARE(accepted.count(), 1);
    QVERIFY(!RemotePath::parse("-oProxyCommand=x:y"));
  }

  void badPathIsNotAccepted()
  {
    PathEdit e;
    QSignalSpy accepted(&e, &PathEdit::accepted);
    QTest::keyClick(&e, Qt::Key_Return);
    QTest::keyClicks(&e, "~/nope");
    QTest::keyClick(&e, Qt::Key_Return);
    QCOMPARE(accepted.count(), 0);
    QVERIFY(e.property("invalid").toBool());
  }

  void historyAndCtrlW()
  {
    PathEdit e;
    e.setHistory({home_.path() + "/git/robot-nav", "/opt/other"}, home_.path() + "/git/robot-nav");
    QCOMPARE(e.text(), "~/git/robot-nav");
    QTest::keyClick(&e, Qt::Key_Up);
    QCOMPARE(e.text(), "/opt/other");
    QTest::keyClick(&e, Qt::Key_Down);
    QTest::keyClick(&e, Qt::Key_W, Qt::ControlModifier);
    QCOMPARE(e.text(), "~/git/");
  }
};

QTEST_MAIN(TestPathEdit)
#include "test_path_edit.moc"
