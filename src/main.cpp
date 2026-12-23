#include <QApplication>
#include <QFile>

#include "main_window.hpp"

// param_ui [robot [repo]]: the robot is its ssh name, the repo the one its nodes run from. The param-ui script finds both.
// The ROS domain and discovery settings are those of the shell, as for every ROS 2 program.
int main(int argc, char ** argv)
{
  QApplication app(argc, argv);
  app.setStyle("Fusion");
  QFile qss(":/style.qss");
  if (qss.open(QIODevice::ReadOnly)) app.setStyleSheet(qss.readAll());
  MainWindow w(app.arguments().value(1), app.arguments().value(2));
  w.show();
  return app.exec();
}
