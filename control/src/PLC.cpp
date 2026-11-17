
#include "PLC.h"

namespace plc{

#define RDB_NUMBER 1
#define WDB_NUMBER 2
/*
PLC TO 上位机：
1:  地址：%DB1.DBX0.0       (Function_state      功能；0：无任务；1：粗定位；2：精细定位；3：外侧位置3打磨；4：外测位置2打磨)
2：地址：%DB1.DBX1.0     （Aubo_state  功能；aubo 反馈位置;1：处于初始位置 2：处于粗定位位置；3：处于精定位位置11：初始位置移动中；12：粗定位位置移动中；13：精定位位置移动中；）
3：地址：%DB1.DBX2.0     （Rotary_state   功能；1:运动完成）
4：地址：%DB1.DBX3.0     （work_state   功能；工件就绪，加工位是否有物料0，1）

上位机 TO PLC：
1:  地址：%DB2.DBX0.0       (Function  功能；0：无任务；1：粗定位；2：精细定位；3：外侧位置3打磨；4：外测位置2打磨)
2：地址：%DB2.DBX1.0     （Aubo_tpos        功能；aubo 目标位置;1：初始位置；2：粗定位位置；3：精定位位置；）
3：地址：%DB2.DBX2.0     （Rotary_tpos       功能；变位机旋转目标增量目标位置(count)）
4：地址：%DB2.DBX4.0     （Rotary_trig         功能；0->1:开始驱动伺服电机）
*/
bool PLC::Open(std::string ip, int rack, int slot)
{
    if (0==_plc.ConnectTo(ip.c_str(),rack,slot))
    {   error.store(false);
        return true;
    }
    error.store(true);
    return false;
}

void PLC::Close()
{
    _plc.Disconnect();
}

bool PLC::IsError()
{
    return error.load();
}

uint8_t PLC::ReadFunctionState()
{
    if (IsError()) {return 0;}
    mtx.lock();
    uint8_t value=0xFF;
    if (0!=_plc.DBRead(RDB_NUMBER,0,1,(void*)&value))
    {
        error.store(true);
    }
    mtx.unlock();
    return value;
}

uint8_t PLC::ReadAuboState()
{
    if (IsError()) {return 0;}
    mtx.lock();
    uint8_t value=0xFF;
    if (0!=_plc.DBRead(RDB_NUMBER,1,1,(void*)&value))
    {
        error.store(true);
    }
    mtx.unlock();
    return value;
}

uint8_t PLC::ReadRotaryState()
{
    if (IsError()) {return 0;}
    mtx.lock();
    uint8_t value=0xFF;
    if (0!=_plc.DBRead(RDB_NUMBER,2,1,(void*)&value))
    {
        error.store(true);
    }
    mtx.unlock();
    return value;
}

uint8_t PLC::ReadWorkState()
{
    if (IsError()) {return 0;}
    mtx.lock();
    uint8_t value=0xFF;
    if (0!=_plc.DBRead(RDB_NUMBER,3,1,(void*)&value))
    {
        error.store(true);
    }
    mtx.unlock();
    return value;
}

uint8_t PLC::ReadFlexivState()
{
    if (IsError()) {return 0;}
    mtx.lock();
    uint8_t value=0xFF;
    if (0!=_plc.DBRead(RDB_NUMBER,4,1,(void*)&value))
    {
        error.store(true);
    }
    mtx.unlock();
    return value;
}

uint8_t PLC::ReadErrorState()
{
    if (IsError()) {return 0;}
    mtx.lock();
    uint8_t value=0xFF;
    if (0!=_plc.DBRead(RDB_NUMBER,5,1,(void*)&value))
    {
        error.store(true);
    }
    mtx.unlock();
    return value;
}

uint8_t PLC::ReadToolPosState()
{
    if (IsError()) {return 0;}
    mtx.lock();
    uint8_t value=0xFF;
    if (0!=_plc.DBRead(RDB_NUMBER,6,1,(void*)&value))
    {
        error.store(true);
    }
    mtx.unlock();
    return value;
}

int PLC::ReadMotorParams(std::map<std::string, double> &params)
{
    int16_t value = 0;
    mtx.lock();
    if (0 != _plc.DBRead(RDB_NUMBER, 8, 2, (void *)&value))
    {
        error.store(true);
        return -1;
    }

    params["motor_voltage"] = static_cast<double>(value) / 10.0; // 假设PLC中存储的电流值是实际值的10倍
    if (0 != _plc.DBRead(RDB_NUMBER, 10, 2, (void *)&value))
    {
        error.store(true);
        return -1;
    }
    params["motor_current"] = static_cast<double>(value) / 100.0;
    if (0 != _plc.DBRead(RDB_NUMBER, 16, 2, (void *)&value))
    {
        error.store(true);
        return -1;
    }
    double is_true_speed = static_cast<int>(value) == 1 ? 1 : 0.1;
    if (0 != _plc.DBRead(RDB_NUMBER, 12, 2, (void *)&value))
    {
        error.store(true);
        return -1;
    }
    params["motor_pwm"] = static_cast<double>(value) / 10.0;
    if (0 != _plc.DBRead(RDB_NUMBER, 14, 2, (void *)&value))
    {
        error.store(true);
        return -1;
    }
    params["motor_accuracy"] = static_cast<double>(value) * is_true_speed;
    if (0 != _plc.DBRead(RDB_NUMBER, 18, 2, (void *)&value))
    {
        error.store(true);
        return -1;
    }
    params["motor_speed"] = static_cast<double>(value);

    if (0 != _plc.DBRead(RDB_NUMBER, 20, 2, (void *)&value))
    {
        error.store(true);
        return -1;
    }
    params["motor_temperature"] = static_cast<double>(value) / 10.0;
    mtx.unlock();
    return 0;
}
void PLC::WriteFunction(uint8_t value)
{
    if (IsError()) {return;}
    mtx.lock();
    if (0!=_plc.DBWrite(WDB_NUMBER,0,1,&value))
    {
        error.store(true);
    }
    mtx.unlock();
}

void PLC::WriteAuboTpos(uint8_t value)
{
    if (IsError()) {return;}
    mtx.lock();
    if (0!=_plc.DBWrite(WDB_NUMBER,1,1,&value))
    {
        error.store(true);
    }
    mtx.unlock();
}

void PLC::WriteRotaryTpos(int32_t value)
{
    if (IsError()) {return;}
    mtx.lock();
    if (0!=_plc.DBWrite(WDB_NUMBER,2,4,&value))
    {
        error.store(true);
    }
    mtx.unlock();
}

void PLC::WriteRotaryTrig(uint8_t value)
{
    if (IsError()) {return;}
    mtx.lock();
    if (0!=_plc.DBWrite(WDB_NUMBER,6,1,&value))
    {
        error.store(true);
    }
    mtx.unlock();
}

void PLC::WriteProgramNum(uint8_t value)
{
    if (IsError()) {return;}
    mtx.lock();
    if (0!=_plc.DBWrite(WDB_NUMBER,7,1,&value))
    {
        error.store(true);
    }
    mtx.unlock();
}

void PLC::WriteFlexivTrig(uint8_t value)
{
    if (IsError()) {return;}
    mtx.lock();
    if (0!=_plc.DBWrite(WDB_NUMBER,8,1,&value))
    {
        error.store(true);
    }
    mtx.unlock();
}

void PLC::WriteProgramPos(uint8_t value)
{
    if (IsError()) {return;}
    mtx.lock();
    if (0!=_plc.DBWrite(WDB_NUMBER,9,1,&value))
    {
        error.store(true);
    }
    mtx.unlock();
}

void PLC::WriteWorkTrig(uint8_t value)
{
    if (IsError()) {return;}
    mtx.lock();
    if (0!=_plc.DBWrite(WDB_NUMBER,10,1,&value))
    {
        error.store(true);
    }
    mtx.unlock();
}

void PLC::WriteError(uint8_t value)
{
    if (IsError()) {return;}
    mtx.lock();
    if (0!=_plc.DBWrite(WDB_NUMBER,11,1,&value))
    {
        error.store(true);
    }
    mtx.unlock();
}

void PLC::WriteMotorPWM(int16_t value){
    if (IsError())
    {
        return;
    }
    mtx.lock();
    if (0 != _plc.DBWrite(WDB_NUMBER, 12, 2, &value))
    {
        error.store(true);
    }
    mtx.unlock();
}   
}