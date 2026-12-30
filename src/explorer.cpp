#include "explorer.hpp"

#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QSet>
#include <QSplitter>
#include <QTime>
#include <QTimer>

#include "interfaces.hpp"
#include "path_delegate.hpp"
#include "plot.hpp"
#include "send_dialog.hpp"
#include "tree_text.hpp"

namespace {
const QStringList kKinds{"topic", "node", "service", "action", "package", "tf"};
constexpr int kRefreshMs = 2000;
constexpr int kMaxDepth = 6;
constexpr int kShortArray = 8;
constexpr int kLinkRole = Qt::UserRole;

QString esc(const QString & s) { return s.toHtmlEscaped(); }
QString a(const QString & kind, const QString & name, const QString & text = {})
{
  return "<a href='" + kind + ":" + esc(name) + "'>" + esc(text.isEmpty() ? name : text) + "</a>";
}
QString dim(const QString & s) { return "<span style='color:#8d98a5'>" + esc(s) + "</span>"; }
QString onceLink(const QString & path, const QString & text)
{
  return "<a style='color:#e6ebf0' title='" + QObject::tr("Click: receive one message. Right click: plot") + "' href='once:" + esc(path) + "'>" + esc(text) + "</a>";
}
QString row(const QStringList & cells)
{
  QString r = "<tr>";
  for (const auto & c : cells) r += "<td style='padding:3px 18px 3px 0'>" + c + "</td>";
  return r + "</tr>";
}
QString section(const QString & title, const QStringList & rows)
{
  return "<h3>" + esc(title) + " " + dim(QString::number(rows.size())) + "</h3>" +
    (rows.isEmpty() ? dim(QObject::tr("none")) : "<table>" + rows.join(QString()) + "</table>");
}

// Without the constants: they have their own list, on the page of their type.
struct Received {
  const FieldValues & values;
  const QSet<QString> & full;
};

void fieldRows(const std::vector<Field> & fields, int depth, QStringList & rows, const Received * live, const QString & prefix = {})
{
  for (const auto & f : fields) {
    if (f.constant) continue;
    const QString path = prefix + f.name;
    QString name = esc(f.name), value = f.value.isEmpty() ? QString() : dim(QObject::tr("default ") + f.value);
    if (live) {
      name = onceLink(path, f.name);
      if (const auto it = live->values.find(path); it != live->values.end())
        value = "<span style='color:#b5f53d'>" + esc(it->second.text(live->full.contains(path) ? FieldValue::kKept : kShortArray)) + "</span>";
    }
    rows << row({TreeText::indent(depth) + name, f.of.isEmpty() ? dim(f.type) : a("type", f.of, f.type), value, dim(f.comment)});
    if (f.of.isEmpty() || depth >= kMaxDepth) continue;
    auto inner = loadInterface(f.of);
    if (f.of == "builtin_interfaces/msg/Time" || f.of == "builtin_interfaces/msg/Duration")  // everyone knows these two
      for (auto & part : inner.parts) for (auto & i : part) i.comment.clear();
    if (!inner.parts.empty()) fieldRows(inner.parts[0], depth + 1, rows, live, path + ".");
  }
}
}  // namespace

