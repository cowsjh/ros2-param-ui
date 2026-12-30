// The windows around the main one: calling, publishing, plotting, TF, Nav2, comparing.
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTimer>
#include <QTreeWidget>
#include <QtTest>
#include <nav_msgs/msg/odometry.hpp>
#include <rcl_interfaces/srv/set_parameters.hpp>
#include <rclcpp/rclcpp.hpp>
#include <sensor_msgs/msg/joint_state.hpp>
#include <tf2_msgs/msg/tf_message.hpp>
#include <thread>

#include "../src/compare_dialog.hpp"
#include "../src/echo.hpp"
#include "../src/explorer.hpp"
#include "../src/interfaces.hpp"
#include "../src/nav_dialog.hpp"
#include "../src/plot.hpp"
#include "../src/send_dialog.hpp"

class TestTools : public QObject {
  Q_OBJECT
  rclcpp::Node::SharedPtr node_;
  std::unique_ptr<rclcpp::executors::SingleThreadedExecutor> executor_;
  std::thread thread_;
  std::unique_ptr<RosClient> ros_;

  static void shot(QWidget * w, const QString & name)
  {
    if (const QString to = qEnvironmentVariable("PARAM_UI_SHOTS"); !to.isEmpty()) w->grab().save(to + "/" + name + ".png");
  }
  static void answerYes()
  {
    QTimer::singleShot(300, [] {
      auto * box = qobject_cast<QMessageBox *>(qApp->activeModalWidget());
      QVERIFY(box && box->defaultButton() == box->button(QMessageBox::No));  // Enter alone sends nothing
      box->button(QMessageBox::Yes)->click();
    });
  }

private slots:
  void initTestCase()
  {
    qApp->setStyle("Fusion");
    if (QFile qss(":/style.qss"); qss.open(QIODevice::ReadOnly)) qApp->setStyleSheet(qss.readAll());
    ros_ = std::make_unique<RosClient>();
    node_ = std::make_shared<rclcpp::Node>("robot");
    node_->declare_parameter("speed", 1.0);
    executor_ = std::make_unique<rclcpp::executors::SingleThreadedExecutor>();
    executor_->add_node(node_);
    thread_ = std::thread([this] { executor_->spin(); });
  }
  void cleanupTestCase()
  {
    executor_->cancel();
    thread_.join();
    ros_.reset();
    node_.reset();
    executor_.reset();
  }

  void yamlBecomesAMessage()
  {
    const std::string type = "nav_msgs/msg/Odometry";
    const QString example = exampleYaml(type);
    QVERIFY(example.startsWith("header:\n  stamp: now\n  frame_id: \"\"\n"));
    auto v = readMessage(serialize(type, makeMessage(type, example).get()), type);  // the example itself is valid
    QVERIFY(v["header.stamp.sec"].text(1).toLongLong() > 1700000000);
    v = readMessage(serialize(type, makeMessage(type, "{child_frame_id: \"a \\\"b\\\"\", pose: {pose: {position: {x: 1.5}}}}").get()), type);
    QCOMPARE(v["child_frame_id"].text(1), "\"a \"b\"\"");
    QCOMPARE(v["pose.pose.position.x"].text(1), "1.5");
    QCOMPARE(v["pose.pose.orientation.w"].text(1), "1");  // left out: its default
    v = readMessage(serialize("sensor_msgs/msg/JointState", makeMessage("sensor_msgs/msg/JointState", "{name: [a, b], position: [1, .inf]}").get()), "sensor_msgs/msg/JointState");
    QCOMPARE(v["name"].text(8), "[\"a\", \"b\"]");
    QCOMPARE(v["position"].text(8), "[1, inf]");

    auto why = [&](const std::string & t, const QString & yaml) {
      try {
        makeMessage(t, yaml);
      } catch (const std::exception & e) {
        return QString(e.what());
      }
      return QString();
    };
    QCOMPARE(why(type, "{pose: {pos: 1}}"), "There is no field pose.pos");
    QCOMPARE(why(type, "{child_frame_id: [1]}"), "child_frame_id needs a single value");
    QCOMPARE(why(type, "{pose: {covariance: [1, 2]}}"), "pose.covariance needs 36 values");
    QCOMPARE(why("std_msgs/msg/UInt8", "{data: 256}"), "data is out of range");
    QCOMPARE(why("std_msgs/msg/UInt8", "{data: x}"), "data has a value of the wrong type");
    QCOMPARE(why("sensor_msgs/msg/JointState", "{position: [1, x]}"), "position[1] has a value of the wrong type");
    QVERIFY(why(type, "{").startsWith("Not YAML"));
    QVERIFY(!why("no_such_msgs/msg/X", "").isEmpty());
  }

