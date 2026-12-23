#include "main_window.hpp"

#include <QButtonGroup>
#include <QDir>
#include <QFileDialog>
#include <QMessageBox>
#include <QProcess>
#include <QSettings>
#include <QSignalBlocker>
#include <QStyle>
#include <algorithm>

#include "build_dialog.hpp"
#include "demo_data.hpp"
#include "path_edit.hpp"
#include "ssh.hpp"
#include "ui_main_window.h"

namespace {
constexpr int kRealRobotDomain = 8;
constexpr int kRecentRepos = 8;

QString groupOf(const QString & name) { return name.section('.', 0, -2); }
}  // namespace

MainWindow::MainWindow(QWidget * parent)
: QMainWindow(parent), ui_(new Ui::MainWindow), domain_(qEnvironmentVariableIntValue("ROS_DOMAIN_ID"))
{
  ui_->setupUi(this);
  ui_->splitter->setSizes({250, 950});
  ui_->splitter->setStretchFactor(1, 1);
  auto * mode = new QButtonGroup(this);
  mode->addButton(ui_->runtimeButton);
  mode->addButton(ui_->yamlButton);
  auto * filter = new QButtonGroup(this);
  for (auto * b : {ui_->allButton, ui_->favoriteButton, ui_->changedButton}) {
    filter->addButton(b);
    connect(b, &QPushButton::toggled, this, &MainWindow::applyFilter);
  }
  connect(ui_->searchEdit, &QLineEdit::textChanged, this, &MainWindow::applyFilter);
  connect(ui_->revertAllButton, &QPushButton::clicked, this, [this] { for (auto * r : rows_) r->revert(); });
  ui_->domainLabel->setText(tr("Domain %1").arg(domain_));
  connect(ui_->runtimeButton, &QPushButton::toggled, this, &MainWindow::updateTopBar);
  repoEdit_ = new PathEdit;
  repoEdit_->setAccessibleName(tr("YAML repo"));
  repoEdit_->setPlaceholderText(tr("Path or host:path"));
  repoEdit_->attachTo(ui_->repoBox);
  connect(repoEdit_, &PathEdit::accepted, this, &MainWindow::setRepo);
  connect(ui_->browseButton, &QPushButton::clicked, this, [this] {
    QString start = repo();
    if (RemotePath::parse(start)) start.clear();
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Repo with the YAML files"),
      start.isEmpty() ? QDir::homePath() : start);
    if (!dir.isEmpty()) setRepo(dir);
  });
  connect(ui_->repoBox, &QComboBox::activated, this, [this] { setRepo(ui_->repoBox->currentData().toString()); });
  connect(ui_->sshButton, &QPushButton::clicked, this, &MainWindow::openSsh);
  setupBuild();
  setRepo({});
  updateTopBar();
  fillTree();
  showParams(demoParams());
}

MainWindow::~MainWindow() = default;

ParamRow * MainWindow::row(const QString & name) const
{
  auto it = std::find_if(rows_.begin(), rows_.end(), [&](auto * r) { return r->param().name == name; });
  return it == rows_.end() ? nullptr : *it;
}

QString MainWindow::repo() const { return ui_->repoBox->currentData().toString(); }

// Puts dir first in the recent list and selects it; an empty dir only loads the list.
void MainWindow::setRepo(const QString & dir)
{
  QSettings settings("param_ui", "param_ui");
  QStringList recent = settings.value("recentRepos").toStringList();
  if (!dir.isEmpty()) {
    recent.removeAll(dir);
    recent.prepend(dir);
    settings.setValue("recentRepos", recent.mid(0, kRecentRepos));
  }
  QSignalBlocker block(ui_->repoBox);
  ui_->repoBox->clear();
  recent.removeIf([](const QString & r) { return !RemotePath::parse(r) && !QDir(r).exists(); });
  recent = recent.mid(0, kRecentRepos);
  for (const auto & r : recent) ui_->repoBox->addItem(PathEdit::shorten(r), r);
  ui_->repoBox->setCurrentIndex(recent.isEmpty() ? -1 : 0);
  repoEdit_->setHistory(recent);
  ui_->sshButton->setVisible(RemotePath::parse(repo()).has_value());
  ui_->repoBox->setToolTip(repo());
  rescan();
}

