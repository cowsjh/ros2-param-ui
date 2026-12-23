#include <QApplication>
#include <QFile>
#include <QPushButton>
#include <QTimer>

#include "main_window.hpp"

// param_ui [screenshot.png] [yaml|build|settings]; the domain is ROS_DOMAIN_ID, as for every ROS 2 program
int main(int argc, char ** argv)
{
  QApplication app(argc, argv);
  app.setStyle("Fusion");
  QFile qss(":/style.qss");
  if (qss.open(QIODevice::ReadOnly)) app.setStyleSheet(qss.readAll());
  const auto args = app.arguments();
  MainWindow w;
  w.show();
  if (args.size() > 1) {  // mock-up picture with two edits in it
    w.row("FollowPath.desired_linear_vel")->setValue(0.22);
    w.row("FollowPath.lookahead_dist")->setValue(0.4);
    const QString mode = args.value(2);
    if (mode == "yaml") w.findChild<QPushButton *>("yamlButton")->click();
    if (mode == "build") QTimer::singleShot(1000, &w, [&] { w.findChild<QPushButton *>("buildButton")->click(); });
    if (mode == "settings") QTimer::singleShot(1000, &w, [&] { w.findChild<QPushButton *>("settingsButton")->click(); });
    QTimer::singleShot(mode == "build" ? 6000 : 1500, &w, [&] {
      QWidget * top = app.activeModalWidget() ? app.activeModalWidget() : &w;
      top->grab().save(args[1]);
      std::exit(0);
    });
  }
  return app.exec();
}
