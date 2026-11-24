/*
 * CenterControlInterface.h
 *
 *  Created on: 2025��2��25��
 *      Author: HanBing
 */

#pragma once
#include <cstddef>
#include <iostream>
#include <string>
#include <unistd.h>
#include <stdint.h>
#include <iostream>
#include <sstream>
#include <thread>
#include <mutex>
#include <vector>
#include <chrono>
#include <atomic>
#include <chrono>
#include <ctime>
#include "image_processing.h"
#include "PLC.h"
#include "Configure.h"
#include "ToolMagazine.h"
#include "collection_manager.h"
#include "process_event_reporter.h"
#include <thread>
#include <ctime>
#include <vector>
#include <memory>
#define WaitSleep \
do { \
    for (int i=0;(i<5)&&IsRun;i++) \
    { \
        usleep(100000); \
    }\
}while(0)

class CenterControl {
public:
    CenterControl(){stop_state.store(0);is_init.store(false);process_index=0;state.store(0xFF);error.store(0);error_correction_type=0;};
    ~CenterControl(){};
    bool Init(int log_leve);
    void Close();
    bool IsWorkStop();
    int WaitWorkStart();
    void SetCmd(int cmd);
    int GetCmdState();
    int GetProcessIndex();
    // RunList 中打磨(type=4)/切削(type=5)单元总数，供 web 进度条做分母
    int CountGrindCutSteps();
    uint8_t GetRunState();
    uint8_t GetError();
    int RunList(int list_pos=0);
    int CoarseLocalizationUnit(int32_t data=2);
    int PrecisionLocalizationUnit(int32_t data);
    int RotateUnit(int32_t data);
    int GrindUnit(int32_t data);
    int CutUnit(int32_t data);
    int ToolChangUnit(int32_t data);
    int ToolInspectionUnit(int32_t data,bool& is_change_tool);
    int FlipWorkpieceUnit();
    int FinishWorkpieceUnit();
    int ErrorCorrectionUnit(int32_t data);
    int ReplenishTool(int32_t data);
    int ClearTool(int32_t data);
    std::vector<std::vector<int>> GetToolInventory();
    int FlexivTest();
    int ProcessListTest();
    int ToolMagazineTest();
    int GetMotorParams(std::map<std::string, double>& params);
    int UpdateToolMagazine();
    int GetCutToolNum(std::vector<int>& data);
    int GetGrindToolNum(std::vector<int>& data);
    int SetAutoMotorPWM(int16_t pwm);
    int WriteManualMotorPWM(int16_t pwm);
    int TaskRun(int type,int param=0);
    int TaskRun(std::string id,int type,int param=0);

    Config::SystemConfig* GetSystemConfig();

private:
    Config::SystemConfig cdata;
    plc::PLC dplc;
    std::atomic<int> stop_state; //0:run  ;1:stop; 2:suspend; 3: abnormal stop
    std::atomic<uint8_t> state;
    std::atomic<uint8_t> error;
    std::atomic<bool> is_init;
    uint32_t process_index;
    Tool::ToolMagazine tool;
    std::thread th_handle;
    // 数据采集会话管理器：工艺 GrindUnit/CutUnit 经事件总线驱动其开始/结束
    std::unique_ptr<WOLIF::collection::CollectionManager> collection_mgr_;
    // 工艺事件 web 上报器：弱依赖外部可视化后端，离线/超时只丢事件不影响工艺
    std::unique_ptr<WOLIF::report::ProcessEventReporter> process_reporter_;
    std::string get_system_time();
    int16_t auto_motor_pwm = -1000;
    void poll_error();


    //
    std::vector<std::vector<double>> ref_pos;
    int32_t error_correction_type;
    

};
