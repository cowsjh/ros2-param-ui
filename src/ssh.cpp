#include "ssh.hpp"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

std::optional<RemotePath> RemotePath::parse(const QString & text)
{
  // The first character rules out "-oProxyCommand=..." being read as an ssh option.
  static const QRegularExpression re("^([A-Za-z0-9_][A-Za-z0-9_.@-]*):(.*)$");
  const auto m = re.match(text.trimmed());
  if (!m.hasMatch()) return {};
  return RemotePath{m.captured(1), m.captured(2)};
}

QStringList sshHosts()
{
  QFile file(QDir::homePath() + "/.ssh/config");
  QStringList hosts;
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return hosts;
  static const QRegularExpression space("[\\s=]+");
  for (const auto & line : QString::fromUtf8(file.readAll()).split('\n')) {
    const QStringList words = line.trimmed().split(space, Qt::SkipEmptyParts);
    if (words.isEmpty() || words[0].compare("host", Qt::CaseInsensitive) != 0) continue;
    for (const auto & w : words.mid(1))
      if (RemotePath::parse(w + ":")) hosts << w;  // drops patterns such as * and !name
  }
  hosts.removeDuplicates();
  return hosts;
}

QString shellQuote(QString text) { return "'" + text.replace("'", "'\\''") + "'"; }

QString shellPath(const QString & path)
{
  if (path.isEmpty() || path == "~") return "~";
  return path.startsWith("~/") ? "~/" + shellQuote(path.mid(2)) : shellQuote(path);
}

QStringList sshArgs(const QString & host, const QString & command)
{
  const QString socket = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/param_ui-%C";
  return {"-o", "BatchMode=yes", "-o", "ConnectTimeout=4", "-o", "ControlMaster=auto", "-o", "ControlPersist=60",
    "-o", "ControlPath=" + socket, "--", host, command};
}

void startScript(QProcess & process, const QString & repo, const QString & script)
{
  if (const auto remote = RemotePath::parse(repo)) process.start("ssh", sshArgs(remote->host, "bash -c " + shellQuote(script)));
  else process.start("bash", {"-c", script});
}
