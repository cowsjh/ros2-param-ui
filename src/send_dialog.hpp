#pragma once
#include <QDialog>

#include "ros_client.hpp"

class QLabel;
class QPlainTextEdit;
class QPushButton;

// Calls a service or publishes one message, written as YAML. Asks before it sends.
class SendDialog : public QDialog {
  Q_OBJECT
public:
  SendDialog(RosClient & ros, bool service, const QString & name, const QString & type, QWidget * parent = nullptr);
  ~SendDialog() override;

private:
  void send();

  RosClient & ros_;
  const bool service_;
  const QString name_, type_;
  QPlainTextEdit * request_;
  QPlainTextEdit * answer_;
  QLabel * state_;
  QPushButton * send_;
};
