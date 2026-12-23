#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QInputDialog>
#include <QListWidget>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <rclcpp/rclcpp.hpp>
#include <sensor_msgs/msg/battery_state.hpp>
#include <thread>

#include "../src/main_window.hpp"

// The whole window against a real ROS node on a domain of its own.
class TestWindow : public QObject {
  Q_OBJECT
  QTemporaryDir dir_;
  rclcpp::Node::SharedPtr node_;
  std::unique_ptr<rclcpp::executors::SingleThreadedExecutor> executor_;
  std::thread thread_;
  std::unique_ptr<MainWindow> window_;

  ParamRow * row(const QString & name)
  {
    for (auto * r : window_->findChildren<ParamRow *>())
      if (r->param().name == name && r->isVisibleTo(window_.get())) return r;
    return nullptr;
  }
  template<typename W> W * child(const char * name) { return window_->findChild<W *>(name); }
  QByteArray file()
  {
    QFile f(dir_.path() + "/repo/ws/src/nav/config/p.yaml");
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
  }
  void shot(const char * name)
  {
    const QString to = qEnvironmentVariable("PARAM_UI_SHOTS");
    if (!to.isEmpty()) window_->grab().save(to + "/" + name + ".png");
  }

private slots:
  void initTestCase()
  {
    qputenv("XDG_CONFIG_HOME", dir_.path().toLocal8Bit() + "/config");
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, dir_.path() + "/config");
    const QString pkg = dir_.path() + "/repo/ws/src/nav/";
    // The same node in a file it was not started from, first by name.
    QVERIFY(QDir().mkpath(dir_.path() + "/repo/lesson"));
    QFile other(dir_.path() + "/repo/lesson/a.yaml");
    QVERIFY(other.open(QIODevice::WriteOnly));
    other.write("controller:\n  ros__parameters:\n    speed: 0.2\n    FollowPath:\n      gain: 0.1\n");
    other.close();
    QVERIFY(QDir().mkpath(pkg + "config"));
    QFile xml(pkg + "package.xml"), yaml(pkg + "config/p.yaml");
    QVERIFY(xml.open(QIODevice::WriteOnly) && yaml.open(QIODevice::WriteOnly));
    xml.write("<package><name>my_nav</name></package>");
    yaml.write("controller:\n  ros__parameters:\n    speed: 1 # tuned\n    FollowPath:\n      gain: 0.5\n      mode: fast\n");
    xml.close();
    yaml.close();
    for (const QStringList & args : {QStringList{"init", "-q"}, {"add", "."}, {"commit", "-qm", "x"}})
      QCOMPARE(QProcess::execute("git", QStringList{"-C", dir_.path() + "/repo", "-c", "user.name=x", "-c", "user.email=x@example.com"} + args), 0);
    QSettings("param_ui", "param_ui").setValue("recentRepos", QStringList{dir_.path() + "/repo"});
    QFile qss(":/style.qss");
    if (qss.open(QIODevice::ReadOnly)) qApp->setStyleSheet(qss.readAll());

