#ifndef LOGINDIALOG_H
#define LOGINDIALOG_H

#include <QDialog>
#include <QString>

namespace Ui {
class logindialog;
}

class logindialog : public QDialog
{
    Q_OBJECT

public:
    explicit logindialog(QWidget *parent = nullptr);
    ~logindialog();
    QString getUsername() const;
signals:
    void loginSuccess();

private slots:
    void on_loginButton_clicked();
    void on_cancelButton_clicked();


private:
    Ui::logindialog *ui;
    bool validateInput();
};

#endif // LOGINDIALOG_H
