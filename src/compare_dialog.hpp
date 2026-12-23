#pragma once
#include <QDialog>
#include <QVariant>
#include <functional>
#include <map>

class QComboBox;
class QLabel;
class QTreeWidget;

// Two sets of parameter values side by side, only what differs.
class CompareDialog : public QDialog {
  Q_OBJECT
public:
  using Values = std::map<std::pair<QString, QString>, QVariant>;  // node, parameter
  struct Side { QString name; std::function<Values()> values; };
  explicit CompareDialog(std::vector<Side> sides, QWidget * parent = nullptr);

signals:
  void chosen(const QString & node, const QString & param);

private:
  void fill();

  std::vector<Side> sides_;
  QComboBox * left_;
  QComboBox * right_;
  QTreeWidget * list_;
  QLabel * count_;
};