Explorer::Explorer(RosClient & ros, std::function<Packages()> packages, QWidget * parent)
: QWidget(parent, Qt::Window), ros_(ros), readPackages_(std::move(packages))
{
  setObjectName("explorer");
  setWindowTitle(tr("ROS 2 Explorer"));
  resize(1100, 700);
  auto * side = new QWidget;
  auto * sideLayout = new QVBoxLayout(side);
  auto * kinds = new QHBoxLayout;
  kinds->setSpacing(4);
  kinds_ = new QButtonGroup(this);
  const QStringList names{tr("Topics"), tr("Nodes"), tr("Services"), tr("Actions"), tr("Packages"), tr("TF")};
  for (int i = 0; i < names.size(); ++i) {
    auto * b = new QPushButton(names[i]);
    b->setCheckable(true);
    b->setProperty("role", "kind");
    kinds_->addButton(b, i);
    kinds->addWidget(b);
  }
  kinds_->button(0)->setChecked(true);
  search_ = new QLineEdit;
  search_->setObjectName("explorerSearch");
  search_->setPlaceholderText(tr("Search names and types"));
  search_->setClearButtonEnabled(true);
  list_ = new QListWidget;
  list_->setObjectName("explorerList");
  list_->setItemDelegate(new PathDelegate(this));
  list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  sideLayout->addLayout(kinds);
  sideLayout->addWidget(search_);
  sideLayout->addWidget(list_);

  auto * main = new QWidget;
  auto * mainLayout = new QVBoxLayout(main);
  backButton_ = new QPushButton(tr("Back"));
  backButton_->setObjectName("explorerBack");
  backButton_->setShortcut(QKeySequence::Back);
  text_ = new TreeText;
  text_->setObjectName("explorerText");
  text_->setOpenLinks(false);
  text_->document()->setDefaultStyleSheet("a { color: #6db3f7; text-decoration: none; } h2 { font-size: x-large; } h3 { font-size: medium; }");
  rate_ = new QLabel;
  rate_->setObjectName("explorerRate");
  auto * bar = new QHBoxLayout;
  bar->addWidget(backButton_);
  bar->addSpacing(8);
  bar->addWidget(rate_, 1);
  send_ = new QPushButton;
  send_->setObjectName("explorerSend");
  bar->addWidget(send_);
  connect(send_, &QPushButton::clicked, this, [this] {
    const bool service = link_.startsWith("service:");
    const QString name = link_.section(':', 1);
    const auto & from = service ? graph_.services : link_.startsWith("action:") ? graph_.actions : graph_.topics;
    if (const auto it = from.find(name); it != from.end()) (new SendDialog(ros_, service, name, it->second.type, this))->show();
  });
  mainLayout->addLayout(bar);
  connect(rate_, &QLabel::linkActivated, this, [this] { measure(true); });
  mainLayout->addWidget(text_);

  auto * splitter = new QSplitter;
  splitter->addWidget(side);
  splitter->addWidget(main);
  splitter->setChildrenCollapsible(false);
  splitter->setSizes({460, 640});
  splitter->setStretchFactor(1, 1);
  auto * layout = new QVBoxLayout(this);
  layout->setContentsMargins({});
  layout->addWidget(splitter);

  connect(kinds_, &QButtonGroup::idClicked, this, [this](int id) {
    if (kKinds[id] == "tf") open("tf:");  // the whole tree
    else fillList();
  });
  connect(search_, &QLineEdit::textChanged, this, [this] { fillList(); });
  connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem * item) {
    if (item) open(item->data(kLinkRole).toString());
  });
  connect(text_, &QTextBrowser::anchorClicked, this, [this](const QUrl & url) {
    if (url.scheme() == "once") receive(url.path());
    else open(url.toString());
  });
  text_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(text_, &QTextBrowser::customContextMenuRequested, this, &Explorer::showMenu);
  connect(backButton_, &QPushButton::clicked, this, [this] {
    if (back_.isEmpty()) return;
    const QString to = back_.takeLast();
    link_.clear();  // not a step to come back to
    open(to);
  });
  auto * timer = new QTimer(this);
  connect(timer, &QTimer::timeout, this, [this] { if (isVisible()) refresh(); });
  timer->start(kRefreshMs);
  auto * rateTimer = new QTimer(this);
  connect(rateTimer, &QTimer::timeout, this, &Explorer::showRate);
  rateTimer->start(500);
  refresh();
  search_->setFocus();
}

void Explorer::open(const QString & link)
{
  if (link == link_) return;
  if (!link_.isEmpty()) back_ << link_;
  link_ = link;
  if (const int kind = int(kKinds.indexOf(link.section(':', 0, 0))); kind >= 0) kinds_->button(kind)->setChecked(true);
  values_.clear();
  full_.clear();
  received_.clear();
  fillList();
  showPage();
  measure();
}

// Only the topic on the page is subscribed to, and only while the window is open.
void Explorer::measure(bool evenIfLarge)
{
  const QString topic = isVisible() && link_.startsWith("topic:") ? link_.section(':', 1) : QString();
  if (topic == measuring_ && !evenIfLarge) return;
  measuring_ = topic;
  since_.invalidate();
  rate_->clear();
  ros_.measure({}, {});
  if (!evenIfLarge) ros_.once({}, {}, {});
  const auto it = graph_.topics.find(topic);
  if (it == graph_.topics.end()) {
    measuring_.clear();  // the next refresh may have it
    return;
  }
  static const QStringList large{"sensor_msgs/msg/Image", "sensor_msgs/msg/PointCloud2"};
  if (!large.contains(it->second.type)) receive();
  if (large.contains(it->second.type) && !evenIfLarge) {
    rate_->setText("<a style='color:#6db3f7' href='#'>" + tr("Measure Hz") + "</a> " + dim(tr("(loads the network: large messages)")));
  } else if (ros_.measure(topic, it->second.type)) {
    since_.start();
    showRate();
  } else {
    rate_->setText(tr("Hz unknown: %1 is not installed on this PC").arg(it->second.type.section('/', 0, 0)));
  }
}