  void closesPendingGoal()
  {
    auto dialog = std::make_unique<SendDialog>(*ros_, false, "/missing", "example_interfaces/action/Fibonacci");
    dialog->show();
    auto * request = dialog->findChild<QPlainTextEdit *>("sendRequest");
    QVERIFY(request->toPlainText().contains("order:"));
    request->setPlainText("order: 3");
    answerYes();
    dialog->findChild<QPushButton *>("sendButton")->click();
    auto * process = dialog->findChild<QProcess *>();
    QVERIFY(process);
    QVERIFY(process->waitForStarted());
    QTRY_VERIFY(dialog->findChild<QPlainTextEdit *>("sendAnswer")->toPlainText().contains("Waiting for an action server"));
    QVERIFY(process->state() == QProcess::Running);
    dialog.reset();
  }

  void callsAService()
  {
    auto * d = new SendDialog(*ros_, true, "/robot/set_parameters", "rcl_interfaces/srv/SetParameters");
    d->show();
    auto * text = d->findChild<QPlainTextEdit *>("sendRequest");
    QCOMPARE(text->toPlainText().trimmed(), "parameters: []");
    text->setPlainText("parameters:\n- name: speed\n  value: {type: 3, double_value: 2.5}\n- {name: none}");
    answerYes();
    d->findChild<QPushButton *>("sendButton")->click();
    auto * answer = d->findChild<QPlainTextEdit *>("sendAnswer");
    QTRY_VERIFY(answer->toPlainText().contains("successful: true") && answer->toPlainText().contains("successful: false"));
    QVERIFY(answer->toPlainText().startsWith("results:\n- successful: true\n  reason: \"\"\n"));
    QCOMPARE(node_->get_parameter("speed").as_double(), 2.5);
    shot(d, "send");
    text->setPlainText("nonsense: 1");
    d->findChild<QPushButton *>("sendButton")->click();  // no question: nothing to send
    QCOMPARE(d->findChild<QLabel *>("sendState")->text(), "There is no field nonsense");
    d->close();

    QString error;
    ros_->callService("/not/there", "rcl_interfaces/srv/SetParameters", "", 500, [&](const QString &, const QString & e) { error = e; });
    QTRY_COMPARE(error, "The service is not there");
  }

  void publishesOnce()
  {
    std::atomic<int> got{0};
    std::atomic<double> x{0};
    auto sub = node_->create_subscription<nav_msgs::msg::Odometry>("/in", 10, [&](const nav_msgs::msg::Odometry & m) { x = m.pose.pose.position.x; ++got; });
    int receivers = -1;
    QString error = "?";
    auto done = [&](int n, const QString & e) { receivers = n, error = e; };
    ros_->publish("/in", "nav_msgs/msg/Odometry", "{pose: {pose: {position: {x: 4}}}}", done);
    QTRY_COMPARE(error, "");
    QCOMPARE(receivers, 1);
    QTRY_COMPARE(got.load(), 1);
    QCOMPARE(x.load(), 4.0);
    ros_->publish("/nobody", "nav_msgs/msg/Odometry", "", done);
    QTRY_COMPARE(error, "Nobody subscribes to /nobody");
  }

