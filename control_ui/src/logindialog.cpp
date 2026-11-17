#include "logindialog.h"
#include "ui_logindialog.h"
#include <QMessageBox>

logindialog::logindialog(QWidget *parent) :
    QDialog(parent),
    ui(new Ui::logindialog)
{
    ui->setupUi(this);
    this->setWindowFlags(Qt::FramelessWindowHint);

    ui->usernameComboBox->addItems({"操作员", "设备商"});
    ui->usernameComboBox->setEditable(false);
    connect(ui->title, &LoginTitleBar::closeClicked, this, &logindialog::on_cancelButton_clicked);
}

logindialog::~logindialog()
{
    delete ui;
}

QString logindialog::getUsername() const
{
    return ui->usernameComboBox->currentText();
}

bool logindialog::validateInput()
{
    QString username = ui->usernameComboBox->currentText().trimmed();

    if (username.isEmpty()) {
        QMessageBox::warning(this, tr("输入错误"), tr("用户名不能为空！"));
        return false;
    }

    QString passwd=ui->passwdedit->text();

    if(QString("操作员")==username)
    {
        if (QString("9527")==passwd)
        {
            return true;
        }
    }
    else
    {
        if (QString("1029")==passwd)
        {
            return true;
        }
    }
    QMessageBox::warning(this, tr("密码错误"), tr("输入正确密码"));
    return false;
}

void logindialog::on_loginButton_clicked()
{
    if (validateInput()) {
        emit loginSuccess();
        accept(); // 登录成功，关闭对话框
    }
}

void logindialog::on_cancelButton_clicked()
{
    reject(); // 取消登录
}
