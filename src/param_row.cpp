#include "param_row.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QToolButton>
#include <cmath>

#include "toggle.hpp"

namespace {
QString text(const QVariant & v)
{
  if (v.typeId() == QMetaType::QStringList) return "[" + v.toStringList().join(", ") + "]";
  return v.toString();
}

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

ParamRow::ParamRow(const Param & param, QWidget * parent)
: QFrame(parent), param_(param), initial_(param.value)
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

  auto * names = new QVBoxLayout;
  names->setSpacing(2);
  auto * name = label(param_.name.section('.', -1), "name");
  name->setToolTip(param_.name);
  name->setTextInteractionFlags(Qt::TextSelectableByMouse);
  names->addWidget(name);
  if (!param_.note.isEmpty()) {
    auto * note = label(param_.note, "note");
    note->setWordWrap(true);
    names->addWidget(note);
  }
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
    if (qobject_cast<QAbstractSpinBox *>(w) || qobject_cast<QSlider *>(w) || qobject_cast<QComboBox *>(w)) {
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

void ParamRow::setValue(const QVariant & value)
{
  if (param_.readOnly || value == param_.value) return;
  param_.value = value;
  refresh();
  emit edited(param_.name, value);
}

QWidget * ParamRow::makeEditor()
{
  using T = Param::Type;
  auto * box = new QWidget;
  auto * lay = new QHBoxLayout(box);
  lay->setContentsMargins(0, 0, 0, 0);

  if (param_.readOnly) {
    auto * l = label("", "locked");
    show_ = [this, l] { l->setText(text(param_.value)); };
    lay->addWidget(l);
    lay->addWidget(label(tr("read-only"), "range"));
    lay->addStretch();
    return box;
  }
  if (param_.type == T::Int || param_.type == T::Double) {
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
    show_ = [this, c] { c->setCurrentText(param_.value.toString()); };
    connect(c, &QComboBox::textActivated, this, [this](const QString & s) { setValue(s); });
    lay->addWidget(c);
    return box;
  }
  const bool array = param_.type == T::Array;
  auto * e = new QLineEdit;
  e->setAccessibleName(param_.name);
  show_ = [this, e, array] { e->setText(array ? param_.value.toStringList().join(", ") : param_.value.toString()); };
  connect(e, &QLineEdit::editingFinished, this, [this, e, array] {
    if (!array) return setValue(e->text());
    QStringList items = e->text().split(',', Qt::SkipEmptyParts);
    for (auto & s : items) s = s.trimmed();
    setValue(items);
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

  auto * spin = new QDoubleSpinBox;
  spin->setAccessibleName(param_.name);
  spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
  spin->setAlignment(Qt::AlignRight);
  spin->setFixedWidth(84);
  spin->setKeyboardTracking(false);
  spin->setDecimals(isInt ? 0 : 3);
  const auto r = param_.range;
  if (r && r->declared) spin->setRange(r->min, r->max);
  else spin->setRange(-1e9, 1e9);
  if (r) spin->setSingleStep(r->step);

  QSlider * slider = nullptr;
  if (r) {
    slider = new QSlider(Qt::Horizontal);
    slider->setAccessibleName(param_.name);
    slider->setRange(0, std::max(1, int(std::lround((r->max - r->min) / r->step))));
    const QString hint = r->declared ? tr("Range set by the node") : tr("Guessed range: the node declares none");
    auto * lo = label(QString::number(r->min), "range");
    auto * hi = label((r->declared ? "" : "~") + QString::number(r->max), "range");
    lo->setToolTip(hint);
    hi->setToolTip(hint);
    hi->setFixedWidth(34);
    lay->addWidget(lo);
    lay->addWidget(slider, 1);
    lay->addWidget(hi);
    // Dragging only previews the number; the value goes out on release (keyboard steps go out at once).
    auto at = [r](int pos) { return r->min + pos * r->step; };
    connect(slider, &QSlider::valueChanged, this, [=, this](int pos) {
      if (!slider->isSliderDown()) return setValue(isInt ? QVariant(qlonglong(at(pos))) : QVariant(at(pos)));
      QSignalBlocker b(spin);
      spin->setValue(at(pos));
    });
    connect(slider, &QSlider::sliderReleased, this, [=, this] {
      setValue(isInt ? QVariant(qlonglong(at(slider->value()))) : QVariant(at(slider->value())));
    });
  } else {
    lay->addStretch();
  }
  lay->addWidget(spin);
  connect(spin, &QDoubleSpinBox::valueChanged, this, [this, isInt](double v) {
    setValue(isInt ? QVariant(qlonglong(v)) : QVariant(v));
  });
  show_ = [this, spin, slider, r] {
    const double v = param_.value.toDouble();
    QSignalBlocker b(spin);
    spin->setValue(v);
    if (!slider) return;
    QSignalBlocker s(slider);
    slider->setValue(int(std::lround((v - r->min) / r->step)));
  };
  return box;
}

void ParamRow::refresh()
{
  show_();
  const bool differs = param_.yaml.isValid() && param_.yaml != param_.value;
  yaml_->setText(!param_.yaml.isValid() ? tr("not in yaml") : differs ? "yaml " + text(param_.yaml) : QString());
  setFlag(yaml_, "differs", differs);
  setFlag(this, "changed", changed());
  undo_->setVisible(changed());
  undo_->setToolTip(tr("Revert to %1").arg(text(initial_)));
}