  void plotsNumbers()
  {
    auto pub = node_->create_publisher<sensor_msgs::msg::JointState>("/joints", 10);
    double t = 0;
    auto timer = node_->create_wall_timer(std::chrono::milliseconds(20), [&] {
      sensor_msgs::msg::JointState m;
      t += 0.02;
      m.position = {std::sin(3 * t), std::cos(3 * t), 0.5};
      pub->publish(m);
    });
    Plot plot(*ros_);
    plot.show();
    for (int i : {0, 1, 2}) QCOMPARE(plot.add("/joints", "sensor_msgs/msg/JointState", "position", i), "");
    QCOMPARE(plot.add("/joints", "sensor_msgs/msg/JointState", "position", 0), "");  // already there
    QVERIFY(!plot.add("/other", "no_such_msgs/msg/X", "position", 0).isEmpty());
    auto chips = [&] {
      QStringList all;
      for (auto * b : plot.findChildren<QPushButton *>()) if (b->text().startsWith("/joints")) all << b->text();
      return all;
    };
    QTRY_VERIFY(chips().size() == 3 && chips()[2].contains("position[2]  0.5"));
    QTest::qWait(2500);
    auto * canvas = plot.findChild<QWidget *>("plotCanvas");
    QTest::mouseMove(canvas, QPoint(canvas->width() - 40, canvas->height() / 2));
    QTest::qWait(150);
    shot(&plot, "plot");
    QCOMPARE(node_->count_subscribers("/joints"), 3u);
    plot.findChildren<QPushButton *>().last()->click();
    QTRY_COMPARE(chips().size(), 2);
    plot.close();
    QTRY_COMPARE(node_->count_subscribers("/joints"), 0u);
    timer->cancel();
  }

  void showsTheTransformTree()
  {
    auto message = [](std::initializer_list<std::pair<const char *, const char *>> all) {
      tf2_msgs::msg::TFMessage m;
      for (const auto & [parent, child] : all) {
        auto & t = m.transforms.emplace_back();
        t.header.frame_id = parent;
        t.child_frame_id = child;
        t.transform.translation.x = 1.25;
        t.transform.rotation.z = t.transform.rotation.w = M_SQRT1_2;
      }
      return m;
    };
    auto fixed = node_->create_publisher<tf2_msgs::msg::TFMessage>("/tf_static", rclcpp::QoS(1).transient_local());
    fixed->publish(message({{"base_link", "laser"}}));
    auto moving = node_->create_publisher<tf2_msgs::msg::TFMessage>("/tf", 10);
    std::atomic<bool> localized{false}, stopped{false};
    auto timer = node_->create_wall_timer(std::chrono::milliseconds(50), [&] {
      if (stopped) return;
      moving->publish(message({{"odom", "base_link"}, {"world", "other"}}));
      if (localized) moving->publish(message({{"map", "odom"}, {"map", "world"}}));
    });
    Explorer e(*ros_, [] { return Explorer::Packages(); });
    e.show();
    for (auto * b : e.findChildren<QPushButton *>()) if (b->text() == "TF") b->click();
    auto * text = e.findChild<QTextBrowser *>("explorerText");
    auto page = [&] { return text->toPlainText(); };
    QTRY_VERIFY(page().contains("2 separate trees (odom, world)") && page().contains("laser") && page().contains("static"));
    localized = true;
    QTRY_VERIFY(!page().contains("separate") && page().contains("map"));
    emit text->anchorClicked(QUrl("tf:base_link"));
    QVERIFY(page().contains("1.2500, 0.0000, 0.0000 m") && page().contains("0.00, 0.00, 90.00°"));
    shot(&e, "tf");
    stopped = true;
    QTRY_VERIFY_WITH_TIMEOUT(page().contains("no update for"), 8000);
    stopped = false;  // an executor lets go of a subscription when it next wakes up
    e.close();
    QTRY_COMPARE(node_->count_subscribers("/tf"), 0u);
    timer->cancel();
  }