void Explorer::receive(const QString & path)
{
  const auto it = graph_.topics.find(link_.section(':', 1));
  if (!link_.startsWith("topic:") || it == graph_.topics.end()) return;
  received_ = tr("Waiting for a message…");
  showPage();
  ros_.once(it->first, it->second.type, [this, path](const FieldValues & values, const QString & error) {
    const QString now = QTime::currentTime().toString("HH:mm:ss");
    received_ = !error.isEmpty() ? tr("Cannot be read: %1").arg(error) : path.isEmpty() ? tr("Received %1").arg(now) : tr("%1 received %2").arg(path, now);
    if (path.isEmpty()) full_.clear();
    else full_ << path;
    for (const auto & [at, value] : values)
      if (path.isEmpty() || at == path || at.startsWith(path + ".")) values_[at] = value;
    showPage();
  });
}

void Explorer::showRate()
{
  if (!since_.isValid()) return;
  const double hz = ros_.measuredHz();
  rate_->setText(hz == 0 && since_.elapsed() < 2500 ? tr("Measuring…") : tr("%1 Hz").arg(hz, 0, 'f', 2));
}

void Explorer::refresh()
{
  ros_.followTransforms("explorer", isVisible() && kKinds[kinds_->checkedId()] == "tf");
  graph_ = ros_.graph();
  packages_ = readPackages_();
  fillList();
  showPage();
  measure();
}

void Explorer::fillList()
{
  const QString kind = kKinds[kinds_->checkedId()];
  std::map<QString, QString> all;  // name -> what stands behind it
  if (kind == "topic") for (const auto & [n, t] : graph_.topics) all[n] = t.type;
  if (kind == "node") for (const auto & [n, _] : graph_.nodes) all[n] = packages_.count(n) ? packages_.at(n) : QString();
  if (kind == "service") for (const auto & [n, t] : graph_.services) all[n] = t.type;
  if (kind == "action") for (const auto & [n, t] : graph_.actions) all[n] = t.type;
  if (kind == "tf") {
    for (const auto & [child, t] : ros_.transforms()) all[child], all[t.parent];
  }
  if (kind == "package") {
    for (const auto & [_, p] : packages_) if (!p.isEmpty()) all[p];
    for (const auto * m : {&graph_.topics, &graph_.services, &graph_.actions})
      for (const auto & [_, t] : *m) all[t.type.section('/', 0, 0)];
  }
  QSignalBlocker block(list_);
  const int scroll = list_->verticalScrollBar()->value();
  const QString find = search_->text().trimmed();
  list_->clear();
  for (const auto & [name, behind] : all) {
    if (!name.contains(find, Qt::CaseInsensitive) && !behind.contains(find, Qt::CaseInsensitive)) continue;
    auto * item = new QListWidgetItem(name, list_);
    item->setData(kLinkRole, kind + ":" + name);
    if (kind == "node") item->setData(PathDelegate::kPathRole, behind);  // its package; an interface is on the page
    item->setToolTip(name + (behind.isEmpty() ? QString() : "\n" + behind));
    if (kind + ":" + name == link_) list_->setCurrentItem(item);
  }
  list_->doItemsLayout();  // else the scroll bar has no range yet
  list_->verticalScrollBar()->setValue(scroll);
  // A link followed on the right shows its item here, a refresh leaves the list where the user scrolled it.
  if (link_ != scrolledTo_ && list_->currentItem()) list_->scrollToItem(list_->currentItem());
  scrolledTo_ = link_;
}

void Explorer::showPage()
{
  backButton_->setEnabled(!back_.isEmpty());
  const bool service = graph_.services.count(link_.section(':', 1)) && link_.startsWith("service:");
  const bool action = link_.startsWith("action:") && graph_.actions.count(link_.section(':', 1));
  send_->setVisible(action || service || (graph_.topics.count(link_.section(':', 1)) && link_.startsWith("topic:")));
  send_->setText(action ? tr("Send goal…") : service ? tr("Call…") : tr("Publish…"));
  const QString html = link_.isEmpty() ? dim(tr("Select a topic, node, service, action or package. Every blue name leads further.")) : page(link_);
  if (shown_ == link_ + html) return;
  const int scroll = shown_.startsWith(link_ + "<") ? text_->verticalScrollBar()->value() : 0;
  shown_ = link_ + html;
  text_->setHtml(html);
  text_->verticalScrollBar()->setValue(scroll);
}

