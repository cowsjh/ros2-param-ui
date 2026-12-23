#include "compare_dialog.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QTreeWidget>

#include "param.hpp"

CompareDialog::CompareDialog(std::vector<Side> sides, QWidget * parent) : QDialog(parent), sides_(std::move(sides))
{
  setObjectName("compareDialog");
  setAttribute(Qt::WA_DeleteOnClose);
  setWindowTitle(tr("Compare parameters"));
  resize(860, 480);
  left_ = new QComboBox;
  left_->setObjectName("compareLeft");
  right_ = new QComboBox;
  right_->setObjectName("compareRight");
  for (const auto & s : sides_) left_->addItem(s.name), right_->addItem(s.name);
  right_->setCurrentIndex(1);
  list_ = new QTreeWidget;
  list_->setObjectName("compareList");
  list_->setRootIsDecorated(false);
  list_->setSortingEnabled(true);
  list_->sortByColumn(0, Qt::AscendingOrder);
  count_ = new QLabel;
  count_->setObjectName("compareCount");
  auto * top = new QHBoxLayout;
  top->addWidget(left_, 1);
  top->addWidget(new QLabel(tr("and")));
  top->addWidget(right_, 1);
  auto * buttons = new QDialogButtonBox(QDialogButtonBox::Close);
  auto * layout = new QVBoxLayout(this);
  layout->addLayout(top);
  layout->addWidget(list_, 1);
  layout->addWidget(count_);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(left_, &QComboBox::currentIndexChanged, this, &CompareDialog::fill);
  connect(right_, &QComboBox::currentIndexChanged, this, &CompareDialog::fill);
  connect(list_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem * i) { emit chosen(i->text(0), i->text(1)); });
  fill();
  for (int c = 0; c < 3; ++c) list_->header()->resizeSection(c, c == 1 ? 260 : 190);
}

void CompareDialog::fill()
{
  list_->clear();
  list_->setHeaderLabels({tr("Node"), tr("Parameter"), left_->currentText(), right_->currentText()});
  const Values a = sides_[left_->currentIndex()].values(), b = sides_[right_->currentIndex()].values();
  int both = 0;
  for (const auto & [at, value] : a) {
    const auto other = b.find(at);
    if (other == b.end()) continue;  // a preset or a YAML file does not have every parameter
    ++both;
    if (!sameValue(value, other->second)) new QTreeWidgetItem(list_, {at.first, at.second, toText(value), toText(other->second)});
  }
  count_->setText(tr("%1 of the %2 parameters both have differ. Double-click one to go to it.").arg(list_->topLevelItemCount()).arg(both));
}
