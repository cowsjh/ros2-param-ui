#include "nav_dialog.hpp"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <algorithm>

namespace {
const QString kService = "/manage_nodes";
enum Command { kStartup = 0, kReset = 3 };  // of nav2_msgs/srv/ManageLifecycleNodes
constexpr int kCommandMs = 150000;  // a costmap alone waits a minute for its transform

QStringList nodeNames(const QVariant & v)
{
  QStringList out;
  for (const auto & n : v.toList()) out << (n.toString().startsWith('/') ? n.toString() : "/" + n.toString());
  return out;
}
}  // namespace

NavDialog::NavDialog(RosClient & ros, std::function<QVariant(const QString &, const QString &)> value, std::function<QStringList()> errors, QWidget * parent)
: QDialog(parent), ros_(ros), value_(std::move(value)), errors_(std::move(errors))
{
  setObjectName("navDialog");
  setWindowTitle(tr("Nav2"));
  resize(820, 520);
  list_ = new QTreeWidget;
  list_->setObjectName("navList");
  list_->setHeaderLabels({tr("Node"), tr("State"), tr("Last error since this program started")});
  list_->setRootIsDecorated(false);
  list_->setUniformRowHeights(true);
  list_->header()->resizeSection(0, 220);
  list_->header()->resizeSection(1, 110);
  transform_ = new QLabel;
  transform_->setObjectName("navTransform");
  transform_->setWordWrap(true);
  state_ = new QLabel;
  state_->setObjectName("navState");
  state_->setWordWrap(true);
  restart_ = new QPushButton(tr("Restart Nav2"));
  restart_->setObjectName("navRestart");
  stop_ = new QPushButton(tr("Stop Nav2"));
  stop_->setObjectName("navStop");
  auto * close = new QPushButton(tr("Close"));
  for (auto * b : {restart_, stop_, close}) b->setAutoDefault(false);
  auto * buttons = new QHBoxLayout;
  buttons->addWidget(state_, 1);
  buttons->addWidget(stop_);
  buttons->addWidget(restart_);
  buttons->addWidget(close);
  auto * layout = new QVBoxLayout(this);
  layout->addWidget(transform_);
  layout->addWidget(list_, 1);
  layout->addLayout(buttons);
  connect(close, &QPushButton::clicked, this, &QDialog::close);
  auto managers = [this] {
    QStringList all;
    for (const auto & [m, _] : managed_) all << m;  // by name: localization comes before navigation
    return all;
  };
  connect(restart_, &QPushButton::clicked, this, [this, managers] {
    if (QMessageBox::question(this, tr("Restart Nav2"), tr("Reset all Nav2 nodes and start them again? A running goal is cancelled.\n\n"
      "Without a pose, set the 2D Pose Estimate in RViz within a minute after the start."), QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)
      command(managers(), {kReset, kStartup});
  });
  connect(stop_, &QPushButton::clicked, this, [this, managers] {
    if (QMessageBox::question(this, tr("Stop Nav2"), tr("Reset all Nav2 nodes? A running goal is cancelled. The processes keep running."),
      QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
    QStringList all = managers();
    std::reverse(all.begin(), all.end());
    command(all, {kReset});
  });
  auto * timer = new QTimer(this);
  connect(timer, &QTimer::timeout, this, [this] { if (isVisible()) refresh(); });
  timer->start(1500);
}

void NavDialog::showEvent(QShowEvent * event)
{
  QDialog::showEvent(event);
  ros_.followTransforms("nav", true);
  refresh();
}

void NavDialog::hideEvent(QHideEvent * event)
{
  ros_.followTransforms("nav", false);
  QDialog::hideEvent(event);
}

void NavDialog::refresh()
{
  types_.clear();
  managed_.clear();
  for (const auto & [name, s] : ros_.graph().services) {
    if (!name.endsWith(kService) || !s.type.endsWith("/ManageLifecycleNodes")) continue;
    const QString manager = name.chopped(kService.size());
    types_[manager] = s.type;
    managed_[manager] = nodeNames(value_(manager, "node_names"));
  }

  const QStringList errors = errors_();
  QStringList nodes;
  for (const auto & [_, n] : managed_) nodes << n;
  for (const auto & n : nodes) {
    QTreeWidgetItem * item = nullptr;
    for (int i = 0; i < list_->topLevelItemCount(); ++i) if (list_->topLevelItem(i)->text(0) == n) item = list_->topLevelItem(i);
    if (!item) item = new QTreeWidgetItem(list_, {n, "…"});
    // Lines are "19:34:05  node: text"; a costmap logs under its own name, "global_costmap.global_costmap".
    const QString logger = "  " + QString(n).remove(0, 1).replace('/', '.');
    const auto last = std::find_if(errors.rbegin(), errors.rend(), [&](const QString & e) { return e.contains(logger + ":") || e.contains(logger + "."); });
    item->setText(2, last == errors.rend() ? QString() : *last);
    item->setToolTip(2, item->text(2));
    ros_.lifecycleState(n, [self = QPointer<NavDialog>(this), n](const QString & state) { if (self) self->states_[n] = state, self->showState(n); });
  }
  for (int i = list_->topLevelItemCount() - 1; i >= 0; --i)
    if (!nodes.contains(list_->topLevelItem(i)->text(0))) delete list_->takeTopLevelItem(i);
  restart_->setEnabled(!busy_ && !nodes.isEmpty());
  stop_->setEnabled(!busy_ && !nodes.isEmpty());
  const QString none = tr("No Nav2 lifecycle manager is running here."), unread = tr("Reading which nodes Nav2 has…");
  if (!busy_ && nodes.isEmpty()) state_->setText(managed_.empty() ? none : unread);
  else if (!busy_ && (state_->text() == none || state_->text() == unread)) state_->clear();

  // What costmaps and bt_navigator wait for.
  QString global = value_("/bt_navigator", "global_frame").toString(), base = value_("/bt_navigator", "robot_base_frame").toString();
  if (global.isEmpty()) global = "map";
  if (base.isEmpty()) base = "base_link";
  const auto all = ros_.transforms();
  QString at = base;
  for (size_t i = 0; i <= all.size() && at != global && all.count(at); ++i) at = all.at(at).parent;
  transform_->setVisible(!nodes.isEmpty());
  transform_->setText(at == global ? tr("TF from %1 to %2 is there.").arg(global, base) :
    "<span style='color:#ff8f8f'>" + tr("No TF from %1 to %2: it ends at %3. Nav2 cannot start without it. Set the 2D Pose Estimate in RViz.").arg(global, base, at).toHtmlEscaped() + "</span>");
}

void NavDialog::showState(const QString & node)
{
  for (int i = 0; i < list_->topLevelItemCount(); ++i) {
    auto * item = list_->topLevelItem(i);
    if (item->text(0) != node) continue;
    const QString & s = states_[node];
    const QColor color = s == "active" ? 0x99eb00 : s.isEmpty() ? 0xff8f8f : 0xf0b454;
    QPixmap dot(10, 10);
    dot.fill(Qt::transparent);
    QPainter p(&dot);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color, 1.5));
    if (s == "active") p.setBrush(color);
    p.drawEllipse(QRectF(1, 1, 8, 8));
    p.end();
    item->setIcon(1, dot);
    item->setText(1, s.isEmpty() ? tr("no answer") : s);
  }
}

// Nav2's own reset gives up when a node is unconfigured already, as after a node that could not be configured.
void NavDialog::cleanUp(QStringList nodes, std::function<void(const QString &)> done)
{
  if (nodes.isEmpty()) return done({});
  const QString node = nodes.back();
  const QPointer<NavDialog> self(this);
  ros_.lifecycleState(node, [=, this](const QString & state) mutable {
    if (!self) return;
    if (state == "unconfigured") {
      nodes.removeLast();
      return cleanUp(nodes, done);
    }
    const int transition = state == "active" ? 4 : state == "inactive" ? 2 : 0;  // deactivate, clean up
    if (!transition) return done(node);
    ros_.callService(node + "/change_state", "lifecycle_msgs/srv/ChangeState", QString("transition: {id: %1}").arg(transition), 30000,
      [=, this](const QString & response, const QString &) {
        if (!self) return;
        if (!response.contains("success: true")) return done(node);
        cleanUp(nodes, done);  // an active one takes a second round
      });
  });
}

void NavDialog::command(QStringList managers, QList<int> commands)
{
  // Localization has to be up before navigation starts, and everything is reset before anything starts.
  struct Step { QString manager; int command; };
  auto steps = std::make_shared<QList<Step>>();
  for (int c : commands)
    for (const auto & m : managers) steps->append({m, c});
  busy_ = true;
  restart_->setEnabled(false);
  stop_->setEnabled(false);
  auto next = std::make_shared<std::function<void()>>();
  *next = [this, steps, next, self = QPointer<NavDialog>(this)] {
    if (!self) return;
    auto end = [this, next](const QString & text) {
      busy_ = false;
      state_->setText(text);
      refresh();
      QTimer::singleShot(0, this, [next] { *next = {}; });  // it holds itself
    };
    if (steps->isEmpty()) return end(tr("Done"));
    const Step s = steps->takeFirst();
    state_->setText(s.command == kReset ? tr("Resetting %1…").arg(s.manager) : tr("Starting %1…").arg(s.manager));
    ros_.callService(s.manager + kService, types_[s.manager], QString("command: %1").arg(s.command), kCommandMs,
      [this, s, next, end, self](const QString & response, const QString & error) {
        if (!self) return;
        if (error.isEmpty() && response.contains("success: true")) return (*next)();
        if (error.isEmpty() && s.command == kReset)
          return cleanUp(managed_[s.manager], [next, end](const QString & failed) { failed.isEmpty() ? (*next)() : end(tr("%1 could not be reset").arg(failed)); });
        end((s.command == kReset ? tr("%1 could not be reset.") : tr("%1 did not start.")).arg(s.manager) + " " +
          (error.isEmpty() ? tr("The list shows which node stopped it.") : error));
      });
  };
  (*next)();
}
