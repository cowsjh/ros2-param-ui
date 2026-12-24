#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <unistd.h>

#include "main_window.hpp"
#include "zoom.hpp"

// param_ui [robot [repo]]: the robot is its ssh name, the repo the one its nodes run from. The param-ui script finds both.
// The ROS domain and discovery settings are those of the shell, as for every ROS 2 program.
int main(int argc, char ** argv)
{
  // Started directly (an old alias, a file manager): go through the script all the same, or the robot is not looked up.
  if (!qEnvironmentVariableIsSet("PARAM_UI_STARTED")) {
    const QByteArray script = QFile::encodeName(QFileInfo(QFile::symLinkTarget("/proc/self/exe")).path() + "/../param-ui");
    execv(script.constData(), argv);  // returns only if there is no script
  }
  qunsetenv("PARAM_UI_STARTED");
  QApplication app(argc, argv);
  app.setStyle("Fusion");
  setZoom(QSettings("param_ui", "param_ui").value("zoom", 100).toInt());
  MainWindow w(app.arguments().value(1), app.arguments().value(2));
  w.show();
  return app.exec();
}