QString Explorer::page(const QString & link) const
{
  const QString kind = link.section(':', 0, 0), name = link.section(':', 1);
  const QString title = "<h2>" + esc(name) + "</h2>";
  auto gone = [&] { return title + dim(tr("Not running now.")); };
  auto ends = [&](const std::vector<RosGraph::End> & all) {
    QStringList rows;
    for (const auto & e : all) rows << row({e.node.contains("_UNKNOWN_") ? dim(tr("node not known yet")) : a("node", e.node), dim(e.qos)});
    return rows;
  };

  if (kind == "type") return interfacePage(name);
  if (kind == "tf") return transformPage(name);
  if (kind == "topic" || kind == "service" || kind == "action") {
    const auto & from = kind == "topic" ? graph_.topics : kind == "service" ? graph_.services : graph_.actions;
    const auto it = from.find(name);
    if (it == from.end()) return gone();
    const auto & t = it->second;
    QString html = kind != "topic" ? title : "<h2>" + onceLink({}, name) + "</h2><p>" +
      dim(received_.isEmpty() ? tr("Click the name to receive one message, or a field for that field") : received_) + "</p>";
    html += "<p>" + dim(kind == "topic" ? tr("Message ") : tr("Type ")) + a("type", t.type) + "</p>";
    html += section(kind == "topic" ? tr("Published by") : tr("Served by"), ends(t.out));
    if (kind != "service") html += section(kind == "topic" ? tr("Subscribed by") : tr("Followed by"), ends(t.in));
    // The fields right here: what is in it is the usual next question.
    return html + interfacePage(t.type, kind == "topic").replace("<h2>", "<hr><h2>");
  }
  if (kind == "node") {
    const auto it = graph_.nodes.find(name);
    if (it == graph_.nodes.end()) return gone();
    QString html = title;
    if (const auto p = packages_.find(name); p != packages_.end() && !p->second.isEmpty())
      html += "<p>" + dim(tr("Its YAML is in the package ")) + a("package", p->second) + "</p>";
    auto uses = [&](const std::map<QString, RosGraph::Item> & all, const QString & of, bool out) {
      QStringList rows;
      for (const auto & [n, t] : all)
        for (const auto & e : out ? t.out : t.in)
          if (e.node == name) { rows << row({a(of, n), a("type", t.type)}); break; }
      return rows;
    };
    return html + section(tr("Publishes"), uses(graph_.topics, "topic", true)) + section(tr("Subscribes to"), uses(graph_.topics, "topic", false)) +
      section(tr("Services"), uses(graph_.services, "service", true)) + section(tr("Actions it serves"), uses(graph_.actions, "action", true)) +
      section(tr("Actions it follows"), uses(graph_.actions, "action", false));
  }
  if (kind == "package") {
    const QString folder = packageFolder(name);
    QStringList nodes, used, rest;
    for (const auto & [n, p] : packages_) if (p == name) nodes << row({a("node", n)});
    std::map<QString, QStringList> at;
    for (const auto & [n, t] : graph_.topics) at[t.type] << a("topic", n);
    for (const auto & [n, t] : graph_.services) at[t.type] << a("service", n);
    for (const auto & [n, t] : graph_.actions) at[t.type] << a("action", n);
    for (const auto & i : interfacesOf(name)) (at.count(i) ? used : rest) << row({a("type", i, i.section('/', 1)), at[i].join(", ")});
    return title + "<p>" + dim(folder.isEmpty() ? tr("Not installed on this PC") : folder) + "</p>" + section(tr("Running nodes with their YAML here"), nodes) +
      section(tr("Interfaces in use"), used) + section(tr("Other interfaces"), rest);
  }
  return gone();
}

