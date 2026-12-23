#pragma once
#include <QDialog>
#include <memory>
#include "builder.hpp"

namespace Ui { class BuildSettings; }

BuildSettings loadBuildSettings(const QString & repo);

// Build settings, kept per repo: the PC and a Pi want different numbers.
class BuildDialog : public QDialog {
  Q_OBJECT
public:
  BuildDialog(const QString & repo, const BuildScan & scan, QWidget * parent = nullptr);
  ~BuildDialog() override;
  void accept() override;

private:
  BuildSettings entered() const;
  void preview();

  std::unique_ptr<Ui::BuildSettings> ui_;
  const QString repo_;
  BuildScan scan_;
};
