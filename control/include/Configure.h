#pragma once
#include <iostream>
#include <fstream>
#include <string>
#include "nlohmann/json.hpp"
#include <vector>
#include <sstream>
#include <stdint.h>
namespace Config{

#define ImageProcessing(v) config["ImageProcessing"][v]
#define LineScanProcessingIP config["LineScanProcessing"]["ip"]
#define PLC(v)  config["PLC"][v]
#define Flexiv(v) config["Flexiv"][v]
#define CoarseLocalization(v) config["CoarseLocalization"][v]
#define PrecisionLocalization(v,d) config["PrecisionLocalization"][v+std::to_string(d)]
#define Capacity(v) config["Capacity"][v]
#define SafeLimit(v) config["SafeLimit"][v]
#define TerminationCondition(v) config["TerminationCondition"][v]
#define ProcessFlowType(v) process["ProcessFlow"][cdata.process_flow_elements[v]]["type"].get<int32_t>()
#define ProcessFlowTypeData(v) process["ProcessFlow"][cdata.process_flow_elements[v]]["data"].get<int32_t>()
#define ProcessFlowNum process_flow_elements.size()

#define CalibrateCoordinatesData(v) data["CalibrateCoordinates"][std::to_string(v)]["data"].get<std::vector<double>>()
#define CalibrateCoordinatesCutZone(v) data["CalibrateCoordinates"][std::to_string(v)]["cutzone"].get<std::vector<int>>()
#define GrindOffset(v) data["Grind"][std::to_string(v)]["offset"].get<std::vector<double>>()
#define GrindTermination(v) data["Grind"][std::to_string(v)]["termination"].get<double>()
#define GrindPosn(v) data["Grind"][std::to_string(v)]["posn"].get<int>()
#define NonLinePointsDatas config["NonLinePointsDatas"].get<std::vector<int>>()

class SystemConfig {
public:
    SystemConfig(){};
    ~SystemConfig(){};
    int InitConfig(std::string file="./config/config.json");
    int InitProcess(std::string file="./config/process.json");
    int InitData(std::string file="./config/data.json");
    nlohmann::ordered_json config;
    nlohmann::ordered_json process;
    std::vector<std::string> process_flow_elements;
    nlohmann::ordered_json data;
    int SaveConfig(std::string file="./config/config.json");
    int SaveProcess(nlohmann::ordered_json &data,std::string file="./config/process.json");
    int SaveData(nlohmann::ordered_json &data,std::string file);
    int SaveData(std::vector<std::vector<int>> &data,std::string file);
    int SaveData(std::vector<std::vector<double>> &data,std::string file);
};
}


