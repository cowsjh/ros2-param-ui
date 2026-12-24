#pragma once
#include <QApplication>
#include <QFile>
#include <QRegularExpression>
#include <QWidget>
#include <algorithm>

// The size of everything, in percent. The style sheet has the sizes at 100 %.
inline int zoomPercent = 100;
inline double zoomFactor() { return zoomPercent / 100.0; }
inline int px(int size) { return qRound(size * zoomFactor()); }

// A fixed size that follows the zoom; height 0 leaves the height free.
inline void fixSize(QWidget * w, int width, int height = 0)
{
  w->setProperty("fixedAt100", QSize(width, height));
  w->setFixedWidth(px(width));
  if (height) w->setFixedHeight(px(height));
}

inline void setZoom(int percent)
{
  zoomPercent = std::clamp(percent, 70, 200);
  QFile file(":/style.qss");
  if (!file.open(QIODevice::ReadOnly)) return;
  const QString at100 = file.readAll();
  static const QRegularExpression size("(radius: )?(\\d+)px");
  QString qss;
  qsizetype end = 0;
  for (const auto & m : size.globalMatch(at100)) {
    const int n = m.captured(2).toInt();
    // Lines stay thin. A radius over half the size would give square corners, so it rounds down.
    const int scaled = n <= 1 ? n : std::max(1, m.captured(1).isEmpty() ? px(n) : int(n * zoomFactor()));
    qss += at100.sliced(end, m.capturedStart(2) - end) + QString::number(scaled) + "px";
    end = m.capturedEnd();
  }
  qApp->setStyleSheet(qss + at100.sliced(end));
  for (auto * w : qApp->allWidgets())
    if (const QSize s = w->property("fixedAt100").toSize(); s.isValid()) fixSize(w, s.width(), s.height());
}
