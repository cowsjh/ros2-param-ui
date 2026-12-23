#include "explorer.hpp"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollBar>
#include <QSet>
#include <QSplitter>
#include <QTextBrowser>
#include <QTimer>

#include "interfaces.hpp"
#include "path_delegate.hpp"

namespace {
const QStringList kKinds{"topic", "node", "service", "action", "package"};
constexpr int kRefreshMs = 2000;
constexpr int kMaxDepth = 6;
constexpr int kLinkRole = Qt::UserRole;

QString esc(const QString & s) { return s.toHtmlEscaped(); }
QString a(const QString & kind, const QString & name, const QString & text = {})
{
  return "<a href='" + kind + ":" + esc(name) + "'>" + esc(text.isEmpty() ? name : text) + "</a>";
}
QString dim(const QString & s) { return "<span style='color:#8d98a5'>" + esc(s) + "</span>"; }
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
void fieldRows(const std::vector<Field> & fields, int depth, QStringList & rows)
{
  for (const auto & f : fields) {
    const QString indent = QString("&nbsp;").repeated(depth * 5);
    if (f.constant) continue;
    rows << row({indent + esc(f.name), f.of.isEmpty() ? dim(f.type) : a("type", f.of, f.type),
      f.value.isEmpty() ? QString() : esc(QObject::tr("default ") + f.value), dim(f.comment)});
    if (f.of.isEmpty() || depth >= kMaxDepth) continue;
    const auto inner = loadInterface(f.of);
    if (!inner.parts.empty()) fieldRows(inner.parts[0], depth + 1, rows);
  }
}
}  // namespace

Explorer::Explorer(std::function<RosGraph()> graph, std::function<Packages()> packages, QWidget * parent)
: QWidget(parent, Qt::Window), readGraph_(std::move(graph)), readPackages_(std::move(packages))
{
  setObjectName("explorer");
  setWindowTitle(tr("ROS 2 Explorer"));
  resize(1100, 700);
  auto * side = new QWidget;
  auto * sideLayout = new QVBoxLayout(side);
  auto * kinds = new QHBoxLayout;
  kinds->setSpacing(4);
  kinds_ = new QButtonGroup(this);
  const QStringList names{tr("Topics"), tr("Nodes"), tr("Services"), tr("Actions"), tr("Packages")};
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
  text_ = new QTextBrowser;
  text_->setObjectName("explorerText");
  text_->setOpenLinks(false);
  text_->document()->setDefaultStyleSheet("a { color: #6db3f7; text-decoration: none; } h2 { font-size: 20px; } h3 { font-size: 14px; }");
  mainLayout->addWidget(backButton_, 0, Qt::AlignLeft);
  mainLayout->addWidget(text_);

  auto * splitter = new QSplitter;
  splitter->addWidget(side);
  splitter->addWidget(main);
  splitter->setChildrenCollapsible(false);
  splitter->setSizes({430, 670});
  splitter->setStretchFactor(1, 1);
  auto * layout = new QVBoxLayout(this);
  layout->setContentsMargins({});
  layout->addWidget(splitter);

  connect(kinds_, &QButtonGroup::idClicked, this, [this] { fillList(); });
  connect(search_, &QLineEdit::textChanged, this, [this] { fillList(); });
  connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem * item) {
    if (item) open(item->data(kLinkRole).toString());
  });
  connect(text_, &QTextBrowser::anchorClicked, this, [this](const QUrl & url) { open(url.toString()); });
  connect(backButton_, &QPushButton::clicked, this, [this] {
    if (back_.isEmpty()) return;
    const QString to = back_.takeLast();
    link_.clear();  // not a step to come back to
    open(to);
  });
  auto * timer = new QTimer(this);
  connect(timer, &QTimer::timeout, this, [this] { if (isVisible()) refresh(); });
  timer->start(kRefreshMs);
  refresh();
}

void Explorer::open(const QString & link)
{
  if (link == link_) return;
  if (!link_.isEmpty()) back_ << link_;
  link_ = link;
  if (const int kind = int(kKinds.indexOf(link.section(':', 0, 0))); kind >= 0) kinds_->button(kind)->setChecked(true);
  fillList();
  showPage();
}

void Explorer::refresh()
{
  graph_ = readGraph_();
  packages_ = readPackages_();
  fillList();
  showPage();
}

void Explorer::fillList()
{
  const QString kind = kKinds[kinds_->checkedId()];
  std::map<QString, QString> all;  // name -> what stands behind it
  if (kind == "topic") for (const auto & [n, t] : graph_.topics) all[n] = t.type;
  if (kind == "node") for (const auto & [n, _] : graph_.nodes) all[n] = packages_.count(n) ? packages_.at(n) : QString();
  if (kind == "service") for (const auto & [n, t] : graph_.services) all[n] = t.type;
  if (kind == "action") for (const auto & [n, t] : graph_.actions) all[n] = t.type;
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
  if (kind == "topic" || kind == "service" || kind == "action") {
    const auto & from = kind == "topic" ? graph_.topics : kind == "service" ? graph_.services : graph_.actions;
    const auto it = from.find(name);
    if (it == from.end()) return gone();
    const auto & t = it->second;
    QString html = title + "<p>" + dim(kind == "topic" ? tr("Message ") : tr("Type ")) + a("type", t.type) + "</p>";
    html += section(kind == "topic" ? tr("Published by") : tr("Served by"), ends(t.out));
    if (kind != "service") html += section(kind == "topic" ? tr("Subscribed by") : tr("Followed by"), ends(t.in));
    // The fields right here: what is in it is the usual next question.
    return html + interfacePage(t.type).replace("<h2>", "<hr><h2>");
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

QString Explorer::interfacePage(const QString & type) const
{
  const auto i = loadInterface(type);
  QString html = "<h2>" + esc(type) + "</h2><p>" + dim(tr("Package ")) + a("package", type.section('/', 0, 0)) + "</p>";
  if (!i.error.isEmpty()) return html + dim(i.error);
  if (!i.comment.isEmpty()) html += "<p>" + dim(i.comment) + "</p>";
  const QStringList parts = i.parts.size() == 1 ? QStringList{tr("Fields")} :
    i.parts.size() == 2 ? QStringList{tr("Request"), tr("Response")} : QStringList{tr("Goal"), tr("Result"), tr("Feedback")};
  for (size_t n = 0; n < i.parts.size() && n < size_t(parts.size()); ++n) {
    QStringList rows;
    fieldRows(i.parts[n], 0, rows);
    html += "<h3>" + esc(parts[n]) + "</h3>" + (rows.isEmpty() ? dim(tr("empty")) : "<table>" + rows.join(QString()) + "</table>");
    QStringList constants;
    for (const auto & f : i.parts[n]) if (f.constant) constants << row({esc(f.name) + " = " + esc(f.value), dim(f.type), dim(f.comment)});
    if (!constants.isEmpty()) html += section(tr("Constants"), constants);
  }
  return html;
}
