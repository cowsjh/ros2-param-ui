#include "param_row.hpp"

#include <QComboBox>
#include <QContextMenuEvent>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QToolButton>
#include <algorithm>
#include <cmath>

#include "elided_label.hpp"
#include "toggle.hpp"

namespace {
QLabel * label(const QString & s, const char * role)
{
  auto * l = new QLabel(s);
  l->setProperty("role", role);
  return l;
}

void setFlag(QWidget * w, const char * name, bool on)
{
  if (w->property(name).toBool() == on) return;
  w->setProperty(name, on);
  w->style()->unpolish(w);
  w->style()->polish(w);
}
}  // namespace

ParamRow::ParamRow(const Param & param, const QVariant & baseline, const QVariant & source, const QString & sourceName, QWidget * parent)
: QFrame(parent), param_(param), baseline_(baseline), source_(source), sourceName_(sourceName)
{
  auto * star = new QToolButton;
  star->setProperty("role", "icon");
  star->setCheckable(true);
  star->setFixedSize(26, 26);
  star->setAccessibleName(tr("Favorite"));
  star->setToolTip(tr("Favorite"));
  auto drawStar = [star](bool on) { star->setText(on ? "★" : "☆"); };
  connect(star, &QToolButton::toggled, this, [this, drawStar](bool on) { param_.favorite = on; drawStar(on); });
  star->setChecked(param_.favorite);
  drawStar(param_.favorite);
  connect(star, &QToolButton::clicked, this, [this] { emit preferencesChanged(param_.name); });

  auto * names = new QVBoxLayout;
  names->setSpacing(2);
  auto * name = new ElidedLabel(param_.name.section('.', -1));
  name->setProperty("role", "name");
  name->setToolTip(param_.name);
  names->addWidget(name);
  if (!param_.note.isEmpty()) {
    auto * note = label(param_.note, "note");
    note->setWordWrap(true);
    names->addWidget(note);
  }
  error_ = label("", "error");
  error_->setWordWrap(true);
  error_->hide();
  names->addWidget(error_);
  auto * nameBox = new QWidget;
  nameBox->setLayout(names);
  names->setContentsMargins(0, 0, 0, 0);
  nameBox->setFixedWidth(270);

  yaml_ = label("", "yaml");
  yaml_->setFixedWidth(110);
  undo_ = new QToolButton;
  undo_->setProperty("role", "icon");
  undo_->setObjectName("undo");
  undo_->setText("↺");
  undo_->setFixedSize(26, 26);
  undo_->setAccessibleName(tr("Revert"));
  QSizePolicy keep = undo_->sizePolicy();
  keep.setRetainSizeWhenHidden(true);
  undo_->setSizePolicy(keep);
  connect(undo_, &QToolButton::clicked, this, &ParamRow::revert);

  auto * row = new QHBoxLayout(this);
  row->setContentsMargins(6, 7, 6, 7);
  row->setSpacing(12);
  row->addWidget(star);
  row->addWidget(nameBox);
  row->addWidget(makeEditor(), 1);
  row->addWidget(yaml_);
  row->addWidget(undo_);

  // The wheel scrolls the list; it must never change a value on a running robot.
  for (auto * w : findChildren<QWidget *>()) {
    if (qobject_cast<QSlider *>(w) || qobject_cast<QComboBox *>(w)) {
      w->setFocusPolicy(Qt::StrongFocus);
      w->installEventFilter(this);
    }
  }
  refresh();
}

bool ParamRow::eventFilter(QObject * watched, QEvent * event)
{
  if (event->type() == QEvent::Wheel) {
    event->ignore();
    return true;
  }
  return QFrame::eventFilter(watched, event);
}

void ParamRow::contextMenuEvent(QContextMenuEvent * event) { emit menuRequested(param_.name, event->globalPos()); }

void ParamRow::setValue(const QVariant & value)
{
  if (param_.readOnly || value == param_.value) return refresh();
  param_.value = value;
  showError({});
  refresh();
  emit edited(param_.name, value);
}

void ParamRow::showValue(const QVariant & value, const QVariant & source)
{
  param_.value = value;
  source_ = source;
  if (!dragging_) refresh();
}

void ParamRow::showError(const QString & why)
{
  error_->setText(why);
  error_->setVisible(!why.isEmpty());
}

QWidget * ParamRow::makeEditor()
{
  using T = Param::Type;
  auto * box = new QWidget;
  auto * lay = new QHBoxLayout(box);
  lay->setContentsMargins(0, 0, 0, 0);

  if (param_.readOnly) {
    auto * l = label("", "locked");
    show_ = [this, l] { l->setText(toText(param_.value)); };
    lay->addWidget(l);
    lay->addWidget(label(tr("read-only"), "range"));
    lay->addStretch();
    return box;
  }
  if (param_.isNumber()) {
    delete box;
    return makeNumber();
  }
  if (param_.type == T::Bool) {
    auto * t = new Toggle;
    t->setAccessibleName(param_.name);
    show_ = [this, t] { QSignalBlocker b(t); t->setChecked(param_.value.toBool()); };
    connect(t, &Toggle::toggled, this, [this](bool on) { setValue(on); });
    lay->addWidget(t);
    lay->addStretch();
    return box;
  }
  if (!param_.choices.isEmpty()) {
    auto * c = new QComboBox;
    c->setAccessibleName(param_.name);
    c->addItems(param_.choices);
    c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    show_ = [this, c] {
      const QString v = param_.value.toString();
      if (c->findText(v) < 0) c->addItem(v);
      c->setCurrentText(v);
    };
    connect(c, &QComboBox::textActivated, this, [this](const QString & s) { setValue(s); });
    lay->addWidget(c);
    return box;
  }
  auto * e = new QLineEdit;
  e->setAccessibleName(param_.name);
  if (param_.isArray()) e->setPlaceholderText(tr("empty list"));
  show_ = [this, e] {
    e->setText(toText(param_.value));
    e->setCursorPosition(0);
  };
  connect(e, &QLineEdit::editingFinished, this, [this, e] {
    if (e->text() == toText(param_.value)) return;
    const QVariant v = fromText(e->text(), param_.type);
    if (v.isValid()) return setValue(v);
    refresh();
    showError(tr("Does not fit the type, not changed"));
  });
  lay->addWidget(e);
  return box;
}

