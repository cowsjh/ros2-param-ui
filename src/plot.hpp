#pragma once
#include <QWidget>
#include <deque>
#include <memory>
#include <vector>

#include "ros_client.hpp"

class QComboBox;
class QHBoxLayout;
class QPushButton;

// Numeric fields of topics over the last seconds, on one common axis.
class Plot : public QWidget {
  Q_OBJECT
public:
  explicit Plot(RosClient & ros, QWidget * parent = nullptr);
  // index: the element of an array, -1 for a plain field. An empty text means it was added, else why not.
  QString add(const QString & topic, const QString & type, const QString & path, int index = -1);

protected:
  void closeEvent(QCloseEvent * event) override;

private:
  class Canvas;
  struct Series {
    QString name;
    int color;  // stays the same when others are removed
    std::shared_ptr<void> watch;
    std::deque<QPointF> points;  // s, value
    QPushButton * chip;
  };
  void remove(const QString & name);

  RosClient & ros_;
  std::vector<std::unique_ptr<Series>> series_;
  QHBoxLayout * chips_;
  QComboBox * span_;
  QPushButton * pause_;
  Canvas * canvas_;
  double pausedAt_ = 0;
};