QString Explorer::transformPage(const QString & frame) const
{
  const auto all = ros_.transforms();
  if (all.empty()) return "<h2>TF</h2>" + dim(tr("No transforms received on /tf and /tf_static yet."));
  auto red = [](const QString & s) { return "<span style='color:#ff8f8f'>" + esc(s) + "</span>"; };
  std::map<QString, QStringList> children;
  for (const auto & [child, t] : all) children[t.parent] << child;
  QStringList roots;
  for (const auto & [parent, _] : children) if (!all.count(parent)) roots << parent;

  QString html = "<h2>" + (frame.isEmpty() ? QString("TF") : esc(frame)) + "</h2>";
  if (const auto it = all.find(frame); it != all.end()) {
    const auto & t = it->second;
    auto three = [](const double * v, int digits) { return QString("%1, %2, %3").arg(v[0], 0, 'f', digits).arg(v[1], 0, 'f', digits).arg(v[2], 0, 'f', digits); };
    html += "<table>" + row({dim(tr("Parent")), a("tf", t.parent)}) + row({dim(tr("Position x, y, z")), three(t.xyz, 4) + " m"}) +
      row({dim(tr("Roll, pitch, yaw")), three(t.rpy, 2) + "°"}) + "</table>";
  }
  if (roots.size() > 1)
    html += "<p>" + red(tr("Not connected: %1 separate trees (%2). A lookup between them fails.").arg(roots.size()).arg(roots.join(", "))) + "</p>";
  QStringList rows;
  QSet<QString> seen;  // two publishers can make a circle
  std::function<void(const QString &, int)> add = [&](const QString & name, int depth) {
    if (seen.contains(name)) return;
    seen << name;
    QString state;
    if (const auto it = all.find(name); it != all.end()) {
      const auto & t = it->second;
      state = t.fixed ? dim(tr("static")) : t.age > 2 ? red(tr("no update for %1 s").arg(t.age, 0, 'f', 0)) : dim(tr("%1 Hz").arg(t.hz, 0, 'f', 1));
    }
    const QString link = a("tf", name);
    rows << row({TreeText::indent(depth) + (name == frame ? "<b>" + link + "</b>" : link), state});
    for (const auto & c : children[name]) add(c, depth + 1);
  };
  for (const auto & r : roots) add(r, 0);
  for (const auto & [child, _] : all) add(child, 0);  // what is left goes in a circle
  return html + "<h3>" + tr("Tree") + "</h3><table>" + rows.join(QString()) + "</table>";
}

void Explorer::showMenu(const QPoint & at)
{
  const QString link = text_->anchorAt(at), path = link.section(':', 1);
  const auto topic = graph_.topics.find(link_.section(':', 1));
  if (!link.startsWith("once:") || path.isEmpty() || topic == graph_.topics.end()) {
    std::unique_ptr<QMenu> menu(text_->createStandardContextMenu(at));
    menu->exec(text_->viewport()->mapToGlobal(at));
    return;
  }
  QMenu menu(this);
  const auto value = values_.find(path);
  auto plots = [](const QString & v) { bool ok = false; v.toDouble(&ok); return ok || v == "true" || v == "false"; };
  if (value == values_.end() || value->second.first.isEmpty()) {
    menu.addAction(tr("Receive a message first: click the name"))->setEnabled(false);
  } else {
    const auto & v = value->second;
    auto plot = [this, name = topic->first, type = topic->second.type, path](int index) {
      if (!plot_) plot_ = new Plot(ros_, this);
      const QString why = plot_->add(name, type, path, index);
      plot_->show();
      plot_->raise();
      if (!why.isEmpty()) QMessageBox::information(plot_, tr("Plot"), why);
    };
    if (!plots(v.first[0])) menu.addAction(tr("Not a number: cannot be plotted"))->setEnabled(false);
    else if (!v.list) menu.addAction(tr("Plot"), this, [plot] { plot(-1); });
    else for (int i = 0; i < std::min<int>(12, int(v.first.size())); ++i) menu.addAction(tr("Plot [%1]  %2").arg(i).arg(v.first[i]), this, [plot, i] { plot(i); });
    menu.addAction(tr("Copy value"), this, [text = v.text(FieldValue::kKept)] { QApplication::clipboard()->setText(text); });
  }
  menu.exec(text_->viewport()->mapToGlobal(at));
}

QString Explorer::interfacePage(const QString & type, bool live) const
{
  const Received received{values_, full_};
  const auto i = loadInterface(type);
  QString html = "<h2>" + esc(type) + "</h2><p>" + dim(tr("Package ")) + a("package", type.section('/', 0, 0)) + "</p>";
  if (!i.error.isEmpty()) return html + dim(i.error);
  if (!i.comment.isEmpty()) html += "<p>" + dim(i.comment) + "</p>";
  const QStringList parts = i.parts.size() == 1 ? QStringList{tr("Fields")} :
    i.parts.size() == 2 ? QStringList{tr("Request"), tr("Response")} : QStringList{tr("Goal"), tr("Result"), tr("Feedback")};
  for (size_t n = 0; n < i.parts.size() && n < size_t(parts.size()); ++n) {
    QStringList rows;
    fieldRows(i.parts[n], 0, rows, live ? &received : nullptr);
    html += "<h3>" + esc(parts[n]) + "</h3>" + (rows.isEmpty() ? dim(tr("empty")) : "<table>" + rows.join(QString()) + "</table>");
    QStringList constants;
    for (const auto & f : i.parts[n]) if (f.constant) constants << row({esc(f.name) + " = " + esc(f.value), dim(f.type), dim(f.comment)});
    if (!constants.isEmpty()) html += section(tr("Constants"), constants);
  }
  return html;
}