    rclcpp::init(0, nullptr, rclcpp::InitOptions(), rclcpp::SignalHandlerOptions::None);
    node_ = std::make_shared<rclcpp::Node>("controller");
    rcl_interfaces::msg::ParameterDescriptor limited, fixed;
    limited.floating_point_range.resize(1);
    limited.floating_point_range[0].to_value = 2.0;
    limited.floating_point_range[0].step = 0.1;
    fixed.read_only = true;
    node_->declare_parameter("speed", 1.0, limited);
    node_->declare_parameter("rate", 20, fixed);
    node_->declare_parameter("FollowPath.gain", 0.5);
    node_->declare_parameter("FollowPath.mode", "fast");
    node_->declare_parameter("FollowPath.critics", std::vector<std::string>{"a", "b"});
    static auto guard = node_->add_on_set_parameters_callback([](const std::vector<rclcpp::Parameter> & ps) {
      rcl_interfaces::msg::SetParametersResult r;
      r.successful = true;
      for (const auto & p : ps)
        if (p.get_name() == "FollowPath.gain" && p.as_double() > 5) r.successful = false, r.reason = "gain above 5 is unstable";
      return r;
    });
    static auto battery = node_->create_publisher<sensor_msgs::msg::BatteryState>("/battery_state", 1);
    static auto timer = node_->create_wall_timer(std::chrono::milliseconds(100), [] {
      sensor_msgs::msg::BatteryState m;
      m.voltage = 12.1f;
      battery->publish(m);
    });
    executor_ = std::make_unique<rclcpp::executors::SingleThreadedExecutor>();
    executor_->add_node(node_);
    thread_ = std::thread([this] { executor_->spin(); });
    window_ = std::make_unique<MainWindow>();
    window_->show();
    QTRY_VERIFY_WITH_TIMEOUT(row("speed"), 15000);
    QTRY_VERIFY(row("speed")->param().yaml.isValid());
  }

  void cleanupTestCase()
  {
    window_.reset();
    executor_->cancel();
    if (thread_.joinable()) thread_.join();
  }

  void showsTheNode()
  {
    QCOMPARE(child<QLabel>("nodePath")->text(), "my_nav");  // the package that has its YAML
    QVERIFY(!row("speed")->changed());
    QCOMPARE(row("speed")->param().note, "tuned");
    QVERIFY(row("speed")->param().range->declared);
    QVERIFY(row("rate")->param().readOnly);
    QCOMPARE(row("FollowPath.critics")->param().type, Param::Type::StringArray);
    QTRY_COMPARE(child<QLabel>("batteryStatus")->text(), "12.1 V");
    QVERIFY(!child<QLabel>("realLabel")->isVisible());  // the node runs on this machine
    QVERIFY(!child<QPushButton>("saveButton")->isEnabled());
  }

  void setsValuesInTheNode()
  {
    row("speed")->setValue(1.5);
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 1.5);
    row("FollowPath.critics")->setValue(QVariantList{"a", "c, d"});
    QTRY_COMPARE(node_->get_parameter("FollowPath.critics").as_string_array(), (std::vector<std::string>{"a", "c, d"}));

    // Dragging sends nothing until the release.
    auto * slider = row("speed")->findChild<QSlider *>();
    slider->setSliderDown(true);
    slider->setSliderPosition(3);
    QTest::qWait(300);
    QCOMPARE(node_->get_parameter("speed").as_double(), 1.5);
    slider->setSliderDown(false);
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 0.3);
    row("speed")->setValue(1.5);
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 1.5);

    // Refused: the reason shows and the old value is back.
    row("FollowPath.gain")->setValue(9.0);
    QTRY_COMPARE(row("FollowPath.gain")->param().value.toDouble(), 0.5);
    auto labels = row("FollowPath.gain")->findChildren<QLabel *>();
    QVERIFY(std::any_of(labels.begin(), labels.end(), [](auto * l) { return l->isVisible() && l->text().contains("unstable"); }));
    QCOMPARE(node_->get_parameter("FollowPath.gain").as_double(), 0.5);
    shot("runtime");
  }

  void followsChangesFromElsewhere()
  {
    node_->set_parameter(rclcpp::Parameter("FollowPath.mode", "slow"));
    QTRY_COMPARE(row("FollowPath.mode")->param().value.toString(), "slow");
  }

  void showsParametersDeclaredLater()
  {
    QVERIFY(!row("FollowPath.late"));
    node_->declare_parameter("FollowPath.late", 3);
    QTRY_VERIFY(row("FollowPath.late"));
    QVERIFY(row("speed")->changed());  // the start values are still known
  }

  void savesTickedValuesToYaml()
  {
    QTimer::singleShot(300, this, [this] {
      auto * dialog = qApp->activeModalWidget();
      auto * list = dialog->findChild<QListWidget *>();
      QCOMPARE(list->count(), 2);  // speed and mode; critics is not in the file
      for (int i = 0; i < 2; ++i)
        if (list->item(i)->text().contains("mode")) list->item(i)->setCheckState(Qt::Unchecked);
      const QString to = qEnvironmentVariable("PARAM_UI_SHOTS");
      if (!to.isEmpty()) dialog->grab().save(to + "/save.png");
      dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
    });
    child<QPushButton>("saveButton")->click();
    QTRY_COMPARE(file(), "controller:\n  ros__parameters:\n    speed: 1.5 # tuned\n    FollowPath:\n      gain: 0.5\n      mode: fast\n");
    QTRY_COMPARE(row("speed")->param().yaml.toDouble(), 1.5);
  }

  void revertAllGoesBackToTheStart()
  {
    child<QPushButton>("revertAllButton")->click();
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 1.0);
    QTRY_COMPARE(node_->get_parameter("FollowPath.mode").as_string(), "fast");
    QTRY_COMPARE(child<QLabel>("changesLabel")->text(), "No changes");
  }

  // The file says speed 1.5 since the save above; the last commit says 1.
  void presets()
  {
    auto * box = child<QComboBox>("presetBox");
    auto choose = [box](const QString & name) {
      box->setCurrentIndex(box->findText(name));
      emit box->activated(box->currentIndex());
    };
    QTRY_COMPARE(box->currentText(), "Default");
    row("speed")->setValue(0.7);
    row("FollowPath.critics")->setValue(QVariantList{"z"});  // not in the file: Default is the start value
    QCOMPARE(box->currentIndex(), -1);
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 0.7);
    QTimer::singleShot(300, this, [] {
      auto * dialog = qobject_cast<QInputDialog *>(qApp->activeModalWidget());
      dialog->setTextValue("slow, wet");
      dialog->accept();
    });
    choose("Save as preset…");
    QCOMPARE(box->currentText(), "slow, wet");

    choose("Default");
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 1.0);
    QTRY_COMPARE(node_->get_parameter("FollowPath.critics").as_string_array(), (std::vector<std::string>{"a", "b"}));
    QCOMPARE(box->currentText(), "Default");
    choose("slow, wet");
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 0.7);
    QTRY_COMPARE(node_->get_parameter("FollowPath.critics").as_string_array(), (std::vector<std::string>{"z"}));
    QCOMPARE(box->currentText(), "slow, wet");
    choose("Default");
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 1.0);

    // In YAML mode it brings the committed value back as an edit to save.
    child<QPushButton>("yamlButton")->click();
    QTRY_VERIFY(!row("rate"));
    QCOMPARE(row("speed")->param().value.toDouble(), 1.5);
    QCOMPARE(box->currentIndex(), -1);
    choose("Default");
    QCOMPARE(row("speed")->param().value.toDouble(), 1.0);
    child<QPushButton>("revertAllButton")->click();
    child<QPushButton>("runtimeButton")->click();
    QTRY_VERIFY(row("rate"));
  }

  void robotGetsItsOwnRepo()
  {
    MainWindow w("robot.invalid");
    QCOMPARE(w.findChild<QComboBox *>("repoBox")->currentText(), "robot.invalid:~/");  // none used there yet: not the PC's
    QVERIFY(!w.findChild<QPushButton *>("buildButton")->isEnabled());
  }

  void longPathLeavesTheNodeListAlone()
  {
    auto * path = child<QLabel>("nodePath");
    const QString before = path->text();
    const int width = child<QWidget>("sidebar")->width();
    path->setText(QString("a_long_folder_name/").repeated(20));
    QTest::qWait(100);
    shot("long_path");
    QCOMPARE(child<QWidget>("sidebar")->width(), width);
    QVERIFY(width >= 200);
    path->setText(before);
  }

  void yamlModeEditsOnlyTheFile()
  {
    child<QPushButton>("yamlButton")->click();
    QTRY_VERIFY(row("FollowPath.gain"));
    QVERIFY(!row("rate"));
    row("FollowPath.gain")->setValue(0.75);
    QTest::qWait(300);
    QCOMPARE(node_->get_parameter("FollowPath.gain").as_double(), 0.5);
    QVERIFY(file().contains("gain: 0.5"));
    shot("yaml");
    QTimer::singleShot(300, this, [] { qApp->activeModalWidget()->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click(); });
    child<QPushButton>("saveButton")->click();
    QTRY_VERIFY(file().contains("gain: 0.75\n"));
    QTRY_COMPARE(child<QLabel>("changesLabel")->text(), "No changes");
    child<QPushButton>("runtimeButton")->click();
    QTRY_VERIFY(row("rate"));
    QCOMPARE(row("FollowPath.gain")->param().yaml.toDouble(), 0.75);
  }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
