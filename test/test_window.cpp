#include <QScrollArea>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QInputDialog>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScrollBar>
#include <QToolButton>
#include <QLineEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <rclcpp/rclcpp.hpp>
#include <nav_msgs/msg/occupancy_grid.hpp>
#include <nav_msgs/msg/odometry.hpp>
#include <rclcpp/serialization.hpp>
#include <sensor_msgs/msg/battery_state.hpp>
#include <sensor_msgs/msg/laser_scan.hpp>
#include <thread>

#include "../src/echo.hpp"
#include "../src/interfaces.hpp"
#include "../src/main_window.hpp"
#include "../src/preferences.hpp"
#include "../src/tree_text.hpp"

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
  void send() { child<QPushButton>("setButton")->click(); }
  void showMode(const char * button, const QString & param)
  {
    child<QPushButton>(button)->click();
    QTRY_VERIFY(row(param));
  }
  void shot(const char * name)
  {
    const QString to = qEnvironmentVariable("PARAM_UI_SHOTS");
    if (to.isEmpty()) return;
    QTest::qWait(100);  // the layout follows the last change
    window_->grab().save(to + "/" + name + ".png");
  }

private slots:
  void initTestCase()
  {
    qputenv("XDG_CONFIG_HOME", dir_.path().toLocal8Bit() + "/config");
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, dir_.path() + "/config");
    const QString pkg = dir_.path() + "/repo/ws/src/nav/";
    // The same node in a file it was not started from, first by name.
    QVERIFY(QDir().mkpath(dir_.path() + "/repo/lidar"));
    for (const auto & [name, text] : {std::pair{"package.xml", "<package><name>z_lidar</name></package>"},
        {"one.yaml", "/**:\n  ros__parameters:\n    port: \"/dev/a\"\n    baud: 9600\n"},
        {"two.yaml", "/**:\n  ros__parameters:\n    port: \"/dev/b\"\n    ports: 2\n"}}) {
      QFile f(dir_.path() + "/repo/lidar/" + name);
      QVERIFY(f.open(QIODevice::WriteOnly) && f.write(text) > 0);
    }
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
    QVERIFY(!child<QWidget>("topBar")->property("real").toBool());  // the node runs on this machine
    QVERIFY(!child<QPushButton>("setButton")->isEnabled());
    // Runtime has what belongs to the nodes, YAML what belongs to the files.
    for (const char * name : {"saveButton", "saveRunningButton", "buildButton", "logButton", "settingsButton", "browseButton"})
      QVERIFY2(child<QWidget>(name)->isHidden(), name);
    child<QPushButton>("yamlButton")->click();
    for (const char * name : {"setButton", "exploreButton", "domainLabel"}) QVERIFY2(child<QWidget>(name)->isHidden(), name);
    for (const char * name : {"saveButton", "buildButton", "browseButton"}) QVERIFY2(!child<QWidget>(name)->isHidden(), name);
    showMode("runtimeButton", "rate");
  }

  void setsValuesInTheNode()
  {
    // An edit waits for the button, also when the node reports another value or declares more meanwhile.
    row("speed")->setValue(1.5);
    QCOMPARE(child<QLabel>("changesLabel")->text(), "1 not set");
    node_->set_parameter(rclcpp::Parameter("speed", 1.2));
    node_->declare_parameter("early", 1);
    QTRY_VERIFY(row("early"));
    QCOMPARE(row("speed")->param().value.toDouble(), 1.5);
    QCOMPARE(node_->get_parameter("speed").as_double(), 1.2);
    child<QPushButton>("revertAllButton")->click();  // drops the edit, sends nothing
    QCOMPARE(row("speed")->param().value.toDouble(), 1.2);
    QVERIFY(!child<QPushButton>("setButton")->isEnabled());
    row("speed")->setValue(1.5);
    shot("edited");
    send();
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 1.5);
    QTRY_COMPARE(child<QLabel>("nodeStatus")->text(), "1 set");
    QVERIFY(!row("speed")->pending() && row("speed")->changed());
    row("FollowPath.critics")->setValue(QVariantList{"a", "c, d"});
    send();
    QTRY_COMPARE(node_->get_parameter("FollowPath.critics").as_string_array(), (std::vector<std::string>{"a", "c, d"}));

    // Dragging is no edit until the release.
    auto * slider = row("speed")->findChild<QSlider *>();
    slider->setSliderDown(true);
    slider->setSliderPosition(3);
    QCOMPARE(row("speed")->param().value.toDouble(), 1.5);
    slider->setSliderDown(false);
    send();
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 0.3);
    row("speed")->setValue(1.5);
    send();
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 1.5);

    // Refused: the reason shows and the old value is back.
    row("FollowPath.gain")->setValue(9.0);
    send();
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
    showMode("yamlButton", "speed");
    child<QPushButton>("saveRunningButton")->click();
    QTRY_COMPARE(file(), "controller:\n  ros__parameters:\n    speed: 1.5 # tuned\n    FollowPath:\n      gain: 0.5\n      mode: fast\n");
    showMode("runtimeButton", "rate");
    QTRY_COMPARE(row("speed")->param().yaml.toDouble(), 1.5);
  }

  void revertAllGoesBackToTheStart()
  {
    child<QPushButton>("revertAllButton")->click();
    send();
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
    send();
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 0.7);
    QTimer::singleShot(300, this, [] {
      auto * dialog = qobject_cast<QInputDialog *>(qApp->activeModalWidget());
      dialog->setTextValue("slow, wet");
      dialog->accept();
    });
    choose("Save as preset…");
    QCOMPARE(box->currentText(), "slow, wet");

    choose("Default");
    send();
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 1.0);
    QTRY_COMPARE(node_->get_parameter("FollowPath.critics").as_string_array(), (std::vector<std::string>{"a", "b"}));
    QCOMPARE(box->currentText(), "Default");
    choose("slow, wet");
    send();
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 0.7);
    QTRY_COMPARE(node_->get_parameter("FollowPath.critics").as_string_array(), (std::vector<std::string>{"z"}));
    QCOMPARE(box->currentText(), "slow, wet");
    choose("Default");
    send();
    QTRY_COMPARE(node_->get_parameter("speed").as_double(), 1.0);

    // The preset in use, its edits and Update belong to one mode; a favorite to both.
    choose("slow, wet");
    row("FollowPath.gain")->setValue(0.45);
    QCOMPARE(box->currentText(), "slow, wet (edited)");
    auto star = [this] { row("speed")->findChild<QToolButton *>()->click(); };
    star();
    child<QPushButton>("yamlButton")->click();
    QTRY_VERIFY(!row("rate"));
    QVERIFY(!box->currentText().startsWith("slow, wet"));
    QCOMPARE(box->findText("Update slow, wet"), -1);
    QVERIFY(row("speed")->param().favorite);
    child<QPushButton>("runtimeButton")->click();
    QTRY_VERIFY(row("rate"));
    QCOMPARE(box->currentText(), "slow, wet (edited)");
    star();
    auto top = [this] {
      for (auto * e : row("FollowPath.gain")->findChildren<QLineEdit *>()) if (e->accessibleName().endsWith("slider maximum")) return e;
      return static_cast<QLineEdit *>(nullptr);
    };
    top()->setText("3");
    emit top()->editingFinished();
    choose("Default");
    // In YAML mode it brings the committed value back as an edit to save.
    child<QPushButton>("yamlButton")->click();
    QTRY_VERIFY(!row("rate"));
    QVERIFY(!row("speed")->param().favorite);
    QCOMPARE(top()->text(), "3");
    QCOMPARE(row("speed")->param().value.toDouble(), 1.5);
    QCOMPARE(box->currentIndex(), -1);
    choose("Default");
    QCOMPARE(row("speed")->param().value.toDouble(), 1.0);
    QTimer::singleShot(300, this, [] {
      auto * dialog = qApp->activeModalWidget();
      auto * warning = dialog->findChild<QLabel *>("undoWarning");  // 1.5 is in no commit
      QVERIFY(warning && warning->text().startsWith("1 of these"));
      if (const QString to = qEnvironmentVariable("PARAM_UI_SHOTS"); !to.isEmpty()) dialog->grab().save(to + "/undo.png");
      dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Cancel)->click();
    });
    child<QPushButton>("saveButton")->click();
    // A preset takes the place of the edits before it.
    row("FollowPath.gain")->setValue(0.9);
    choose("slow, wet");
    QCOMPARE(row("FollowPath.gain")->param().value.toDouble(), 0.5);
    QCOMPARE(row("speed")->param().value.toDouble(), 0.7);
    QCOMPARE(child<QLabel>("changesLabel")->text(), "1 change");
    QCOMPARE(child<QLabel>("buildStatus")->text(), "slow, wet: 1 value to save, 1 not found, 1 other edit dropped");
    // Editing keeps the preset in use; Update stores the edits in it, and leaves its other values alone.
    row("speed")->setValue(0.6);
    QCOMPARE(box->currentText(), "slow, wet (edited)");
    row("speed")->setValue(0.7);
    QCOMPARE(box->currentText(), "slow, wet");
    QCOMPARE(box->findText("Update slow, wet"), -1);
    row("speed")->setValue(0.6);
    row("FollowPath.gain")->setValue(0.8);
    shot("preset_edited");
    choose("Update slow, wet");
    QCOMPARE(box->currentText(), "slow, wet");
    QCOMPARE(child<QLabel>("buildStatus")->text(), "slow, wet updated: 2 values");
    child<QPushButton>("revertAllButton")->click();
    QCOMPARE(box->currentIndex(), -1);
    choose("slow, wet");
    // Two files have the node: a preset takes each value once.
    star();
    QTimer::singleShot(300, this, [] {
      auto * dialog = qobject_cast<QInputDialog *>(qApp->activeModalWidget());
      dialog->setTextValue("both");
      dialog->accept();
    });
    choose("Save as preset…");
    int speeds = 0;
    for (const auto & v : loadPreset(dir_.path() + "/repo", "both")) if (v.param == "speed" && v.value.toDouble() == 0.6) ++speeds; else if (v.param == "speed") speeds = -9;
    QCOMPARE(speeds, 1);
    star();
    choose("slow, wet");
    QCOMPARE(row("speed")->param().value.toDouble(), 0.6);
    QCOMPARE(row("FollowPath.gain")->param().value.toDouble(), 0.8);
    QCOMPARE(child<QLabel>("buildStatus")->text(), "slow, wet: 2 values to save, 1 not found");  // critics, only in the node
    // A value outside the slider's range survives a click on the slider.
    row("speed")->setValue(400.0);
    auto * slider = row("speed")->findChild<QSlider *>();
    slider->setSliderDown(true);
    slider->setSliderDown(false);
    QCOMPARE(row("speed")->param().value.toDouble(), 400.0);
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

  void listsEveryError()
  {
    RCLCPP_ERROR(node_->get_logger(), "first <b> problem");
    RCLCPP_ERROR(node_->get_logger(), "second problem");
    auto * button = child<QPushButton>("errorStatus");
    QTRY_COMPARE(button->text(), "2 errors");
    QVERIFY(button->toolTip().contains("controller: first &lt;b&gt; problem") && button->toolTip().contains("second problem"));
    button->click();
    auto * text = child<QPlainTextEdit>("errorText");
    QVERIFY(text && text->toPlainText().contains("controller: first <b> problem"));
    QCOMPARE(text->toPlainText().count('\n'), 1);
    const QString to = qEnvironmentVariable("PARAM_UI_SHOTS");
    if (!to.isEmpty()) text->window()->grab().save(to + "/errors.png");
    text->window()->close();
    QTRY_VERIFY(!child<QPlainTextEdit>("errorText"));
  }

  void explores()
  {
    const auto parsed = parseInterface("# About it\n\n# why\nstring s \"a # b\" # note\nPose[<=3] p\nint32 K=5\n---\nother_msgs/T t\n", "my");
    QCOMPARE(parsed.comment, "About it");
    QCOMPARE(parsed.parts.size(), 2u);
    QCOMPARE(parsed.parts[0][0].value, "\"a # b\"");
    QCOMPARE(parsed.parts[0][0].comment, "note");
    QCOMPARE(parsed.parts[0][1].of, "my/msg/Pose");
    QVERIFY(parsed.parts[0][2].constant && parsed.parts[0][2].value == "5");
    QCOMPARE(parsed.parts[1][0].of, "other_msgs/msg/T");

    child<QPushButton>("exploreButton")->click();
    auto * list = child<QListWidget>("explorerList");
    auto * text = child<QTextBrowser>("explorerText");
    auto names = [&] {
      QStringList all;
      for (int i = 0; i < list->count(); ++i) all << list->item(i)->text();
      return all;
    };
    QTRY_VERIFY(names().contains("/battery_state"));
    QVERIFY(!names().join(' ').contains("param_ui"));
    list->setCurrentRow(int(names().indexOf("/battery_state")));
    QString page = text->toPlainText();
    QVERIFY(page.contains("/controller") && page.contains("voltage") && page.contains("nanosec"));  // down to the stamp in the header
    // A line from each field inside another to the one it is in: header has stamp and frame_id, stamp has two.
    const auto branches = static_cast<TreeText *>(text)->branches();
    QCOMPARE(branches.size(), 4u);
    QCOMPARE(branches[0][0], branches[3][0]);  // stamp and frame_id hang from header
    QVERIFY(branches[1][0].x() > branches[0][0].x() && branches[3][1].y() > branches[2][1].y());
    const QString to = qEnvironmentVariable("PARAM_UI_SHOTS");
    if (!to.isEmpty()) text->window()->grab().save(to + "/explore.png");

    // From the topic to its node, a type inside its message, that type's package, and back.
    emit text->anchorClicked(QUrl("node:/controller"));
    QVERIFY(text->toPlainText().contains("/battery_state"));
    QCOMPARE(list->currentItem()->text(), "/controller");
    emit text->anchorClicked(QUrl("type:std_msgs/msg/Header"));
    QVERIFY(text->toPlainText().contains("frame_id"));
    emit text->anchorClicked(QUrl("package:sensor_msgs"));
    QVERIFY(text->toPlainText().contains("msg/BatteryState") && text->toPlainText().contains("msg/LaserScan"));
    child<QPushButton>("explorerBack")->click();
    child<QPushButton>("explorerBack")->click();
    QCOMPARE(list->currentItem()->text(), "/controller");
    emit text->anchorClicked(QUrl("type:nav2_msgs/action/NavigateToPose"));
    page = text->toPlainText();
    QVERIFY(page.contains("not installed") || (page.contains("Goal") && page.contains("Feedback") && page.contains("orientation")));
    emit text->anchorClicked(QUrl("type:no_such_msgs/msg/X"));
    QVERIFY(text->toPlainText().contains("not installed"));
    text->window()->close();
  }

  void keepsScrollPosition()
  {
    std::vector<rclcpp::PublisherBase::SharedPtr> many;
    for (int i = 0; i < 60; ++i) many.push_back(node_->create_publisher<sensor_msgs::msg::BatteryState>("/many/t" + std::to_string(i), 1));
    child<QPushButton>("exploreButton")->click();
    emit child<QTextBrowser>("explorerText")->anchorClicked(QUrl("topic:/battery_state"));
    auto * list = child<QListWidget>("explorerList");
    QTRY_VERIFY(list->count() > 60);
    auto * bar = list->verticalScrollBar();
    QTRY_VERIFY(bar->maximum() > 0);
    bar->setValue(bar->maximum() / 2);
    const int at = bar->value();
    QTest::qWait(2500);  // a refresh without news
    QCOMPARE(bar->value(), at);
    const int before = list->count();
    many.push_back(node_->create_publisher<sensor_msgs::msg::BatteryState>("/many/z", 1));
    QTRY_COMPARE(list->count(), before + 1);
    QTest::qWait(100);
    QCOMPARE(bar->value(), at);
    list->window()->close();

    auto * tree = child<QTreeWidget>("nodeTree");
    tree->setMaximumHeight(50);
    auto * treeBar = tree->verticalScrollBar();
    QTRY_VERIFY(treeBar->maximum() > 0);
    treeBar->setValue(treeBar->maximum());
    const int treeAt = treeBar->value();
    emit child<QPushButton>("runtimeButton")->toggled(true);  // fills the list again
    QTest::qWait(100);
    QCOMPARE(treeBar->value(), treeAt);
    tree->setMaximumHeight(QWIDGETSIZE_MAX);
  }

  void onlyRuntimeListsNodesWithoutYaml()
  {
    auto bare = std::make_shared<rclcpp::Node>("bare");
    executor_->add_node(bare);
    auto * tree = child<QTreeWidget>("nodeTree");
    auto listed = [&](const QString & name) { return !tree->findItems(name, Qt::MatchStartsWith | Qt::MatchRecursive).isEmpty(); };
    QTRY_VERIFY(listed("bare"));
    QVERIFY(listed("Other nodes") && !listed("p.yaml"));
    child<QPushButton>("yamlButton")->click();
    QVERIFY(!listed("bare") && !listed("Other nodes"));
    QVERIFY(listed("controller") && listed("p.yaml"));
    showMode("runtimeButton", "rate");
    QVERIFY(listed("bare"));
    executor_->remove_node(bare);
    bare.reset();
    QTRY_VERIFY(!listed("bare"));
  }

  void aRestartedNodeStartsAfresh()
  {
    auto * tree = child<QTreeWidget>("nodeTree");
    auto listed = [&] { return !tree->findItems("again", Qt::MatchStartsWith | Qt::MatchRecursive).isEmpty(); };
    auto start = [this](int value) {
      auto n = std::make_shared<rclcpp::Node>("again");
      n->declare_parameter("value", value);
      executor_->add_node(n);
      return n;
    };
    const QString before = child<QLabel>("changesLabel")->text();
    auto n = start(1);
    QTRY_VERIFY(listed());
    tree->setCurrentItem(tree->findItems("again", Qt::MatchStartsWith | Qt::MatchRecursive).first());
    QTRY_VERIFY(row("value"));
    n->set_parameter(rclcpp::Parameter("value", 5));
    QTRY_VERIFY(row("value")->changed());
    executor_->remove_node(n);
    n.reset();
    QTRY_VERIFY(!listed());
    QCOMPARE(child<QLabel>("changesLabel")->text(), before);  // nothing of a node that has gone can be reverted
    n = start(2);  // as after a new value in its YAML
    QTRY_VERIFY(row("value"));
    QCOMPARE(row("value")->param().value.toInt(), 2);
    QVERIFY(!row("value")->changed());
    executor_->remove_node(n);
    n.reset();
    QTRY_VERIFY(!listed());
  }

  // Such as one that is busy while it is configured.
  void asksASilentNodeAgain()
  {
    auto n = std::make_shared<rclcpp::Node>("busy");
    n->declare_parameter("slowly", 1);
    auto * tree = child<QTreeWidget>("nodeTree");
    auto items = [&] { return tree->findItems("busy", Qt::MatchStartsWith | Qt::MatchRecursive); };
    QTRY_VERIFY(!items().isEmpty());
    tree->setCurrentItem(items().first());
    auto silent = [this] {
      const auto all = window_->findChildren<QLabel *>();
      return std::any_of(all.begin(), all.end(), [](auto * l) { return l->text() == "/busy does not answer"; });
    };
    QTRY_VERIFY_WITH_TIMEOUT(silent(), 12000);
    executor_->add_node(n);
    QTRY_VERIFY_WITH_TIMEOUT(row("slowly"), 12000);
    executor_->remove_node(n);
    n.reset();
    QTRY_VERIFY(items().isEmpty());
    tree->setCurrentItem(tree->findItems("controller", Qt::MatchStartsWith | Qt::MatchRecursive).first());
    QTRY_VERIFY(row("speed"));
  }

  void forgetsWhatIsNoLongerSent()
  {
    auto n = std::make_shared<rclcpp::Node>("base");
    auto odom = n->create_publisher<nav_msgs::msg::Odometry>("/odom", 1);
    auto * speed = child<QLabel>("speedStatus");
    nav_msgs::msg::Odometry m;
    m.twist.twist.linear.x = 0.3;
    QTRY_VERIFY((odom->publish(m), speed->text() == "0.30 m/s"));
    odom.reset();
    n.reset();
    QTRY_VERIFY(speed->text().isEmpty());
  }

  void readsEveryKindOfField()
  {
    // A latched message from before, with arrays of messages, texts and numbers.
    rcl_interfaces::msg::ParameterEvent e;
    e.stamp.sec = -3;
    e.changed_parameters.resize(2);
    e.changed_parameters[0].name = "one";
    e.changed_parameters[1].name = "two";
    e.changed_parameters[1].value.bool_array_value = {true, false};
    e.changed_parameters[1].value.byte_array_value = {7, 255};
    e.changed_parameters[1].value.double_value = 0.1;
    rclcpp::SerializedMessage message;
    rclcpp::Serialization<rcl_interfaces::msg::ParameterEvent>().serialize_message(&e, &message);
    auto v = readMessage(message, "rcl_interfaces/msg/ParameterEvent");
    QCOMPARE(v["stamp.sec"].text(8), "-3");
    QCOMPARE(v["changed_parameters.name"].text(8), "[\"one\", \"two\"]");
    QCOMPARE(v["changed_parameters.value.double_value"].text(8), "[0, 0.1]");
    QCOMPARE(v["changed_parameters.value.bool_array_value"].text(8), "[true, false]");
    QCOMPARE(v["changed_parameters.value.byte_array_value"].text(8), "[7, 255]");
    QCOMPARE(v["new_parameters"].text(8), "0 items");

    auto pub = node_->create_publisher<nav_msgs::msg::OccupancyGrid>("/latched_map", rclcpp::QoS(1).transient_local());
    nav_msgs::msg::OccupancyGrid map;
    map.info.width = 4321;
    map.data = {-1, 100};
    pub->publish(map);
    child<QPushButton>("exploreButton")->click();
    auto * text = child<QTextBrowser>("explorerText");
    emit text->anchorClicked(QUrl("topic:/latched_map"));
    QTRY_VERIFY(text->toPlainText().contains("4321") && text->toPlainText().contains("[-1, 100]"));
    text->window()->close();
  }

  void showsTheScanRate()
  {
    auto pub = node_->create_publisher<sensor_msgs::msg::LaserScan>("/scan", rclcpp::SensorDataQoS());
    sensor_msgs::msg::LaserScan scan;
    scan.header.frame_id = "<base>";
    scan.range_max = 0.1f;
    scan.ranges = {1.5f, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    auto timer = node_->create_wall_timer(std::chrono::milliseconds(80), [&] { pub->publish(scan); });
    auto * label = child<QLabel>("scanStatus");
    auto near = [&] {
      const auto m = QRegularExpression("^/scan (\\d+\\.\\d\\d) Hz$").match(label->text());
      return m.hasMatch() && std::abs(m.captured(1).toDouble() - 12.5) < 0.4;
    };
    QTRY_VERIFY2_WITH_TIMEOUT(near(), qPrintable(label->text()), 10000);
    child<QPushButton>("exploreButton")->click();
    auto * text = child<QTextBrowser>("explorerText");
    auto * rate = child<QLabel>("explorerRate");
    emit text->anchorClicked(QUrl("topic:/scan"));
    auto measured = [&] { return rate->text().endsWith(" Hz") && std::abs(rate->text().chopped(3).toDouble() - 12.5) < 0.4; };
    QTRY_VERIFY2_WITH_TIMEOUT(measured(), qPrintable(rate->text()), 8000);
    QTRY_COMPARE(node_->count_subscribers("/scan"), 2u);  // the top bar and the rate; the one for the values is done
    // Its values came with the page; a click brings those of one field, with the whole array.
    auto page = [&] { return text->toPlainText(); };
    QVERIFY(page().contains("Received") && page().contains("\"<base>\"") && page().contains("\n0.1\n"));
    QVERIFY(page().contains("[1.5, 2, 3, 4, 5, 6, 7, 8, …] 10 values"));
    if (const QString to = qEnvironmentVariable("PARAM_UI_SHOTS"); !to.isEmpty()) text->window()->grab().save(to + "/echo.png");
    emit text->anchorClicked(QUrl("once:ranges"));
    QTRY_VERIFY(page().contains("[1.5, 2, 3, 4, 5, 6, 7, 8, 9, 10]") && page().contains("ranges received"));
    timer->cancel();
    QTRY_COMPARE(label->text(), "/scan 0.00 Hz");
    QTRY_COMPARE(rate->text(), "0.00 Hz");
    text->window()->close();
    QTRY_COMPARE(node_->count_subscribers("/scan"), 1u);  // the one of the top bar
  }

  void listsByFile()
  {
    child<QPushButton>("yamlButton")->click();
    QTRY_VERIFY(!row("rate"));
    auto * tree = child<QTreeWidget>("nodeTree");
    auto find = [&](const QString & name) {
      const auto found = tree->findItems(name, Qt::MatchExactly | Qt::MatchRecursive);
      return found.size() == 1 ? found[0] : nullptr;
    };
    auto path = [](QTreeWidgetItem * i) { return i->data(0, Qt::UserRole + 2).toString(); };
    QCOMPARE(path(find("my_nav")), "ws/src/nav");
    auto * file = find("p.yaml");
    QVERIFY(file && file->parent()->text(0) == "my_nav");
    QCOMPARE(path(file), "config");
    QCOMPARE(file->child(0)->text(0), "controller");
    file->setExpanded(false);
    shot("list_file");

    // Right click: a stand-in for VS Code writes down how it was called.
    QVERIFY(QDir().mkpath(dir_.path() + "/bin"));
    QFile code(dir_.path() + "/bin/code");
    QVERIFY(code.open(QIODevice::WriteOnly));
    code.write(("#!/bin/sh\necho \"$*\" > " + dir_.path() + "/called\n").toUtf8());
    code.close();
    QVERIFY(code.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    const QByteArray before = qgetenv("PATH");
    qputenv("PATH", (dir_.path() + "/bin:").toUtf8() + before);
    auto opened = [&](QTreeWidgetItem * item, int action) {
      QFile::remove(dir_.path() + "/called");
      QTimer::singleShot(200, this, [this, action] {
        auto * menu = qobject_cast<QMenu *>(qApp->activePopupWidget());
        menu->actions().at(action)->trigger();
        menu->close();
      });
      emit tree->customContextMenuRequested(tree->visualItemRect(item).center());
      QFile called(dir_.path() + "/called");
      for (int i = 0; i < 50 && called.size() == 0; ++i) QTest::qWait(100);
      return called.open(QIODevice::ReadOnly) ? QString::fromUtf8(called.readAll()).trimmed() : QString();
    };
    const QString repo = dir_.path() + "/repo/";
    file->setExpanded(true);
    QCOMPARE(opened(file, 0), "--goto " + repo + "ws/src/nav/config/p.yaml:1");
    QCOMPARE(opened(file->child(0), 0), "--goto " + repo + "ws/src/nav/config/p.yaml:1");
    QCOMPARE(opened(find("my_nav"), 0), repo + "ws/src/nav/");
    // The same on a parameter goes to its own line.
    tree->setCurrentItem(file->child(0));
    QTRY_VERIFY(row("speed"));
    QFile yaml(repo + "ws/src/nav/config/p.yaml");
    QVERIFY(yaml.open(QIODevice::ReadOnly));
    int line = 0;
    while (!yaml.readLine().trimmed().startsWith("speed:")) QVERIFY(++line < 100);
    QFile::remove(dir_.path() + "/called");
    QTimer::singleShot(200, this, [] {
      auto * menu = qobject_cast<QMenu *>(qApp->activePopupWidget());
      menu->actions().at(0)->trigger();
      menu->close();
    });
    emit row("speed")->menuRequested("speed", QPoint(5, 5));
    QFile called(dir_.path() + "/called");
    for (int i = 0; i < 50 && called.size() == 0; ++i) QTest::qWait(100);
    QVERIFY(called.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromUtf8(called.readAll()).trimmed(), "--goto " + repo + "ws/src/nav/config/p.yaml:" + QString::number(line + 1));
    qputenv("PATH", before);
    file->setExpanded(false);

    child<QLineEdit>("searchEdit")->setText("p.yaml");
    QVERIFY(find("p.yaml")->isExpanded());
    QVERIFY(find("a.yaml")->isHidden());
    child<QLineEdit>("searchEdit")->clear();
    QVERIFY(!find("p.yaml")->isExpanded());  // as the user left it
    QVERIFY(!find("a.yaml")->isHidden());

    // Changed and Favorites leave only the nodes that have one, and go to the first of them.
    row("speed")->setValue(0.8);
    tree->setCurrentItem(find("a.yaml")->child(0));
    child<QPushButton>("changedButton")->click();
    QVERIFY(find("a.yaml")->isHidden() && find("z_lidar")->isHidden());
    QVERIFY(!find("p.yaml")->isHidden() && find("p.yaml")->isExpanded());
    QCOMPARE(tree->currentItem(), find("p.yaml")->child(0));
    QVERIFY(row("speed") && !row("FollowPath.gain"));
    QCOMPARE(row("speed")->param().value.toDouble(), 0.8);
    shot("changed");
    child<QPushButton>("favoriteButton")->click();
    QVERIFY(find("p.yaml")->isHidden());
    child<QPushButton>("allButton")->click();
    QVERIFY(!find("a.yaml")->isHidden() && !find("p.yaml")->isExpanded());
    child<QPushButton>("revertAllButton")->click();

    showMode("runtimeButton", "rate");
    QVERIFY(!find("p.yaml"));
  }

  // Its YAML says /** instead of the node's name.
  void findsWildcardYaml()
  {
    auto lidar = std::make_shared<rclcpp::Node>("lidar");
    lidar->declare_parameter("port", "/dev/a");
    lidar->declare_parameter("baud", 9600);
    executor_->add_node(lidar);
    auto * tree = child<QTreeWidget>("nodeTree");
    auto item = [&]() -> QTreeWidgetItem * {
      const auto top = tree->findItems("z_lidar", Qt::MatchExactly);
      return top.isEmpty() ? nullptr : top[0]->child(0);
    };
    QTRY_VERIFY(item());
    auto * before = tree->currentItem()->data(0, Qt::UserRole).toString() == "/controller" ? tree->currentItem() : nullptr;
    QVERIFY(before);
    tree->setCurrentItem(item());
    QTRY_VERIFY(row("baud"));
    QCOMPARE(row("baud")->param().yaml.toInt(), 9600);
    row("baud")->setValue(qlonglong(115200));
    send();
    QTRY_COMPARE(lidar->get_parameter("baud").as_int(), 115200);
    QTRY_VERIFY(!child<QPushButton>("setButton")->isEnabled());  // the window knows it too
    QTimer::singleShot(300, this, [] {
      auto * dialog = qApp->activeModalWidget();
      auto * list = dialog->findChild<QListWidget *>();
      for (int i = 0; i < list->count(); ++i) list->item(i)->setCheckState(list->item(i)->text().contains("baud") ? Qt::Checked : Qt::Unchecked);
      dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
    });
    child<QPushButton>("yamlButton")->click();
    child<QPushButton>("saveRunningButton")->click();
    auto saved = [this] {
      QFile f(dir_.path() + "/repo/lidar/one.yaml");
      return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    QTRY_VERIFY(saved().contains("baud: 115200"));
    showMode("runtimeButton", "baud");
    executor_->remove_node(lidar);
    lidar.reset();
    QTRY_VERIFY(!item());
    for (int i = 0; i < tree->topLevelItemCount(); ++i)
      for (int j = 0; j < tree->topLevelItem(i)->childCount(); ++j)
        if (tree->topLevelItem(i)->child(j)->data(0, Qt::UserRole).toString() == "/controller") tree->setCurrentItem(tree->topLevelItem(i)->child(j));
    QTRY_VERIFY(row("rate"));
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

  void saysHowTheBuildGoes()
  {
    // Stands in for colcon: two lines a real one prints, and the copy into install.
    const QString ws = dir_.path() + "/repo/ws/", bin = dir_.path() + "/bin";
    QVERIFY(QDir().mkpath(bin) && QDir().mkpath(ws + "install/my_nav/share/my_nav/config"));
    for (const auto & [name, text] : {std::pair<QString, QString>{ws + "install/.colcon_install_layout", "isolated\n"},
        {ws + "install/my_nav/share/my_nav/config/p.yaml", "old\n"},
        {bin + "/colcon", "#!/bin/sh\necho 'Starting >>> my_nav'; sleep 2; [ -e fail ] && exit 1; cp src/nav/config/p.yaml install/my_nav/share/my_nav/config/; echo 'Finished <<< my_nav'\n"}}) {
      QFile f(name);
      QVERIFY(f.open(QIODevice::WriteOnly) && f.write(text.toUtf8()) > 0 && f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    }
    const QByteArray path = qgetenv("PATH");
    qputenv("PATH", bin.toLocal8Bit() + ":" + path);
    auto * status = child<QLabel>("buildStatus");
    auto * bar = child<QProgressBar>("buildBar");
    auto state = [&] { return status->property("state").toString(); };
    showMode("yamlButton", "speed");
    QFile fail(ws + "fail");
    QVERIFY(fail.open(QIODevice::WriteOnly));
    child<QPushButton>("buildButton")->click();
    QVERIFY(bar->isVisible());
    QTRY_VERIFY(status->text().startsWith("Building 0/1, 1 s"));
    shot("building");
    QTRY_COMPARE(state(), "failed");
    QVERIFY(status->text().startsWith("Build failed after") && !bar->isVisible());
    QVERIFY(fail.remove());
    child<QPushButton>("buildButton")->click();
    QTRY_COMPARE(state(), "ok");
    QVERIFY(status->text().startsWith("✓ Built 1 package in ") && !bar->isVisible());
    shot("built");
    child<QPushButton>("buildButton")->click();  // again, with nothing to do
    QTRY_COMPARE(status->text(), "✓ No build needed: install has the same YAML");
    const QVariant speed = row("speed")->param().value;
    row("speed")->setValue(0.9);
    child<QPushButton>("buildButton")->click();
    QTRY_COMPARE(status->text(), "1 change not saved: Save to YAML first. ✓ No build needed: install has the same YAML");
    QCOMPARE(state(), "warning");
    shot("unsaved");
    row("speed")->setValue(speed);
    child<QPushButton>("logButton")->setChecked(false);
    qputenv("PATH", path);
    showMode("runtimeButton", "rate");
  }

  void zooms()
  {
    child<QPushButton>("allButton")->click();
    auto * speed = row("speed");
    auto * box = speed->findChild<QLineEdit *>();
    auto * list = child<QTreeWidget>("nodeTree");
    const int width = box->width(), font = list->fontInfo().pixelSize();
    const QVariant before = speed->param().value;
    speed->setValue(0.33);
    window_->activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(window_.get()));
    for (int i = 0; i < 5; ++i) QTest::keyClick(window_.get(), i % 2 ? Qt::Key_Plus : Qt::Key_Equal, Qt::ControlModifier);
    QCOMPARE(QSettings("param_ui", "param_ui").value("zoom").toInt(), 150);
    QCOMPARE(row("speed"), speed);  // the same row, with its edit
    QCOMPARE(speed->param().value.toDouble(), 0.33);
    QTRY_VERIFY(std::abs(list->fontInfo().pixelSize() - 1.5 * font) <= 1);
    QTRY_VERIFY(std::abs(speed->findChildren<QLineEdit *>().contains(box) ? box->width() - 1.5 * width : 99) <= 1);
    QTest::qWait(50);
    shot("zoom150");
    auto * sideways = child<QScrollArea>("scrollArea")->horizontalScrollBar();
    QVERIFY(sideways->maximum() == 0 || sideways->isVisible());  // nothing is out of reach
    for (int i = 0; i < 20; ++i) QTest::keyClick(window_.get(), Qt::Key_Plus, Qt::ControlModifier);
    QCOMPARE(QSettings("param_ui", "param_ui").value("zoom").toInt(), 200);
    qInfo("least width at 200 %%: %d", window_->minimumSizeHint().width());
    for (int i = 0; i < 20; ++i) QTest::keyClick(window_.get(), Qt::Key_Minus, Qt::ControlModifier);
    QCOMPARE(QSettings("param_ui", "param_ui").value("zoom").toInt(), 70);
    QTest::qWait(50);
    shot("zoom70");
    QTest::keyClick(window_.get(), Qt::Key_0, Qt::ControlModifier);
    QTRY_COMPARE(box->width(), width);
    QCOMPARE(list->fontInfo().pixelSize(), font);
    speed->setValue(before);
  }

  void readsTheRepoOnceSshAnswers()
  {
    // Stands in for ssh: no connection while the file "off" is there, otherwise runs the command here.
    const QString bin = dir_.path() + "/bin", off = dir_.path() + "/off";
    QVERIFY(QDir().mkpath(bin));
    QFile ssh(bin + "/ssh"), flag(off);
    QVERIFY(ssh.open(QIODevice::WriteOnly) && flag.open(QIODevice::WriteOnly));
    ssh.write(("#!/bin/sh\nwhile [ \"$1\" != -- ]; do shift; done\n[ -e " + off + " ] && { echo 'ssh: no name' >&2; exit 255; }\nexec sh -c \"$3\"\n").toUtf8());
    ssh.close();
    QVERIFY(ssh.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    const QByteArray path = qgetenv("PATH");
    qputenv("PATH", bin.toLocal8Bit() + ":" + path);

    // Started while the robot cannot be found yet, with the repo used last time.
    QSettings("param_ui", "param_ui").setValue("recentRepos", QStringList{"pi.local:" + dir_.path() + "/repo"});
    MainWindow robot("pi.local", {});
    QTRY_COMPARE(robot.findChild<QLabel *>("buildStatus")->text(), "ssh: no name");
    robot.findChild<QPushButton *>("yamlButton")->click();
    QVERIFY(robot.findChildren<ParamRow *>().isEmpty());
    QVERIFY(flag.remove());
    QTRY_VERIFY_WITH_TIMEOUT(!robot.findChildren<ParamRow *>().isEmpty(), 8000);
    qputenv("PATH", path);
  }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
