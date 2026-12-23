#pragma once
#include <QApplication>
#include <QPainter>
#include <QStyledItemDelegate>

// Draws a dim path behind an item's text, as much of its end as there is room for.
class PathDelegate : public QStyledItemDelegate {
public:
  static constexpr int kPathRole = Qt::UserRole + 2;
  using QStyledItemDelegate::QStyledItemDelegate;

  void paint(QPainter * painter, const QStyleOptionViewItem & option, const QModelIndex & index) const override
  {
    QStyledItemDelegate::paint(painter, option, index);
    const QString path = index.data(kPathRole).toString();
    if (path.isEmpty()) return;
    QStyleOptionViewItem o = option;
    initStyleOption(&o, index);
    const QStyle * style = o.widget ? o.widget->style() : QApplication::style();
    QRect room = style->subElementRect(QStyle::SE_ItemViewItemText, &o, o.widget);
    room.setLeft(room.left() + o.fontMetrics.horizontalAdvance(o.text) + 12);
    if (room.width() < 40) return;
    painter->save();
    painter->setPen(o.state & QStyle::State_Selected ? QColor(0xb9, 0xcf, 0xe6) : QColor(0x72, 0x7d, 0x8a));
    painter->drawText(room, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, o.fontMetrics.elidedText(path, Qt::ElideLeft, room.width()));
    painter->restore();
  }
};
