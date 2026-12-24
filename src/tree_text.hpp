#pragma once
#include <QAbstractTextDocumentLayout>
#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextFrame>
#include <QTextLayout>
#include <QTextTable>
#include <map>

// Draws the lines of a tree in tables whose first column is indented: each row is joined to its parent above.
class TreeText : public QTextBrowser {
public:
  static constexpr int kIndent = 5;  // no-break spaces per level
  static QString indent(int depth) { return QString("&nbsp;").repeated(depth * kIndent); }

  // In the coordinates of the document: down from the parent, then right to the name.
  std::vector<QPolygonF> branches() const
  {
    std::vector<QPolygonF> all;
    for (auto * frame : document()->rootFrame()->childFrames()) {
      const auto * table = qobject_cast<QTextTable *>(frame);
      std::map<int, qreal> bottom;  // of the last name on each level
      for (int r = 0; table && r < table->rows(); ++r) {
        const QTextBlock block = table->cellAt(r, 0).firstCursorPosition().block();
        const QString text = block.text();
        int spaces = 0;
        while (spaces < text.size() && text[spaces] == QChar::Nbsp) ++spaces;
        const int depth = spaces / kIndent;
        const QTextLine line = block.layout()->lineAt(0);
        if (!line.isValid()) continue;
        const QPointF at = document()->documentLayout()->blockBoundingRect(block).topLeft();
        const qreal middle = at.y() + line.y() + line.height() / 2;
        if (depth > 0 && bottom.count(depth - 1)) {
          const qreal x = at.x() + line.cursorToX((depth - 1) * kIndent) + 5, name = at.x() + line.cursorToX(spaces) - 4;
          all.push_back({{{x, bottom[depth - 1]}, {x, middle}, {name, middle}}});
        }
        bottom[depth] = at.y() + line.y() + line.height();
      }
    }
    return all;
  }

protected:
  void paintEvent(QPaintEvent * event) override
  {
    QTextBrowser::paintEvent(event);
    QPainter p(viewport());
    p.translate(-horizontalScrollBar()->value(), -verticalScrollBar()->value());
    p.setPen(QColor("#56616d"));
    for (const auto & b : branches()) p.drawPolyline(b);
  }
};
