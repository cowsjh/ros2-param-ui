#include "save_dialog.hpp"

#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

SaveDialog::SaveDialog(const QString & repo, const std::vector<Item> & items, QWidget * parent) : QDialog(parent), items_(items), list_(new QListWidget)
{
  setWindowTitle(tr("Save to YAML"));
  resize(760, 380);
  list_->setSpacing(4);
  list_->setSelectionMode(QAbstractItemView::NoSelection);
  list_->setFocusPolicy(Qt::StrongFocus);
  for (const auto & i : items_) {
    auto * row = new QListWidgetItem(QString("%1  %2:  %3  →  %4").arg(i.edit.node, i.edit.param, toText(i.old), toText(i.edit.value)), list_);
    row->setToolTip(i.edit.file);
    row->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    row->setCheckState(i.checked ? Qt::Checked : Qt::Unchecked);
  }
  QStringList files;
  for (const auto & i : items_)
    if (!files.contains(i.edit.file)) files << i.edit.file;
  auto * where = new QLabel(tr("In %1").arg(repo) + "\n" + files.join("\n"));
  where->setProperty("role", "muted");
  auto * buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  auto enable = [this, buttons] { buttons->button(QDialogButtonBox::Save)->setEnabled(!chosen().empty()); };
  connect(list_, &QListWidget::itemChanged, this, enable);
  enable();
  auto * lay = new QVBoxLayout(this);
  lay->setContentsMargins(20, 18, 20, 16);
  lay->setSpacing(12);
  lay->addWidget(where);
  if (const auto n = std::count_if(items_.begin(), items_.end(), [](const auto & i) { return i.undoes; })) {
    auto * warn = new QLabel(tr("%1 of these go back to the last git commit. The values now in the file are not in git and will be lost.").arg(n));
    warn->setObjectName("undoWarning");
    warn->setProperty("role", "warning");
    warn->setWordWrap(true);
    lay->addWidget(warn);
  }
  lay->addWidget(list_);
  lay->addWidget(buttons);
}

std::vector<YamlEdit> SaveDialog::chosen() const
{
  std::vector<YamlEdit> out;
  for (int i = 0; i < list_->count(); ++i)
    if (list_->item(i)->checkState() == Qt::Checked) out.push_back(items_[i].edit);
  return out;
}
