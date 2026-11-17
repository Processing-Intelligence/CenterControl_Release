/**
 * 
 */


#ifndef _DEVICE_WORKER_H_
#define _DEVICE_WORKER_H_
#include "device_state.h"
#include "nlohmann/json.hpp"
#include <QObject>
#include <QTimer>
#include <atomic>

class CenterControl;
namespace Config{
    class SystemConfig;
}
class DeviceWorker : public QObject
{
    Q_OBJECT
public:

    explicit DeviceWorker(QObject *parent = nullptr);
    ~DeviceWorker();
    Config::SystemConfig* getConfig();
public slots:
    void start();
    void stop();
    void task_run(int type, int param);
    void task_stop();
    void task_suspend();
    void task_resume();
    void onReadTimeOut();
    void onUpdateConfig();
    void onUpdateToolMagazine();
    void onReplishTool(int pos);
    void onClearTool(int pos);
    void onSaveConfig(const nlohmann::ordered_json &config);
    void onInsetProcess(const nlohmann::ordered_json &process);
    void onDeleteProcess(const nlohmann::ordered_json &process);
    void onSetManualPwmSet(int pwm);
    void onSetAutoPwmSet(int pwm);
    void onStopManualPwmSet();
signals:
    void sigTaskfinished(int result, int type);
    void sigDeviceStateUpdated(const std::shared_ptr<DeviceState>& state);
    void sigDeviceConfigUpdated(const std::shared_ptr<Config::SystemConfig>& config);
    void sigToolMagazineUpdated(const std::vector<int>& cut_tools, const std::vector<int>& grind_tools);

private:
    QTimer *m_read_timer = nullptr;
    CenterControl *m_device = nullptr;
    std::atomic<bool> m_init_done{false};
};



 #endif // _DEVICE_WORKER_H_


