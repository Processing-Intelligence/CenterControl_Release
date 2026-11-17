#pragma once
#include <cstddef>
#include <iostream>
#include <string>
#include <unistd.h>
#include <stdint.h>
#include <tuple>
#include "snap7/snap7.h"
#include <atomic>
#include <mutex>
#include <map>
namespace plc{

class PLC {
public:
    PLC(){error.store(false);};
    ~PLC(){};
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

private:
    TS7Client _plc;
    std::atomic<bool> error;
    std::mutex mtx;
};
}
