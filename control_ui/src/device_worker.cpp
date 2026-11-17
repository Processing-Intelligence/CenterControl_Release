#include "device_worker.h"
#include <QTimer>
#include <QThread>
#include <CenterControlInterface.h>
//#include "Configure.h"
#include <memory>
#include <thread>

DeviceWorker::DeviceWorker(QObject *parent)
{
}

DeviceWorker::~DeviceWorker()
{
    stop();
}

Config::SystemConfig* DeviceWorker::getConfig(){
    return m_device == nullptr ? nullptr : m_device->GetSystemConfig();
}

void DeviceWorker::start()
{
    m_device = new CenterControl();
    // Init() 内部会 while(!is_init) sleep(1) 死等 PLC 连上；
    // 不能在 worker 线程里同步等，否则 QThread::exec() 事件循环起不来，
    // 所有 queued 槽（task_run 等）都不会被调度。
    // 放到 QThread::create 里跑，worker 事件循环立刻起来；
    // 各槽入口用 m_init_done 守门，Init 完成前直接返回，避免和 InitConfig 抢数据。
    QThread *init_thread = QThread::create([this]() {
        bool ok = m_device->Init(1);
        m_init_done.store(ok);
        if (!ok)
        {
            exit(0);
        }
    });
    QObject::connect(init_thread, &QThread::finished,
                     init_thread, &QObject::deleteLater);
    init_thread->start();
}

void DeviceWorker::stop()
{
    if (m_read_timer)
    {
        m_read_timer->stop();
        m_read_timer->deleteLater();
        m_read_timer = nullptr;
    }

    // m_device 不 delete：init_thread 可能还在 while(!is_init) sleep(1) 里，
    // delete 会 UAF。留到进程退出由 OS 回收。
}

void DeviceWorker::task_run(int type, int param)
{
    if (!m_init_done.load() || !m_device)
    {
        return;
    }
    m_device->SetCmd(0);
    int ret = m_device->TaskRun(type, param);
    emit sigTaskfinished(ret, type);
}

void DeviceWorker::task_stop()
{
    if (!m_init_done.load() || !m_device) return;
    if (m_device->GetCmdState() != 1)
    {
        m_device->SetCmd(1);
    }
}

void DeviceWorker::task_suspend()
{
    if (!m_init_done.load() || !m_device) return;
    if (m_device->GetCmdState() != 2)
    {
        m_device->SetCmd(2);
    }
}

void DeviceWorker::task_resume()
{
    if (!m_init_done.load() || !m_device) return;
    if (2 == m_device->GetCmdState())
    {
        m_device->SetCmd(0);
    }
}

void DeviceWorker::onReadTimeOut()
{
    if (!m_device)
    {
        return;
    }
    // 配置文件是本地读取，不等 PLC；设备状态/电机参数必须等初始化完成
    Config::SystemConfig *device_config = m_device->GetSystemConfig();
    if (device_config && !device_config->process_flow_elements.empty())
    {
        emit sigDeviceConfigUpdated(std::make_shared<Config::SystemConfig>(*device_config));
    }
    if (!m_init_done.load())
    {
        return;
    }
    std::shared_ptr<DeviceState> state = std::make_shared<DeviceState>();
    state->m_process_index = m_device->GetProcessIndex();
    state->m_run_state = m_device->GetRunState();
    state->m_cmd_state = m_device->GetCmdState();
    state->m_error = m_device->GetError();
    m_device->GetMotorParams(state->m_motor_params);
    emit sigDeviceStateUpdated(state);
}

void DeviceWorker::onUpdateConfig()
{
    if (!m_device) return;
    Config::SystemConfig *device_config = m_device->GetSystemConfig();
    if (device_config && !device_config->process_flow_elements.empty())
    {
        emit sigDeviceConfigUpdated(std::make_shared<Config::SystemConfig>(*device_config));
    }
}

void DeviceWorker::onUpdateToolMagazine()
{
    if (!m_init_done.load() || !m_device) return;
    m_device->UpdateToolMagazine();
    std::vector<int> cut_tools;
    std::vector<int> grind_tools;
    m_device->GetCutToolNum(cut_tools);
    m_device->GetGrindToolNum(grind_tools);
    emit sigToolMagazineUpdated(cut_tools, grind_tools);
}

void DeviceWorker::onReplishTool(int pos)
{
    if (!m_init_done.load() || !m_device) return;
    m_device->ReplenishTool(pos);
    m_device->UpdateToolMagazine();
    std::vector<int> cut_tools;
    std::vector<int> grind_tools;
    m_device->GetCutToolNum(cut_tools);
    m_device->GetGrindToolNum(grind_tools);
    emit sigToolMagazineUpdated(cut_tools, grind_tools);
}

void DeviceWorker::onClearTool(int pos)
{
    if (!m_init_done.load() || !m_device) return;
    m_device->ClearTool(pos);
    m_device->UpdateToolMagazine();
    std::vector<int> cut_tools;
    std::vector<int> grind_tools;
    m_device->GetCutToolNum(cut_tools);
    m_device->GetGrindToolNum(grind_tools);
    emit sigToolMagazineUpdated(cut_tools, grind_tools);
}

void DeviceWorker::onSaveConfig(const nlohmann::ordered_json &config)
{
    if (!m_init_done.load() || !m_device) return;
    Config::SystemConfig *sys_config = m_device->GetSystemConfig();
    if (!sys_config)
        return;
    sys_config->config = config;
    sys_config->SaveConfig();
    sys_config->InitConfig();
    emit sigDeviceConfigUpdated(std::make_shared<Config::SystemConfig>(*sys_config));
}

void DeviceWorker::onInsetProcess(const nlohmann::ordered_json &process)
{
    //if (!m_init_done.load() || !m_device) return;
    Config::SystemConfig *sys_config = m_device->GetSystemConfig();
    if(sys_config == nullptr) return;
    auto proc_copy = process;
    sys_config->SaveProcess(proc_copy);
    sys_config->InitProcess(); // 如果必要
}

void DeviceWorker::onDeleteProcess(const nlohmann::ordered_json &process)
{
    //if (!m_init_done.load() || !m_device) return;
    Config::SystemConfig *sys_config = m_device->GetSystemConfig();
    if (!sys_config)
        return;
    auto proc_copy = process;
    sys_config->SaveProcess(proc_copy);
    sys_config->InitProcess();
}

void DeviceWorker::onSetManualPwmSet(int pwm)
{
    if (!m_init_done.load() || !m_device) return;
    m_device->WriteManualMotorPWM(pwm);
}

void DeviceWorker::onSetAutoPwmSet(int pwm)
{
    if (!m_init_done.load() || !m_device) return;
    m_device->SetAutoMotorPWM(pwm);
}

void DeviceWorker::onStopManualPwmSet()
{
    if (!m_init_done.load() || !m_device) return;
    m_device->WriteManualMotorPWM(0);
}
