#pragma once
#include <QAbstractButton>
#include <QPainter>

#include "zoom.hpp"

// On/off switch; Qt has none.
class Toggle : public QAbstractButton {
public:
  explicit Toggle(QWidget * parent = nullptr) : QAbstractButton(parent)
  {
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
  }
  QSize sizeHint() const override { return {px(78), px(24)}; }

protected:
  void paintEvent(QPaintEvent *) override
  {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QFont at100 = font();
    at100.setPixelSize(13);
    p.setFont(at100);
    p.scale(zoomFactor(), zoomFactor());
    const QRectF track(1, 2, 38, 20);
    p.setPen(hasFocus() ? QPen(QColor("#9cccfa"), 1.5) : QPen(Qt::NoPen));
    p.setBrush(QColor(isChecked() ? "#2f7fd1" : "#434b56"));
    p.drawRoundedRect(track, 10, 10);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#e8edf2"));
    p.drawEllipse(QRectF(isChecked() ? 22 : 4, 5, 14, 14));
    p.setPen(QColor(isChecked() ? "#d9dee4" : "#8d98a5"));
    p.drawText(QRect(47, 0, 31, 24), Qt::AlignVCenter, isChecked() ? "true" : "false");
  }
};
