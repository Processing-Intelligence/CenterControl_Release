#pragma once
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>
#include <unistd.h>
#include <tuple>
#include <chrono>
#include <cstring>
#include "snap7/snap7.h"
#include <atomic>
#include <mutex>
#include <map>
namespace plc{

class PLC {
public:
    PLC();
    ~PLC();
    bool Open(std::string ip, int rack, int slot);
    void Close();
    uint8_t ReadFunctionState();
    uint8_t ReadAuboState();
    uint8_t ReadRotaryState();
    uint8_t ReadWorkState();
    uint8_t ReadFlexivState();
    uint8_t ReadErrorState();
    uint8_t ReadToolPosState();
    int ReadMotorParams(std::map<std::string, double>& params);
    // 按智采平台 DB24 点表读取：电压/电流/转速、打磨力(16)/切割力(20)、
    // 机器人点位 Robot-X/Y/Z(88/92/96) 与姿态角 Robot-Rx/Ry/Rz(100/104/108)
    int ReadProcessData(std::map<std::string, double>& params);
    void WriteFunction(uint8_t value);
    void WriteAuboTpos(uint8_t value);
    void WriteRotaryTpos(int32_t value);
    void WriteRotaryTrig(uint8_t value);
    void WriteProgramNum(uint8_t value);
    void WriteFlexivTrig(uint8_t value);
    void WriteProgramPos(uint8_t value);
    void WriteWorkTrig(uint8_t value);
    void WriteError(uint8_t value);
    void WriteMotorPWM(int16_t value);
    bool IsError();

    // 主机 CPU 字节序自动检测：true=小端（x86/ARM 常见），false=大端。
    // S7 协议固定大端，默认解析路径与主机端序无关，该接口主要用于诊断/日志。
    static bool IsHostLittleEndian();

    // 现场兼容开关：默认 false，按 S7 标准大端解析，在任意端序的 CPU 上都正确，无需配置。
    // 仅当确认 PLC/网关侧已经预先做过字节交换、缓冲区字节序与主机一致时，传 true
    // 走本地序透传解释（memcpy，自动跟随主机端序）。
    void SetPreSwappedMode(bool enabled);
    // 供外部看门狗或人工主动触发一次重连（不受重连节流间隔限制）
    bool Reconnect();

private:
    TS7Client _plc;
    std::atomic<bool> error;
    std::mutex mtx;

    // 保存连接参数，供掉线后自动重连使用
    std::string _ip;
    int _rack;
    int _slot;
    // true=PLC 侧已预交换，按主机本地序解释；false=标准 S7 大端解析（默认）
    std::atomic<bool> _pre_swapped_mode;
    // 重连节流：避免故障态下高频发起连接请求
    std::chrono::steady_clock::time_point _last_reconnect_tp;

    // 以下方法均要求调用方已持有 mtx
    bool _reconnectLocked();
    bool _ensureConnectedLocked();
};
}
