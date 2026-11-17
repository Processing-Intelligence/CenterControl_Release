#include "ToolMagazine.h"
namespace Tool{

    int ToolMagazine::InitToolMagazine(std::string file)
    {
        filename=file;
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
    uint16_t ToolMagazine::GetGrindToolPos()
    {
        uint16_t pos=0;
        mtx.lock();
        std::vector<int> tmp=data["Tool"]["grind"].get<std::vector<int>>();
        std::vector<int> tmp1=data["Tool"]["cut"].get<std::vector<int>>();
        for (size_t i=0;i<tmp.size();i++)
        {
            if (0!=tmp[i])
            {
                pos=i+1;
                tmp[i]=0;
                break;
            }
        }
        data["Tool"]["grind"]=tmp;
        if (0!=save_data())
        {
            pos=0;
        }
        mtx.unlock();
        if (0==pos)
        {
            return 0;
        }
        return pos+tmp1.size();
    }
    uint16_t ToolMagazine::GetCutToolPos()
    {
        uint16_t pos=0;
        mtx.lock();
        std::vector<int> tmp=data["Tool"]["cut"].get<std::vector<int>>();
        for (size_t i=0;i<tmp.size();i++)
        {
            if (0!=tmp[i])
            {
                pos=i+1;
                tmp[i]=0;
                break;
            }
        }
        data["Tool"]["cut"]=tmp;
        if (0!=save_data())
        {
            pos=0;
        }
        mtx.unlock();
        return pos;
    }

    uint16_t ToolMagazine::GetToolPos(uint16_t type)
    {
        if (1==type)
        {
            return GetCutToolPos();
        }
        else
        {
            return GetGrindToolPos();
        }
    }

    void ToolMagazine::ReplenishGrindTool(uint16_t pos)
    {
        mtx.lock();
        std::vector<int> tmp=data["Tool"]["grind"].get<std::vector<int>>();
        mtx.unlock();
        if (pos>tmp.size())
        {
            return;
        }
        if (0==pos)
        {
            for (size_t i=0;i<tmp.size();i++)
            {
                tmp[i]=1;
            }
        }
        else
        {
            tmp[pos-1]=1;
        }
        mtx.lock();
        data["Tool"]["grind"]=tmp;
        save_data();
        mtx.unlock();
    }

    void ToolMagazine::ReplenishCutTool(uint16_t pos)
    {
        mtx.lock();
        std::vector<int> tmp=data["Tool"]["cut"].get<std::vector<int>>();
        mtx.unlock();
        if (pos>tmp.size())
        {
            return;
        }
        if (0==pos)
        {
            for (size_t i=0;i<tmp.size();i++)
            {
                tmp[i]=1;
            }
        }
        else
        {
            tmp[pos-1]=1;
        }
        mtx.lock();
        data["Tool"]["cut"]=tmp;
        save_data();
        mtx.unlock();
    }

    void ToolMagazine::ClearGrindTool(uint16_t pos)
    {
        mtx.lock();
        std::vector<int> tmp=data["Tool"]["grind"].get<std::vector<int>>();
        mtx.unlock();
        if (pos>tmp.size())
        {
            return;
        }
        if (0==pos)
        {
            for (size_t i=0;i<tmp.size();i++)
            {
                tmp[i]=0;
            }
        }
        else
        {
            tmp[pos-1]=0;
        }
        mtx.lock();
        data["Tool"]["grind"]=tmp;
        save_data();
        mtx.unlock();
    }

    void ToolMagazine::ClearCutTool(uint16_t pos)
    {
        mtx.lock();
        std::vector<int> tmp=data["Tool"]["cut"].get<std::vector<int>>();
        mtx.unlock();
        if (pos>tmp.size())
        {
            return;
        }
        if (0==pos)
        {
            for (size_t i=0;i<tmp.size();i++)
            {
                tmp[i]=0;
            }
        }
        else
        {
            tmp[pos-1]=0;
        }
        mtx.lock();
        data["Tool"]["cut"]=tmp;
        save_data();
        mtx.unlock();
    }

    void ToolMagazine::ReplenishTool(uint16_t pos)
    {
        if (0==pos)
        {
            ReplenishCutTool(pos);
            ReplenishGrindTool(pos);
        }else if (pos<=30)
        {
            ReplenishCutTool(pos);
        }else if (pos<=60)
        {
            ReplenishGrindTool(pos-30);

        }
    }

    void ToolMagazine::ClearTool(uint16_t pos)
    {
        if (0==pos)
        {
            ClearCutTool(pos);
            ClearGrindTool(pos);
        }else if (pos<=30)
        {
            ClearCutTool(pos);
        }else if (pos<=60)
        {
            ClearGrindTool(pos-30);

        }
    }

    std::vector<std::vector<int>> ToolMagazine::GetToolInventory()
    {
        mtx.lock();
        std::vector<std::vector<int>> ret;
        std::vector<int> cut=data["Tool"]["cut"].get<std::vector<int>>();
        std::vector<int> grind=data["Tool"]["grind"].get<std::vector<int>>();
        mtx.unlock();
        ret.push_back(std::vector<int> (cut.begin() + 0, cut.begin() + 6));
        ret.push_back(std::vector<int> (cut.begin() + 6, cut.begin() + 12));
        ret.push_back(std::vector<int> (cut.begin() + 12, cut.begin() + 18));
        ret.push_back(std::vector<int> (cut.begin() + 18, cut.begin() + 24));
        ret.push_back(std::vector<int> (cut.begin() + 24, cut.begin() + 30));
        ret.push_back(std::vector<int> (grind.begin() + 0, grind.begin() + 6));
        ret.push_back(std::vector<int> (grind.begin() + 6, grind.begin() + 12));
        ret.push_back(std::vector<int> (grind.begin() + 12, grind.begin() + 18));
        ret.push_back(std::vector<int> (grind.begin() + 18, grind.begin() + 24));
        ret.push_back(std::vector<int> (grind.begin() + 24, grind.begin() + 30));
        return ret;
        
    }

    int ToolMagazine::save_data()
    {
        try {
            // 保存JSON到文件（美化输出）
            std::ofstream outputFile(filename);
            if (outputFile.is_open()) {
                outputFile << data.dump(); // 缩进2个空格
                outputFile.close();
            } else {
                std::cerr << "无法打开文件 data.json" << std::endl;
                return -1;
            }

        } catch (const std::exception& e) {
            std::cerr << "JSON处理错误：" << e.what() << std::endl;
            return -2;
        }
        return 0;
    }

}