#pragma once
#include <QLabel>
#include <QPainter>

// A label that shortens its text in the middle instead of pushing its neighbours away. The tooltip has it in full.
class ElidedLabel : public QLabel {
public:
  using QLabel::QLabel;
  QSize minimumSizeHint() const override { return {40, QLabel::minimumSizeHint().height()}; }

protected:
  void paintEvent(QPaintEvent *) override
  {
    const QString shown = fontMetrics().elidedText(text(), Qt::ElideMiddle, contentsRect().width());
    if (toolTip() == set_) {  // else it has one of its own
      set_ = shown == text() ? QString() : text();
      setToolTip(set_);
    }
    QPainter p(this);
    p.setPen(palette().color(foregroundRole()));
    p.drawText(contentsRect(), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, shown);
  }

private:
  QString set_;
};
