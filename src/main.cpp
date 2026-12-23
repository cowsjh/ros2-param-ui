#include <QApplication>
#include <QFile>

#include "main_window.hpp"

// The ROS domain and discovery settings are those of the shell, as for every ROS 2 program.
int main(int argc, char ** argv)
{
  QApplication app(argc, argv);
  app.setStyle("Fusion");
  QFile qss(":/style.qss");
  if (qss.open(QIODevice::ReadOnly)) app.setStyleSheet(qss.readAll());
  MainWindow w;
  w.show();
  return app.exec();
}
