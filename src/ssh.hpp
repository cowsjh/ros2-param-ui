#pragma once
#include <QString>
#include <QStringList>
#include <optional>

class QProcess;

// "host:path" as scp writes it. The system's ssh does the work, so ~/.ssh/config and keys apply.
struct RemotePath {
  QString host;
  QString path;  // relative or ~/ = the login folder
  static std::optional<RemotePath> parse(const QString & text);
};

QStringList sshHosts();  // names in ~/.ssh/config, without patterns
QString shellQuote(QString text);
QString shellPath(const QString & path);  // quoted for the remote shell, a leading ~ still works
// Arguments for `ssh` to run a command without asking anything; calls to one host share a connection.
QStringList sshArgs(const QString & host, const QString & command);
// Starts a bash script on the machine the repo is on: here, or over ssh for host:path.
void startScript(QProcess & process, const QString & repo, const QString & script);
