#include "plot.hpp"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTimer>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>

#include "zoom.hpp"

namespace {
// Told apart also by colour-blind eyes on this background, in this order.
const QColor kColors[] = {0x338ced, 0xe76624, 0x00a888, 0xd28e05, 0xe24d8b, 0x0aac23};
constexpr double kKeep = 120;  // s

double nowSeconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

double niceStep(double range, int parts)
{
  const double raw = range / parts, power = std::pow(10, std::floor(std::log10(raw))), f = raw / power;
  return power * (f < 1.5 ? 1 : f < 3.5 ? 2 : f < 7.5 ? 5 : 10);
}
}  // namespace

class Plot::Canvas : public QWidget {
public:
  explicit Canvas(Plot * plot) : QWidget(plot), plot_(plot)
  {
    setObjectName("plotCanvas");
    setMouseTracking(true);
    setMinimumSize(300, 160);
  }

protected:
  void mouseMoveEvent(QMouseEvent * e) override { mouse_ = e->position() / zoomFactor(); update(); }
  void leaveEvent(QEvent *) override { mouse_.reset(); update(); }

  void paintEvent(QPaintEvent *) override
  {
    QPainter g(this);
    g.setRenderHint(QPainter::Antialiasing);
    g.fillRect(rect(), QColor(0x14171b));
    QFont at100 = font();
    at100.setPixelSize(13);
    g.setFont(at100);
    g.scale(zoomFactor(), zoomFactor());
    const QRectF all(QPointF(), QSizeF(size()) / zoomFactor()), area = all.adjusted(64, 12, -16, -28);
    const double end = plot_->pausedAt_ ? plot_->pausedAt_ : nowSeconds(), span = plot_->span_->currentData().toDouble(), start = end - span;
    double low = INFINITY, high = -INFINITY;
    for (const auto & s : plot_->series_)
      for (const auto & p : s->points)
        if (p.x() >= start && p.x() <= end && std::isfinite(p.y())) low = std::min(low, p.y()), high = std::max(high, p.y());
    const QColor muted(0x8d98a5), grid(0x2c323a);
    if (low > high) {
      g.setPen(muted);
      g.drawText(all, Qt::AlignCenter, plot_->series_.empty() ? tr("Right-click a number on a topic page of the Explorer to plot it") : tr("Waiting for messages…"));
      return;
    }
    const double pad = high > low ? 0.08 * (high - low) : std::max(1e-3, 0.1 * std::abs(high));
    low -= pad, high += pad;
    auto x = [&](double t) { return area.left() + (t - start) / span * area.width(); };
    auto y = [&](double v) { return area.bottom() - (v - low) / (high - low) * area.height(); };

    const double step = niceStep(high - low, std::max(2, int(area.height() / 60)));
    const int digits = std::clamp(int(-std::floor(std::log10(step))), 0, 9);
    for (double v = std::ceil(low / step) * step; v <= high; v += step) {
      g.setPen(std::abs(v) < step / 1000 ? QColor(0x566070) : grid);
      g.drawLine(QPointF(area.left(), y(v)), QPointF(area.right(), y(v)));
      g.setPen(muted);
      g.drawText(QRectF(0, y(v) - 9, area.left() - 8, 18), Qt::AlignRight | Qt::AlignVCenter, QString::number(std::abs(v) < step / 1000 ? 0 : v, 'f', digits));
    }
    for (int i = 0; i <= 5; ++i) {
      const double back = span * (5 - i) / 5;
      g.drawText(QRectF(x(end - back) - 40, area.bottom() + 6, 80, 18), Qt::AlignCenter, i == 5 ? tr("now") : tr("-%1 s").arg(back));
    }

    g.setClipRect(area);
    for (const auto & s : plot_->series_) {
      QPainterPath path;
      bool pen = false;
      for (const auto & p : s->points) {
        if (p.x() < start - 5 || p.x() > end || !std::isfinite(p.y())) { pen = false; continue; }
        const QPointF at(x(p.x()), y(p.y()));
        pen ? path.lineTo(at) : path.moveTo(at);
        pen = true;
      }
      g.setPen(QPen(kColors[s->color], 2));
      g.drawPath(path);
    }
    g.setClipping(false);
    if (mouse_ && area.contains(*mouse_)) hover(g, area, start + (mouse_->x() - area.left()) / area.width() * span, end, x, y);
  }

private:
  template<typename X, typename Y>
  void hover(QPainter & g, const QRectF & area, double t, double end, X x, Y y)
  {
    g.setPen(QColor(0x566070));
    g.drawLine(QPointF(mouse_->x(), area.top()), QPointF(mouse_->x(), area.bottom()));
    QStringList lines{tr("-%1 s").arg(end - t, 0, 'f', 2)};
    std::vector<int> colors;
    for (const auto & s : plot_->series_) {
      if (s->points.empty()) continue;
      const auto it = std::min_element(s->points.begin(), s->points.end(), [t](const auto & a, const auto & b) { return std::abs(a.x() - t) < std::abs(b.x() - t); });
      lines << s->name + "  " + QString::number(it->y(), 'g', 6);
      colors.push_back(s->color);
      if (!std::isfinite(it->y())) continue;
      g.setBrush(kColors[s->color]);
      g.setPen(QPen(QColor(0x14171b), 2));
      g.drawEllipse(QPointF(x(it->x()), y(it->y())), 5, 5);
    }
    int width = 0;
    for (const auto & l : lines) width = std::max(width, g.fontMetrics().horizontalAdvance(l));
    QRectF box(mouse_->x() + 14, area.top() + 6, width + 36, lines.size() * 20 + 10);
    if (box.right() > area.right()) box.moveRight(mouse_->x() - 14);
    g.setPen(QColor(0x434b56));
    g.setBrush(QColor(0x2c323a));
    g.drawRoundedRect(box, 4, 4);
    for (int i = 0; i < lines.size(); ++i) {
      const QRectF line(box.left() + 8, box.top() + 5 + 20 * i, box.width() - 16, 20);
      if (i > 0) g.fillRect(QRectF(line.left(), line.center().y() - 4, 8, 8), kColors[colors[i - 1]]);
      g.setPen(i ? QColor(0xe6ebf0) : QColor(0x8d98a5));
      g.drawText(line.adjusted(i ? 16 : 0, 0, 8, 0), Qt::AlignVCenter | Qt::AlignLeft, lines[i]);
    }
  }

