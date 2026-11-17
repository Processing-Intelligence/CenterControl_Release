#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QWidget>
#include <QLabel>
#include <QLineEdit>
#include <QFormLayout>
#include <QListWidgetItem>
#include <QString>
#include <QTimer>
#include <QAtomicInt>
#include <QStandardItemModel>
#include <QThread>
#include "CenterControlInterface.h"
#include "partrecorddb.h"
QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

class DeviceWorker;
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();
    void setUsername(QString username);
    bool IsQuit();

signals:
    void switchUserRequested();
    void sigDeviceConfigUpdated();

private:
    void initStyleSheet();

private slots:
    // 选项切换时触发的槽函数
    void onListWidgetItemClicked(QListWidgetItem *item);
    void on_switchUserButton_clicked();
    void on_comboBox_currentIndexChanged(int index);
    void on_cmd_start_clicked();
    void on_cmd_stop_clicked();
    void on_cmd_suspend_clicked();
    void on_cmd_continue_clicked();
    void on_tool_in_clicked();
    void on_tool_out_clicked();
    void on_tool_inall_clicked();
    void on_SaveConfig_clicked();
    void on_insertProcess_clicked();
    void on_deleteProcess_clicked();
    void on_update_logo_clicked();
    void on_titleBar_minimizeClicked();
    void on_titleBar_maximizeClicked();
    void on_titleBar_closeClicked();
    void on_update_motor_params();
    void on_auto_pwm_set_clicked();
    void on_manual_pwm_begin_clicked();
    void on_manual_pwm_end_clicked();

    void on_slot_device_state_update(const DeviceState& state);
    void on_slot_update_config(const Config::SystemConfig& config);

private:
    Ui::MainWindow *ui;
    QString current_user;
    bool quit_flag;
    bool isenable;
    QTimer* timer;
    QTimer* motor_timer;
    QAtomicInt page_index;
    // 创建页面
    QWidget* createEditConfigPage();
    QWidget* createEditProcessPage();
    DeviceWorker* device_worker;
    Thread* device_thread;
    QList<QString> unit_name;
    QList<QString> state_name;
    bool isMaximized = false;
    void run_task(void *param);
    void initRunProcess();
    void initToolMagazine();
    void initEditProcess();
    void disableAllChildWidgets(QWidget *parentWidget, bool disable = true);
    void enableAllChildWidgets(QWidget *parentWidget);
};
#endif // MAINWINDOW_H
