#pragma once
#include <iostream>
#include <thread>
#include <atomic>
#include <chrono>
#include <vector>
#include <cmath>
#include <limits>
#include <algorithm>
namespace plc{
    class PLC;
}

int OpenModbus(std::string ip,int port);

uint8_t GetGrindTerminationSignal(const std::vector<std::vector<double>> &ref_pos,
    double gtc,int32_t type,
    std::vector<double> offset, 
    int posn,std::atomic<int> &stop_state,
    plc::PLC* p_plc = nullptr,
    bool non_line_points = false
);

uint8_t GetGrindTerminationSignal17(
    const std::vector<std::vector<double>> &ref_pos,
    double gtc,int32_t type,
    std::vector<double> offset, 
    int posn,std::atomic<int> &stop_state,
    plc::PLC* p_plc = nullptr,
    bool non_line_points = false
);

uint8_t GetCutTerminationSignal(double ctc,std::atomic<int> &stop_state);

std::tuple<int, double> GetGridWear();

std::tuple<int, double> GetCutWear();

int TestModbus();

void CloseModbus();