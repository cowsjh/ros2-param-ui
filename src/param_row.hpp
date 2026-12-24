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
  // source: what the node or the file has now, called sourceName; an edit is a value that differs from it.
  // baseline: the start value. Undo goes back to source first, then to baseline.
  ParamRow(const Param & param, const QVariant & baseline, const QVariant & source, const QString & sourceName, QWidget * parent = nullptr);
  const Param & param() const { return param_; }
  bool changed() const { return !sameValue(param_.value, baseline_); }
  void setValue(const QVariant & value);  // as if the user entered it
  bool pending() const { return !sameValue(param_.value, source_); }
  void showValue(const QVariant & value, const QVariant & source);  // not while the user drags the slider
  void showError(const QString & why);  // empty clears it
  void revert() { setValue(pending() ? source_ : baseline_); }

signals:
  void edited(const QString & name, const QVariant & value);  // committed only: a slider on release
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
  QVariant baseline_, source_;
  QString sourceName_;
  std::function<void()> show_;  // value -> editor
  bool dragging_ = false;
  QLabel * yaml_;
  QLabel * error_;
  QToolButton * undo_;
};