// A terminal on the machine the repo is on, already in the repo.
void MainWindow::openSsh()
{
  const auto remote = RemotePath::parse(repo());
  if (!remote) return;
  const QString shell = "cd " + shellPath(remote->path) + "; exec \"$SHELL\" -l";
  // No "--" before the host: terminator trips over it, and parse() already refuses a host that starts with "-".
  if (!QProcess::startDetached("x-terminal-emulator", {"-e", "ssh", "-t", remote->host, shell}))
    QMessageBox::warning(this, windowTitle(), tr("No terminal program found (x-terminal-emulator)."));
}

void MainWindow::setupBuild()
{
  ui_->logView->hide();
  connect(ui_->logButton, &QPushButton::toggled, ui_->logView, &QWidget::setVisible);
  connect(ui_->buildButton, &QPushButton::clicked, this, &MainWindow::buildOrCancel);
  connect(ui_->settingsButton, &QPushButton::clicked, this, [this] { BuildDialog(repo(), scan_, this).exec(); });
  connect(&builder_, &Builder::output, this, [this](const QString & text) {
    ui_->logView->moveCursor(QTextCursor::End);
    ui_->logView->insertPlainText(text);
    ui_->logView->ensureCursorVisible();
  });
  connect(&builder_, &Builder::finished, this, [this](bool ok, bool cancelled) {
    ui_->repoBox->setEnabled(true);
    ui_->browseButton->setEnabled(true);
    ui_->settingsButton->setEnabled(true);
    ui_->buildButton->setText(tr("Build"));
    if (!ok) return ui_->buildStatus->setText(cancelled ? tr("Build cancelled") : tr("Build failed, see the log"));
    builder_.scan(repo(), [this](const BuildScan & scan) {
      showScan(scan);
      if (scan.error.isEmpty() && scan.stalePackages().isEmpty())
        ui_->buildStatus->setText(tr("Built. Restart the nodes to load the new values"));
    });
  });
}

void MainWindow::rescan()
{
  scan_ = {};
  ui_->buildStatus->clear();
  ui_->buildButton->setEnabled(!repo().isEmpty());
  ui_->settingsButton->setEnabled(!repo().isEmpty());
  if (!repo().isEmpty()) builder_.scan(repo(), [this](const BuildScan & scan) { showScan(scan); });
}

void MainWindow::showScan(const BuildScan & scan)
{
  scan_ = scan;
  const QStringList stale = scan.stalePackages();
  QString text;
  if (!scan.error.isEmpty()) text = scan.error;
  else if (scan.workspaces.empty()) text = tr("No built workspace: run colcon build once first");
  else if (!stale.isEmpty()) text = tr("To build: %1").arg(stale.join(", "));
  else if (scan.linked()) text = tr("YAML is linked into install: no build needed");
  else text = tr("Build is up to date");
  ui_->buildStatus->setText(text);
  ui_->buildStatus->setToolTip(text);
  ui_->buildButton->setText(stale.isEmpty() ? tr("Build") : tr("Build %1").arg(stale.size()));
}

// Looks again first: a file may have been edited outside since the last look.
void MainWindow::buildOrCancel()
{
  if (builder_.running()) return builder_.cancel();
  ui_->buildButton->setEnabled(false);
  builder_.scan(repo(), [this](const BuildScan & scan) {
    ui_->buildButton->setEnabled(true);
    showScan(scan);
    const QString script = scan.error.isEmpty() ? Builder::buildScript(scan, loadBuildSettings(repo())) : QString();
    if (script.isEmpty()) return;
    ui_->repoBox->setEnabled(false);  // the result belongs to this repo
    ui_->browseButton->setEnabled(false);
    ui_->settingsButton->setEnabled(false);
    ui_->buildButton->setText(tr("Cancel"));
    ui_->buildStatus->setText(tr("Building %1").arg(scan.stalePackages().join(", ")));
    ui_->logButton->setChecked(true);
    ui_->logView->setPlainText("$ " + script + "\n");
    builder_.build(repo(), script);
  });
}

