#include "send_dialog.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QSplitter>

#include "echo.hpp"

SendDialog::SendDialog(RosClient & ros, bool service, const QString & name, const QString & type, QWidget * parent)
: QDialog(parent), ros_(ros), service_(service), name_(name), type_(type)
{
  setAttribute(Qt::WA_DeleteOnClose);
  setObjectName("sendDialog");
  const bool action = type.contains("/action/");
  setWindowTitle(action ? tr("Send goal to %1").arg(name) : service ? tr("Call %1").arg(name) : tr("Publish to %1").arg(name));
  resize(560, 520);
  request_ = new QPlainTextEdit;
  request_->setObjectName("sendRequest");
  answer_ = new QPlainTextEdit;
  answer_->setObjectName("sendAnswer");
  answer_->setReadOnly(true);
  answer_->setVisible(false);
  state_ = new QLabel(tr("A running robot may move. Fields you delete keep their default."));
  state_->setObjectName("sendState");
  state_->setWordWrap(true);
  send_ = new QPushButton(action ? tr("Send goal") : service ? tr("Call") : tr("Publish once"));
  send_->setObjectName("sendButton");
  auto * close = new QPushButton(tr("Close"));
  try {
    const QString example = exampleYaml((action ? type + "_Goal" : type).toStdString());
    request_->setPlainText(action && example.isEmpty() ? "{}" : example);
  } catch (const std::exception & e) {
    state_->setText(QString::fromUtf8(e.what()));
    send_->setEnabled(false);
  }
  auto * buttons = new QHBoxLayout;
  buttons->addWidget(state_, 1);
  buttons->addWidget(send_);
  buttons->addWidget(close);
  auto * layout = new QVBoxLayout(this);
  layout->addWidget(new QLabel(type));
  auto * panes = new QSplitter(Qt::Vertical);
  panes->setChildrenCollapsible(false);
  panes->setHandleWidth(9);
  panes->addWidget(request_);
  panes->addWidget(answer_);
  panes->setStretchFactor(0, 2);
  panes->setStretchFactor(1, 1);
  layout->addWidget(panes, 1);
  layout->addLayout(buttons);
  for (auto * b : {send_, close}) b->setAutoDefault(false);
  connect(send_, &QPushButton::clicked, this, &SendDialog::send);
  connect(close, &QPushButton::clicked, this, &QDialog::close);
}

SendDialog::~SendDialog()
{
  for (auto * process : findChildren<QProcess *>(Qt::FindDirectChildrenOnly)) {
    process->disconnect(this);
    if (process->state() == QProcess::NotRunning) continue;
    process->kill();
    process->waitForFinished();
  }
}

void SendDialog::send()
{
  const QString yaml = request_->toPlainText();
  const bool action = type_.contains("/action/");
  try {
    makeMessage((action ? type_ + "_Goal" : type_).toStdString(), yaml);
  } catch (const std::exception & e) {
    return state_->setText(QString::fromUtf8(e.what()));
  }
  if (QMessageBox::question(this, windowTitle(), (action ? tr("Send goal to %1 now?") : service_ ? tr("Call %1 now?") : tr("Publish one message to %1 now?")).arg(name_),
    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
  send_->setEnabled(false);
  state_->setText(service_ ? tr("Waiting for the answer…") : tr("Publishing…"));
  const QPointer<SendDialog> self(this);  // it may be closed before the answer
  if (action) {
    auto * process = new QProcess(this);
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("PYTHONUNBUFFERED", "1");
    process->setProcessEnvironment(environment);
    process->setProcessChannelMode(QProcess::MergedChannels);
    answer_->clear();
    answer_->setMaximumBlockCount(1000);
    answer_->show();
    state_->setText(tr("Waiting for goal result…"));
    connect(process, &QProcess::readyRead, this, [this, process] {
      answer_->moveCursor(QTextCursor::End);
      answer_->insertPlainText(QString::fromUtf8(process->readAll()));
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
      if (error != QProcess::FailedToStart) return;
      state_->setText(process->errorString());
      send_->setEnabled(true);
      process->deleteLater();
    });
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) {
      state_->setText(code == 0 && status == QProcess::NormalExit ? tr("See goal status below") : tr("Goal command failed"));
      send_->setEnabled(true);
      process->deleteLater();
    });
    process->start("ros2", {"action", "send_goal", "--feedback", name_, type_, yaml});
  } else if (service_) {
    ros_.callService(name_, type_, yaml, 30000, [self](const QString & response, const QString & error) {
      if (!self) return;
      self->send_->setEnabled(true);
      self->state_->setText(error.isEmpty() ? tr("Answered") : error);
      self->answer_->setPlainText(response);
      self->answer_->setVisible(error.isEmpty());
    });
  } else {
    ros_.publish(name_, type_, yaml, [self](int receivers, const QString & error) {
      if (!self) return;
      self->send_->setEnabled(true);
      self->state_->setText(error.isEmpty() ? tr("Sent. Subscribers: %1").arg(receivers) : error);
    });
  }
}