QWidget * ParamRow::makeNumber()
{
  const bool isInt = param_.type == Param::Type::Int;
  auto * box = new QWidget;
  auto * lay = new QHBoxLayout(box);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(8);

  auto * edit = new QLineEdit;  // not a spin box: that rounds doubles and cannot hold a 64-bit integer
  edit->setAccessibleName(param_.name);
  edit->setAlignment(Qt::AlignRight);
  edit->setFixedWidth(100);
  connect(edit, &QLineEdit::editingFinished, this, [this, edit] {
    if (edit->text() == toText(param_.value)) return;
    const QVariant v = fromText(edit->text(), param_.type);
    if (v.isValid()) return setValue(v);
    refresh();
    showError(tr("Not a number, not changed"));
  });

  QSlider * slider = nullptr;
  if (param_.range && param_.range->max - param_.range->min <= 1e9) {
    slider = new QSlider(Qt::Horizontal);
    slider->setAccessibleName(param_.name);
    auto fit = [this, slider] {
      const auto & r = *param_.range;
      QSignalBlocker b(slider);
      slider->setRange(0, std::max(1, int(std::ceil((r.max - r.min) / r.step - 1e-6))));
      slider->setPageStep(std::max(1, slider->maximum() / 10));
    };
    fit();
    auto at = [this, isInt](int pos) -> QVariant {
      const auto & r = *param_.range;
      const double v = std::min(r.max, r.min + pos * r.step);
      if (isInt) return qlonglong(std::llround(v));
      return QString::number(v, 'g', 12).toDouble();  // 0.15, not 0.15000000000000002
    };
    auto bound = [&](bool upper) -> QWidget * {
      const double v = upper ? param_.range->max : param_.range->min;
      if (param_.range->declared) {
        auto * l = label(QString::number(v), "range");
        l->setToolTip(tr("Range set by the node"));
        if (upper) l->setFixedWidth(44);
        return l;
      }
      auto * e = new QLineEdit(QString::number(v));
      e->setProperty("role", "range");
      e->setFixedWidth(44);
      e->setAlignment(upper ? Qt::AlignLeft : Qt::AlignRight);
      e->setToolTip(tr("Slider range, a guess: the node declares none. Click to change"));
      e->setAccessibleName(param_.name + (upper ? " slider maximum" : " slider minimum"));
      connect(e, &QLineEdit::editingFinished, this, [this, e, upper, isInt, fit] {
        auto r = *param_.range;
        bool ok = false;
        const double entered = e->text().toDouble(&ok);
        if (ok) (upper ? r.max : r.min) = entered;
        if (ok && r.max > r.min && entered != (upper ? param_.range->max : param_.range->min)) {
          r.step = (r.max - r.min) / 100;
          if (isInt) r.step = std::max(1.0, std::floor(r.step));
          param_.range = r;
          fit();
          emit preferencesChanged(param_.name);
        }
        e->setText(QString::number(upper ? param_.range->max : param_.range->min));
        refresh();
      });
      return e;
    };
    lay->addWidget(bound(false));
    lay->addWidget(slider, 1);
    lay->addWidget(bound(true));
    // Dragging only previews the number; the edit is made on release (keyboard steps make one at once).
    connect(slider, &QSlider::sliderPressed, this, [this] { dragging_ = true; });
    connect(slider, &QSlider::valueChanged, this, [this, slider, edit, at](int pos) {
      if (slider->isSliderDown()) edit->setText(toText(at(pos)));
      else setValue(at(pos));
    });
    connect(slider, &QSlider::sliderReleased, this, [this, slider, at] {
      dragging_ = false;
      // A click that moved nothing must not snap the value to the slider's grid.
      const auto & r = *param_.range;
      // A value outside the range shows at the end of it.
      if (slider->value() == std::lround(std::clamp((param_.value.toDouble() - r.min) / r.step, 0.0, double(slider->maximum())))) return refresh();
      setValue(at(slider->value()));
    });
  } else {
    lay->addStretch();
  }
  lay->addWidget(edit);
  show_ = [this, edit, slider] {
    edit->setText(toText(param_.value));
    if (!slider) return;
    QSignalBlocker b(slider);
    const double pos = (param_.value.toDouble() - param_.range->min) / param_.range->step;
    slider->setValue(int(std::lround(std::clamp(pos, 0.0, double(slider->maximum())))));
  };
  return box;
}

void ParamRow::refresh()
{
  show_();
  const bool differs = param_.yaml.isValid() && !sameValue(param_.yaml, param_.value);
  yaml_->setText(pending() ? sourceName_ + " " + toText(source_) : differs ? "yaml " + toText(param_.yaml) :
    changed() && !param_.yaml.isValid() ? tr("not in yaml") : QString());
  yaml_->setToolTip(yaml_->text());
  setFlag(yaml_, "differs", differs && !pending());
  setFlag(yaml_, "edited", pending());
  setFlag(this, "changed", changed() && !pending());
  setFlag(this, "edited", pending());
  undo_->setVisible(changed() || pending());
  undo_->setToolTip(tr("Revert to %1").arg(toText(pending() ? source_ : baseline_)));
}