void MainWindow::updateTopBar()
{
  const bool live = ui_->runtimeButton->isChecked();
  for (QWidget * w : std::initializer_list<QWidget *>{ui_->domainLabel, ui_->linkStatus,
      ui_->batteryStatus, ui_->speedStatus, ui_->scanStatus, ui_->navStatus, ui_->errorStatus})
    w->setVisible(live);
  const bool real = live && domain_ == kRealRobotDomain;
  ui_->realLabel->setVisible(real);
  ui_->topBar->setProperty("real", real);
  auto widgets = ui_->topBar->findChildren<QWidget *>();
  widgets << ui_->topBar;
  for (auto * w : widgets) {
    w->style()->unpolish(w);
    w->style()->polish(w);
  }
}

void MainWindow::fillTree()
{
  const std::vector<std::pair<QString, QStringList>> packages = {
    {"waffle_navigation", {"amcl", "bt_navigator", "controller_server", "local_costmap", "global_costmap",
        "planner_server", "velocity_smoother", "collision_monitor"}},
    {"waffle_bringup", {"controller_manager", "diff_drive_controller", "arm_controller", "gripper_controller"}},
    {"camera_ros", {"camera"}},
    {tr("Unknown package"), {"rviz2"}}};
  for (const auto & [package, nodes] : packages) {
    auto * top = new QTreeWidgetItem(ui_->nodeTree, {package});
    for (const auto & n : nodes) {
      auto * item = new QTreeWidgetItem(top, {n});
      if (n == "controller_server") ui_->nodeTree->setCurrentItem(item);
    }
    top->setExpanded(true);
  }
}

void MainWindow::showParams(const std::vector<Param> & params)
{
  // Node's own parameters first, then one section per prefix (plugin).
  std::vector<QString> order{""};
  for (const auto & p : params)
    if (std::find(order.begin(), order.end(), groupOf(p.name)) == order.end()) order.push_back(groupOf(p.name));
  for (const auto & g : order) {
    if (!g.isEmpty()) {
      auto * head = new QLabel(g);
      head->setProperty("role", "group");
      ui_->rowLayout->addWidget(head);
      groups_.push_back({head, g});
    }
    for (const auto & p : params) {
      if (groupOf(p.name) != g) continue;
      auto * r = new ParamRow(p, p.value);
      connect(r, &ParamRow::edited, this, &MainWindow::updateChanges);
      ui_->rowLayout->addWidget(r);
      rows_.push_back(r);
    }
  }
  ui_->rowLayout->addStretch();
  updateChanges();
}

void MainWindow::applyFilter()
{
  const QString find = ui_->searchEdit->text().trimmed();
  for (auto * r : rows_) {
    const bool pass = ui_->allButton->isChecked() || (ui_->favoriteButton->isChecked() && r->param().favorite) ||
      (ui_->changedButton->isChecked() && r->changed());
    r->setVisible(pass && r->param().name.contains(find, Qt::CaseInsensitive));
  }
  for (auto & [head, name] : groups_)
    head->setVisible(std::any_of(rows_.begin(), rows_.end(), [&, g = name](auto * r) {
      return !r->isHidden() && groupOf(r->param().name) == g;
    }));
}

void MainWindow::updateChanges()
{
  const auto n = std::count_if(rows_.begin(), rows_.end(), [](auto * r) { return r->changed(); });
  ui_->changesLabel->setText(n ? tr("%n change(s)", nullptr, int(n)).replace("(s)", n == 1 ? "" : "s") : tr("No changes"));
  ui_->changedButton->setText(n ? tr("Changed %1").arg(n) : tr("Changed"));
  ui_->revertAllButton->setEnabled(n);
  ui_->saveButton->setEnabled(n);
}
