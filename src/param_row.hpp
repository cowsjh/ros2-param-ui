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
  // baseline: the value undo goes back to.
  ParamRow(const Param & param, const QVariant & baseline, QWidget * parent = nullptr);
  const Param & param() const { return param_; }
  bool changed() const { return !sameValue(param_.value, baseline_); }
  void setValue(const QVariant & value);  // as if the user entered it
  void showValue(const QVariant & value);  // it changed elsewhere; not while the user drags the slider
  void showYaml(const QVariant & value);
  void showError(const QString & why);  // empty clears it
  void revert() { setValue(baseline_); }

signals:
  void edited(const QString & name, const QVariant & value);  // committed only: a slider sends on release
  void preferencesChanged(const QString & name);  // favourite or a guessed range
  void menuRequested(const QString & name, const QPoint & at);

protected:
  bool eventFilter(QObject * watched, QEvent * event) override;
  void contextMenuEvent(QContextMenuEvent * event) override;

private:
  QWidget * makeEditor();
  QWidget * makeNumber();
  void refresh();

  Param param_;
  QVariant baseline_;
  std::function<void()> show_;  // value -> editor
  bool dragging_ = false;
  QLabel * yaml_;
  QLabel * error_;
  QToolButton * undo_;
};
