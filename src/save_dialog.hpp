#pragma once
#include <QDialog>
#include <vector>

#include "yaml_store.hpp"

class QListWidget;

// Shows what goes into which file, with old and new value; the user can leave lines out.
class SaveDialog : public QDialog {
  Q_OBJECT
public:
  struct Item { YamlEdit edit; QVariant old; bool checked; bool undoes = false; };  // undoes: back to the last commit
  SaveDialog(const QString & repo, const std::vector<Item> & items, QWidget * parent = nullptr);
  std::vector<YamlEdit> chosen() const;

private:
  std::vector<Item> items_;
  QListWidget * list_;
};
