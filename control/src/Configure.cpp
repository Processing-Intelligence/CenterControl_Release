
#include "Configure.h"

namespace Config{

int SystemConfig::InitConfig(std::string file)
{
    // 打开配置文件
    std::ifstream configFile(file);
    if (!configFile.is_open()) {
        std::cerr << "JSON Open failure" << std::endl;
        return -1;
    }

    // 解析JSON
    try {
        configFile >> config;
        configFile.close();
    } catch (const nlohmann::json::parse_error& e) {
        std::cerr << "JSON解析失败: " << e.what() << std::endl;
        configFile.close();
        return -2;
    }

    return 0;
}

int SystemConfig::InitProcess(std::string file)
{
    // 打开配置文件
    std::ifstream dataFile(file);
    if (!dataFile.is_open()) {
        std::cerr << "JSON Open failure" << std::endl;
        return -1;
    }

    // 解析JSON
    try {
        dataFile >> process;
        dataFile.close();
    } catch (const nlohmann::json::parse_error& e) {
        std::cerr << "JSON解析失败: " << e.what() << std::endl;
        dataFile.close();
        return -2;
    }


    const nlohmann::ordered_json & ProcessFlow = process["ProcessFlow"];

    process_flow_elements.clear();
    for (const auto& item : ProcessFlow.items()) 
    {
        // printf("%s\n",item.key().c_str());
        process_flow_elements.push_back(item.key());
    }
    return 0;
}

int SystemConfig::InitData(std::string file)
{
    // 打开配置文件
    std::ifstream dataFile(file);
    if (!dataFile.is_open()) {
        std::cerr << "JSON Open failure" << std::endl;
        return -1;
    }

    // 解析JSON
    try {
        dataFile >> data;
        dataFile.close();
    } catch (const nlohmann::json::parse_error& e) {
        std::cerr << "JSON解析失败: " << e.what() << std::endl;
        dataFile.close();
        return -2;
    }
    return 0;
}

int SystemConfig::SaveConfig(std::string file)
{
    try {
        // 保存JSON到文件（美化输出）
        std::ofstream outputFile(file);
        if (outputFile.is_open()) {
            outputFile << config.dump(); // 缩进2个空格
            outputFile.close();
        } else {
            std::cerr << "无法打开文件 config.json" << std::endl;
            return -1;
        }

    } catch (const std::exception& e) {
        std::cerr << "JSON处理错误：" << e.what() << std::endl;
        return 1;
    }
    return 0;
}

int SystemConfig::SaveProcess(nlohmann::ordered_json &data,std::string file)
{
    return SaveData(data,file);
}

int SystemConfig::SaveData(nlohmann::ordered_json &data,std::string file)
{
    try {
        // 保存JSON到文件（美化输出）
        std::ofstream outputFile(file);
        if (outputFile.is_open()) {
            outputFile << data.dump(); // 缩进2个空格
            outputFile.close();
        } else {
            std::cerr << "无法打开文件"<<file << std::endl;
            return -1;
        }

    } catch (const std::exception& e) {
        std::cerr << "JSON处理错误：" << e.what() << std::endl;
        return 1;
    }
    return 0;
}

int SystemConfig::SaveData(std::vector<std::vector<int>> &data,std::string file)
{
    try {
        std::ofstream outputFile(file);
        if (outputFile.is_open()) 
        {
            for (const auto& row : data) 
            {
                for (size_t i = 0; i < row.size(); ++i) 
                {
                    outputFile << row[i];
                    if (i != row.size() - 1)
                    {
                        outputFile << ",";
                    }
                        
                }
                outputFile << "\n";
            }
            outputFile.close();
        } else {
            std::cerr << "无法打开文件"<<file << std::endl;
            return -1;
        }

    } catch (const std::exception& e) {
        std::cerr << "CSV处理错误：" << e.what() << std::endl;
        return 1;
    }
    return 0;
}

int SystemConfig::SaveData(std::vector<std::vector<double>> &data,std::string file)
{
    try {
        std::ofstream outputFile(file);
        if (outputFile.is_open()) 
        {
            for (const auto& row : data) 
            {
                for (size_t i = 0; i < row.size(); ++i) 
                {
                    outputFile << row[i];
                    if (i != row.size() - 1)
                    {
                        outputFile << ",";
                    }
                        
                }
                outputFile << "\n";
            }
            outputFile.close();
        } else {
            std::cerr << "无法打开文件"<<file << std::endl;
            return -1;
        }

    } catch (const std::exception& e) {
        std::cerr << "CSV处理错误：" << e.what() << std::endl;
        return 1;
    }
    return 0;
}

}