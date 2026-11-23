/**
 *
 */

#ifndef _MAIN_WINDOW_H_
#define _MAIN_WINDOW_H_

#include <QMainWindow>
#include <QWidget>
#include <QLabel>
#include <QLineEdit>
#include <QFormLayout>
#include <QListWidgetItem>
#include <QString>
#include <QTimer>
#include <QAtomicInt>
#include <QListWidget>
#include <QPushButton>
#include <QTreeWidget>
#include <vector>
#include <QStandardItemModel>
#include <QPointer>
#include <QHash>
#include <QTableWidgetItem>
#include "device_worker.h"
#include "device_state.h"
#include "Configure.h"
#include <nlohmann/json.hpp>


QT_BEGIN_NAMESPACE
namespace Ui
{
    class MainWindow;
}
QT_END_NAMESPACE

class LaserProfilePage;
class PointCloudPage;
class RobotWebPage;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

signals:
    void startTask(int type, int param);
    void stopTask();
    void suspendTask();
    void resumeTask();
    void upDateDeviceConfigRequest();
    void upDateDeviceStateRequest();
    void upDateToolMagazineRequest();
    void replishedTool(int pos);
    void clearedTool(int pos);
    void saveConfigRequest(const nlohmann::ordered_json &config);
    void insertProcessRequest(const nlohmann::ordered_json &process);
    void deleteProcessRequest(const nlohmann::ordered_json &process);
    void setManualPwmSet(int pwm);
    void setAutoPwmSet(int pwm);
    void stopManualPwmSet();
    void switchUserRequest();
public slots:
    void setUsername(QString username);
    void onListWidgetItemClicked(QListWidgetItem *item);
    void on_titleBar_minimizeClicked();
    void on_titleBar_maximizeClicked();
    void on_titleBar_closeClicked();

    void onTaskFinished(int result);
    void onDeviceStateUpdated(const std::shared_ptr<DeviceState> &state);
    void onDeviceConfigUpdated(const std::shared_ptr<Config::SystemConfig> &config);
    void onToolMagazineUpdated(const std::vector<int> &cut_tools, const std::vector<int> &grind_tools);
    void onProcessTableEdited(QTableWidgetItem *item);
    // UI slots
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
    void on_manual_pwm_begin_clicked();
    void on_manual_pwm_end_clicked();
    void on_auto_pwm_set_clicked();
    void on_switchUserButton_clicked();

private:
    int initUI();
    int initAllDataModels();
    void disableAllChildWidgets(QWidget *parentWidget, bool disable = true);
    void enableAllChildWidgets(QWidget *parentWidget);
    void refreshViewerPages();

private:
    Ui::MainWindow *ui;
    DeviceWorker *m_device_worker = nullptr;
    QThread *m_device_thread = nullptr;
    std::shared_ptr<DeviceState> m_device_state = nullptr;
    std::shared_ptr<Config::SystemConfig> m_device_config = nullptr;
    LaserProfilePage *m_laser_page = nullptr;
    PointCloudPage *m_pointcloud_page = nullptr;
    RobotWebPage *m_robot_web_page = nullptr;
    QWidget *m_recipe_page = nullptr;
    QListWidget *m_recipe_list = nullptr;
    QPushButton *m_recipe_new_btn = nullptr;
    QPushButton *m_recipe_del_btn = nullptr;
    QString m_current_recipe_name;
    QTreeWidget *m_config_tree = nullptr;
    // UI state
    QStringList unit_name;
    QStringList state_name;
    QString current_user;
    QAtomicInt page_index;
    QTimer* m_read_timer;
    // 工艺表：编辑落盘相关状态
    bool m_processTableSyncing = false;
    QHash<int, QString> m_processNameSnapshot;
    QHash<int, QString> m_processDataSnapshot;
private:
// init
    void initConfigTree();
    void initEditProcess();
    void loadRecipeLibrary();
    void onPullRecipe();
    void onNewRecipe();
    void onDeleteRecipe();
    bool saveRecipeLibrary(const nlohmann::ordered_json &lib);
    void syncTableToKnowledgeBase();
    void detectCurrentRecipe();
    nlohmann::ordered_json buildProcessFlowFromTable() const;
    void persistProcessFlow();
    void refreshProcessTableSnapshot();
};

#endif // _MAIN_WINDOW_H_
