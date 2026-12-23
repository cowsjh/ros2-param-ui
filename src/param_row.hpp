#pragma once
#include <QFrame>
#include <functional>
#include "param.hpp"

class QLabel;
class QToolButton;

// One parameter: favourite star, name, an editor that fits the type, the YAML value, undo.
class ParamRow : public QFrame {
  Q_OBJECT
public:
  explicit ParamRow(const Param & param, QWidget * parent = nullptr);
  const Param & param() const { return param_; }
  bool changed() const { return param_.value != initial_; }
  void setValue(const QVariant & value);  // as if the user entered it
  void revert() { setValue(initial_); }

signals:
  void edited(const QString & name, const QVariant & value);  // committed only: a slider sends on release

protected:
  bool eventFilter(QObject * watched, QEvent * event) override;

private:
  QWidget * makeEditor();
  QWidget * makeNumber();
  void refresh();

  Param param_;
  QVariant initial_;
  std::function<void()> show_;  // value -> editor
  QLabel * yaml_;
  QToolButton * undo_;
};