  void restartsNav2()
  {
    const QString manager = packageFolder("nav2_lifecycle_manager") + "/../../lib/nav2_lifecycle_manager/lifecycle_manager";
    const QString server = packageFolder("nav2_map_server") + "/../../lib/nav2_map_server/map_server";
    if (!QFile::exists(manager) || !QFile::exists(server)) QSKIP("Nav2 is not installed");
    QTemporaryDir dir;
    auto write = [&](const QString & name, const QByteArray & text) { QFile f(dir.filePath(name)); return f.open(QIODevice::WriteOnly) && f.write(text) > 0; };
    QVERIFY(write("map.yaml", "image: map.pgm\nresolution: 0.05\norigin: [0, 0, 0]\nnegate: 0\noccupied_thresh: 0.65\nfree_thresh: 0.25\n"));
    QProcess map, life;
    map.start(server, {"--ros-args", "-p", "yaml_filename:=" + dir.filePath("map.yaml")});
    life.start(manager, {"--ros-args", "-r", "__node:=lifecycle_manager_test", "-p", "node_names:=[map_server]", "-p", "autostart:=false"});
    QStringList errors{"19:00:00  map_server: old", "19:00:01  map_server: no image", "19:00:02  other: x"};
    NavDialog d(*ros_, [](const QString &, const QString & name) { return name == "node_names" ? QVariant(QVariantList{"map_server"}) : QVariant(); }, [&] { return errors; });
    d.show();
    auto * list = d.findChild<QTreeWidget *>("navList");
    auto * state = d.findChild<QLabel *>("navState");
    auto * restart = d.findChild<QPushButton *>("navRestart");
    auto shown = [&](int c) { return list->topLevelItemCount() == 1 ? list->topLevelItem(0)->text(c) : QString(); };
    QTRY_COMPARE_WITH_TIMEOUT(shown(1), "unconfigured", 15000);
    QCOMPARE(shown(2), "19:00:01  map_server: no image");
    QVERIFY(d.findChild<QLabel *>("navTransform")->text().contains("2D Pose Estimate"));
    answerYes();
    restart->click();
    QVERIFY(!restart->isEnabled());
    QTRY_VERIFY2_WITH_TIMEOUT(state->text().contains("did not start"), qPrintable(state->text()), 20000);  // there is no image
    shot(&d, "nav");
    QVERIFY(write("map.pgm", QByteArray("P5\n4 4\n255\n") + QByteArray(16, char(254))));
    QVERIFY(restart->isEnabled());
    answerYes();
    restart->click();
    QTRY_VERIFY2_WITH_TIMEOUT(state->text() == "Done", qPrintable(state->text()), 20000);
    QTRY_COMPARE(shown(1), "active");
    answerYes();
    d.findChild<QPushButton *>("navStop")->click();
    QTRY_COMPARE_WITH_TIMEOUT(shown(1), "unconfigured", 20000);
    for (auto * p : {&life, &map}) {
      p->terminate();
      QVERIFY(p->waitForFinished(8000));
    }
  }

  void comparesValues()
  {
    using Values = CompareDialog::Values;
    auto * d = new CompareDialog({{"A", [] { return Values{{{"/n", "a"}, 1ll}, {{"/n", "b"}, 2.0}, {{"/n", "only"}, 1ll}}; }}, {"B", [] { return Values{{{"/n", "a"}, 5ll}, {{"/n", "b"}, 2ll}}; }}});
    d->show();
    auto * list = d->findChild<QTreeWidget *>("compareList");
    QCOMPARE(list->topLevelItemCount(), 1);
    QCOMPARE(list->topLevelItem(0)->text(1) + list->topLevelItem(0)->text(2) + list->topLevelItem(0)->text(3), "a15");
    QVERIFY(d->findChild<QLabel *>("compareCount")->text().startsWith("1 of the 2"));
    QSignalSpy chosen(d, &CompareDialog::chosen);
    emit list->itemDoubleClicked(list->topLevelItem(0), 1);
    QCOMPARE(chosen.takeFirst(), (QVariantList{"/n", "a"}));
    d->close();
  }
};

QTEST_MAIN(TestTools)
#include "test_tools.moc"
