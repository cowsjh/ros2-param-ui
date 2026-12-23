#include "build_dialog.hpp"

#include <QSettings>
#include <QUrl>

#include "path_edit.hpp"
#include "ui_build_settings.h"

namespace {
QString group(const QString & repo) { return "build/" + QString::fromLatin1(QUrl::toPercentEncoding(repo)); }
}  // namespace

BuildSettings loadBuildSettings(const QString & repo)
{
  QSettings s("param_ui", "param_ui");
  s.beginGroup(group(repo));
  return {.workers = s.value("workers").toInt(), .jobs = s.value("jobs").toInt(),
    .extra = s.value("extra").toString(), .setup = s.value("setup").toString()};
}

BuildDialog::BuildDialog(const QString & repo, const BuildScan & scan, QWidget * parent)
: QDialog(parent), ui_(new Ui::BuildSettings), repo_(repo), scan_(scan)
{
  ui_->setupUi(this);
  ui_->repoLabel->setText(PathEdit::shorten(repo));
  // Nothing to build right now: still show what a build would look like.
  if (scan_.stalePackages().isEmpty()) {
    if (scan_.workspaces.empty()) scan_.workspaces.push_back({.path = "<workspace>"});
    scan_.workspaces[0].stale["<changed packages>"] = {};
  }
  const BuildSettings s = loadBuildSettings(repo);
  ui_->workersBox->setValue(s.workers);
  ui_->jobsBox->setValue(s.jobs);
  ui_->extraEdit->setText(s.extra);
  ui_->setupEdit->setText(s.setup);
  if (!scan.setup.isEmpty()) ui_->setupEdit->setPlaceholderText(scan.setup);
  for (auto * b : {ui_->workersBox, ui_->jobsBox}) connect(b, &QSpinBox::valueChanged, this, &BuildDialog::preview);
  for (auto * e : {ui_->extraEdit, ui_->setupEdit}) connect(e, &QLineEdit::textChanged, this, &BuildDialog::preview);
  preview();
}

BuildDialog::~BuildDialog() = default;

BuildSettings BuildDialog::entered() const
{
  return {.workers = ui_->workersBox->value(), .jobs = ui_->jobsBox->value(), .extra = ui_->extraEdit->text().trimmed(),
    .setup = ui_->setupEdit->text().trimmed()};
}

void BuildDialog::preview()
{
  QString s = Builder::buildScript(scan_, entered());
  s.remove("set -o pipefail; ").remove(" 2>&1 | cat");
  ui_->previewLabel->setText(s.toHtmlEscaped().replace(" &amp;&amp; ", "<br>"));
}

void BuildDialog::accept()
{
  const BuildSettings e = entered();
  QSettings s("param_ui", "param_ui");
  s.beginGroup(group(repo_));
  s.setValue("workers", e.workers);
  s.setValue("jobs", e.jobs);
  s.setValue("extra", e.extra);
  s.setValue("setup", e.setup);
  QDialog::accept();
}
