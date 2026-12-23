#include "send_dialog.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>

#include "echo.hpp"

SendDialog::SendDialog(RosClient & ros, bool service, const QString & name, const QString & type, QWidget * parent)
: QDialog(parent), ros_(ros), service_(service), name_(name), type_(type)
{
  setAttribute(Qt::WA_DeleteOnClose);
  setObjectName("sendDialog");
  setWindowTitle(service ? tr("Call %1").arg(name) : tr("Publish to %1").arg(name));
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
  send_ = new QPushButton(service ? tr("Call") : tr("Publish once"));
  send_->setObjectName("sendButton");
  auto * close = new QPushButton(tr("Close"));
  try {
    request_->setPlainText(exampleYaml(type.toStdString()));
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
  layout->addWidget(request_, 2);
  layout->addWidget(answer_, 1);
  layout->addLayout(buttons);
  for (auto * b : {send_, close}) b->setAutoDefault(false);
  connect(send_, &QPushButton::clicked, this, &SendDialog::send);
  connect(close, &QPushButton::clicked, this, &QDialog::close);
}

void SendDialog::send()
{
  const QString yaml = request_->toPlainText();
  try {
    makeMessage(type_.toStdString(), yaml);
  } catch (const std::exception & e) {
    return state_->setText(QString::fromUtf8(e.what()));
  }
  if (QMessageBox::question(this, windowTitle(), (service_ ? tr("Call %1 now?") : tr("Publish one message to %1 now?")).arg(name_),
    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
  send_->setEnabled(false);
  state_->setText(service_ ? tr("Waiting for the answer…") : tr("Publishing…"));
  const QPointer<SendDialog> self(this);  // it may be closed before the answer
  if (service_) {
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
