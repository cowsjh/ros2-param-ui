#include "builder.hpp"

#include <QProcess>
#include <algorithm>
#include <csignal>
#include <unistd.h>

#include "ssh.hpp"

Builder::~Builder()
{
  if (!build_) return;
  build_->disconnect(this);
  cancel();
  build_->waitForFinished(3000);
}

QStringList BuildScan::stalePackages() const
{
  QStringList names;
  for (const auto & w : workspaces) names << w.stale.keys();
  return names;
}

bool BuildScan::linked() const
{
  return std::any_of(workspaces.begin(), workspaces.end(), [](const auto & w) { return w.linked; });
}

BuildScan BuildScan::parse(const QString & output)
{
  BuildScan scan;
  auto workspace = [&scan](const QString & path) -> Workspace & {
    for (auto & w : scan.workspaces)
      if (w.path == path) return w;
    scan.workspaces.push_back({.path = path});
    return scan.workspaces.back();
  };
  for (const auto & line : output.split('\n')) {
    const QStringList f = line.split('\t');
    if (f.size() < 2) continue;
    if (f[0] == "setup") scan.setup = f[1];
    if (f[0] == "ws") workspace(f[1]);
    if (f[0] == "linked") workspace(f[1]).linked = true;
    if (f[0] == "merged") workspace(f[1]).merged = true;
    if (f[0] == "stale" && f.size() == 4) workspace(f[1]).stale[f[2]] << f[3];
  }
  return scan;
}

QString Builder::scanScript(const QString & dir)
{
  // A package that was never installed (COLCON_IGNORE, not for this machine) has no share folder and is left out.
  return "cd " + shellPath(dir) + R"( || exit 3
for s in /opt/ros/*/setup.bash; do [ -f "$s" ] && printf 'setup\t%s\n' "$s" && break; done
find "$PWD" \( -name build -o -name install -o -name log -o -name site-packages -o -name .git \) -prune -o -name package.xml -print |
while IFS= read -r xml; do
  pkg=${xml%/package.xml}
  # The workspace is the nearest folder above that colcon built in; not every one keeps its packages in src/.
  ws=${pkg%/*}
  while [ -n "$ws" ] && [ ! -f "$ws/install/.colcon_install_layout" ]; do ws=${ws%/*}; done
  [ -n "$ws" ] || continue
  printf 'ws\t%s\n' "$ws"
  grep -qs merged "$ws/install/.colcon_install_layout" && printf 'merged\t%s\n' "$ws"
  name=$(sed -n 's:.*<name>[[:space:]]*\([^<[:space:]]*\).*:\1:p' "$xml" | head -n 1)
  share=$ws/install/$name/share/$name
  [ -d "$share" ] || share=$ws/install/share/$name
  [ -d "$share" ] || continue
  find "$pkg" -type f \( -name '*.yaml' -o -name '*.yml' \) | while IFS= read -r file; do
    installed=$share/${file#"$pkg"/}
    [ -f "$installed" ] || continue
    if [ "$file" -ef "$installed" ]; then printf 'linked\t%s\n' "$ws"
    elif ! cmp -s "$file" "$installed"; then printf 'stale\t%s\t%s\t%s\n' "$ws" "$name" "${file#"$pkg"/}"; fi
  done
done
)";
}

QString Builder::buildScript(const BuildScan & scan, const BuildSettings & settings)
{
  QStringList steps;
  const QString setup = settings.setup.trimmed().isEmpty() ? scan.setup : settings.setup.trimmed();
  if (!setup.isEmpty()) steps << "source " + shellPath(setup);
  bool any = false;
  for (const auto & w : scan.workspaces) {
    if (w.stale.isEmpty()) continue;
    any = true;
    QStringList args{"colcon", "build", "--packages-select"};
    for (const auto & p : w.stale.keys()) args << shellQuote(p);
    if (settings.workers > 0) args << "--parallel-workers" << QString::number(settings.workers);
    if (w.linked) args << "--symlink-install";  // as it was built: mixing the two breaks a workspace
    if (w.merged) args << "--merge-install";
    for (const auto & a : QProcess::splitCommand(settings.extra)) args << shellQuote(a);
    const QString jobs = settings.jobs > 0 ? QString("MAKEFLAGS=-j%1 ").arg(settings.jobs) : QString();
    steps << "cd " + shellPath(w.path) << jobs + args.join(' ') + " 2>&1 | cat";  // cat: plain output, no status line
  }
  return any ? "set -o pipefail; " + steps.join(" && ") : QString();
}

QProcess * Builder::start(const QString & repo, const QString & script, bool terminal)
{
  auto * p = new QProcess(this);
  p->setProcessChannelMode(terminal ? QProcess::MergedChannels : QProcess::SeparateChannels);
  if (const auto remote = RemotePath::parse(repo)) {
    // The build gets a terminal, so that Ctrl+C or a lost connection stops it on the other side too, and a connection
    // of its own: over a shared one ssh turns the terminal's Ctrl+C off.
    p->start("ssh", (terminal ? QStringList{"-tt", "-o", "ControlPath=none"} : QStringList{}) + sshArgs(remote->host, "bash -c " + shellQuote(script)));
  } else {
    p->setChildProcessModifier([] { ::setsid(); });  // own group: cancel reaches colcon and the compilers
    p->start("bash", {"-c", script});
  }
  if (!terminal) p->closeWriteChannel();
  return p;
}

void Builder::scan(const QString & repo, std::function<void(const BuildScan &)> done)
{
  if (scan_) {
    scan_->disconnect(this);
    scan_->kill();
    connect(scan_, &QProcess::finished, scan_, &QObject::deleteLater);
  }
  const auto remote = RemotePath::parse(repo);
  scan_ = start(repo, scanScript(remote ? remote->path : repo), false);
  connect(scan_, &QProcess::finished, this, [this, done](int code) {
    auto * p = std::exchange(scan_, nullptr);
    p->deleteLater();
    BuildScan result = BuildScan::parse(QString::fromUtf8(p->readAllStandardOutput()));
    if (code != 0) {
      result.error = QString::fromUtf8(p->readAllStandardError()).trimmed().section('\n', -1);
      if (result.error.isEmpty()) result.error = tr("Cannot read the repo");
    }
    done(result);
  });
}

void Builder::build(const QString & repo, const QString & script)
{
  if (build_) return;
  cancelled_ = false;
  remote_ = RemotePath::parse(repo).has_value();
  build_ = start(repo, script, true);
  connect(build_, &QProcess::readyRead, this, [this] {
    emit output(QString::fromUtf8(build_->readAll()).remove('\r'));
  });
  connect(build_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
    std::exchange(build_, nullptr)->deleteLater();
    emit finished(code == 0 && status == QProcess::NormalExit && !cancelled_, cancelled_);
  });
}

void Builder::cancel()
{
  if (!build_) return;
  cancelled_ = true;
  if (remote_) build_->write("\x03");
  else if (build_->processId() > 0) ::kill(-pid_t(build_->processId()), SIGINT);
}