  Plot * plot_;
  std::optional<QPointF> mouse_;
};

Plot::Plot(RosClient & ros, QWidget * parent) : QWidget(parent, Qt::Window), ros_(ros)
{
  setObjectName("plot");
  setWindowTitle(tr("Plot"));
  resize(900, 420);
  span_ = new QComboBox;
  for (int s : {10, 30, 60, 120}) span_->addItem(tr("Last %1 s").arg(s), s);
  span_->setCurrentIndex(1);
  pause_ = new QPushButton(tr("Pause"));
  pause_->setObjectName("plotPause");
  pause_->setCheckable(true);
  connect(pause_, &QPushButton::toggled, this, [this](bool on) { pausedAt_ = on ? nowSeconds() : 0; });
  auto * top = new QHBoxLayout;
  chips_ = new QHBoxLayout;
  top->addLayout(chips_);
  top->addStretch();
  top->addWidget(span_);
  top->addWidget(pause_);
  canvas_ = new Canvas(this);
  auto * layout = new QVBoxLayout(this);
  layout->addLayout(top);
  layout->addWidget(canvas_, 1);
  auto * timer = new QTimer(this);
  connect(timer, &QTimer::timeout, this, [this] {
    if (!isVisible()) return;
    for (const auto & s : series_) s->chip->setText(s->name + "  " + (s->points.empty() ? "…" : QString::number(s->points.back().y(), 'g', 5)) + "  ✕");
    canvas_->update();
  });
  timer->start(66);
}

QString Plot::add(const QString & topic, const QString & type, const QString & path, int index)
{
  const QString name = topic + " " + path + (index < 0 ? QString() : QString("[%1]").arg(index));
  for (const auto & s : series_) if (s->name == name) return {};
  int color = 0;
  auto used = [&](int c) { return std::any_of(series_.begin(), series_.end(), [c](const auto & s) { return s->color == c; }); };
  while (color < int(std::size(kColors)) && used(color)) ++color;
  if (color == int(std::size(kColors))) return tr("There are %1 lines already. Remove one first.").arg(color);

  auto s = std::make_unique<Series>();
  auto * raw = s.get();
  s->name = name;
  s->color = color;
  s->watch = ros_.watch(topic, type, [this, raw, path, index](double t, const FieldValues & values) {
    const auto it = values.find(path);
    if (it == values.end()) return;
    const QString text = it->second.first.value(std::max(index, 0));
    bool ok = false;
    const double v = text == "true" ? 1 : text == "false" ? 0 : text.toDouble(&ok);
    if (!ok && text != "true" && text != "false") return;
    raw->points.push_back({t, v});
    while (raw->points.front().x() < t - kKeep && !pausedAt_) raw->points.pop_front();
  });
  if (!s->watch) return tr("%1 cannot be read on this PC").arg(type);
  s->chip = new QPushButton(name + "  …  ✕");
  QPixmap mark(10, 10);
  mark.fill(kColors[color]);
  s->chip->setIcon(mark);
  s->chip->setToolTip(tr("Click to remove this line"));
  connect(s->chip, &QPushButton::clicked, this, [this, name] { remove(name); });
  chips_->addWidget(s->chip);
  series_.push_back(std::move(s));
  return {};
}

void Plot::remove(const QString & name)
{
  std::erase_if(series_, [&](const auto & s) {
    if (s->name == name) s->chip->deleteLater();
    return s->name == name;
  });
}

void Plot::closeEvent(QCloseEvent * event)
{
  while (!series_.empty()) remove(series_.back()->name);
  pause_->setChecked(false);
  QWidget::closeEvent(event);
}
