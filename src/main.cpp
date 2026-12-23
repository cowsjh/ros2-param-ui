#include <QApplication>
#include <QFile>

#include "main_window.hpp"

// param_ui [robot]: with a robot (its ssh name) the last repo used there is opened. The param-ui script sets up the rest.
// The ROS domain and discovery settings are those of the shell, as for every ROS 2 program.
int main(int argc, char ** argv)
{
  QApplication app(argc, argv);
  app.setStyle("Fusion");
  QFile qss(":/style.qss");
  if (qss.open(QIODevice::ReadOnly)) app.setStyleSheet(qss.readAll());
  MainWindow w(app.arguments().value(1));
  w.show();
  return app.exec();
}
