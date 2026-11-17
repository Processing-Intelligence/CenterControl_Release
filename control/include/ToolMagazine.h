#pragma once
#include <iostream>
#include <fstream>
#include <string>
#include <nlohmann/json.hpp>
#include <vector>
#include <sstream>
#include <stdint.h>
#include <mutex>

namespace Tool{

class ToolMagazine {
public:
    ToolMagazine(){};
    ~ToolMagazine(){};
    int InitToolMagazine(std::string file="./config/tool.json");
    uint16_t GetGrindToolPos();
    uint16_t GetCutToolPos();
    uint16_t GetToolPos(uint16_t type);
    void ReplenishGrindTool(uint16_t pos=0);
    void ReplenishCutTool(uint16_t pos=0);
    void ClearGrindTool(uint16_t pos=0);
    void ClearCutTool(uint16_t pos=0);
    void ReplenishTool(uint16_t pos=0);
    void ClearTool(uint16_t pos=0);
    std::vector<int> GetGrindTools() { return grind_tools; }
    std::vector<int> GetCutTools() { return cut_tools; }
    nlohmann::ordered_json data;
    std::string filename;
    std::vector<std::vector<int>> GetToolInventory();

private:
    int save_data();
    std::mutex mtx;
    std::vector<int> grind_tools = {};
    std::vector<int> cut_tools = {};
};

}
