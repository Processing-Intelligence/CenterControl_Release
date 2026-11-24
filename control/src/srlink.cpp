
#include "SR7Link.h"
#include <fstream>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>
#include <pthread.h>
#include <iostream>
#include <cstdio>

#include <vector>
#include <cmath>
#include <numeric>
#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>


#include "Configure.h"
#include "srlink.h"
#include "cc_log_upper.h"
#define InvalidData -1000000000

static std::string _srlink_get_time()
{
    std::time_t now = std::time(nullptr);
    
    // 转换为本地时间（结构体 tm 包含年月日时分秒）
    std::tm* local_time = std::localtime(&now);
    if (local_time == nullptr) {
        return "";
    }
    
    // 格式化字符串（例如：2024-10-24 15:30:45）
    char time_str[100];
    std::strftime(time_str, sizeof(time_str), "%Y-%m-%d-%H:%M:%S", local_time);
    
    std::string result(time_str);
    return result;
}

static std::tuple<std::vector<int>, std::vector<int>> run_command(const std::string& cmd) {
    std::array<char, 256> buffer{};
    std::string result;
    std::vector<int> values;
    std::vector<int> values2;

    // 打开命令管道
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) {
        throw std::runtime_error("popen() failed!");
    }

    // 读取命令输出
    while (fgets(buffer.data(), buffer.size(), pipe) != nullptr) {
        result += buffer.data();
    }

    // 关闭管道
    pclose(pipe);

    {
        // 查找{}大括号内的数据部分
        size_t start_pos = result.find("{");
        size_t end_pos = result.find("}");

        if (start_pos != std::string::npos && end_pos != std::string::npos && end_pos > start_pos) {
            // 提取大括号内部的内容
            std::string data = result.substr(start_pos + 1, end_pos - start_pos - 1); // 去掉大括号
            std::stringstream ss(data);
            std::string token;

            // 提取逗号分隔的每个数值
            while (std::getline(ss, token, ',')) {
                try {
                    values.push_back(std::stoi(token)); // 转换为整数并存储
                } catch (const std::invalid_argument& e) {
                    // 如果无法转换为整数，则忽略此项
                    CC::LogUpper::Warn("[srlink] 脚本输出含无法解析为整数的字段: {}", token);
                }
            }
        } else {
            CC::LogUpper::Warn("[srlink] 未在大括号内找到有效数据");
        }
    }


    {
        // 查找[]大括号内的数据部分
        size_t start_pos = result.find("[");
        size_t end_pos = result.find("]");

        if (start_pos != std::string::npos && end_pos != std::string::npos && end_pos > start_pos) {
            // 提取大括号内部的内容
            std::string data = result.substr(start_pos + 1, end_pos - start_pos - 1); // 去掉大括号
            std::stringstream ss(data);
            std::string token;

            // 提取逗号分隔的每个数值
            while (std::getline(ss, token, ',')) {
                try {
                    values2.push_back(std::stoi(token)); // 转换为整数并存储
                } catch (const std::invalid_argument& e) {
                    // 如果无法转换为整数，则忽略此项
                    CC::LogUpper::Warn("[srlink] 脚本输出含无法解析为整数的字段: {}", token);
                }
            }
        } else {
            CC::LogUpper::Warn("[srlink] 未在中括号内找到有效数据");
        }
    }

    // 返回提取的整数向量
    return std::tuple<std::vector<int>, std::vector<int>>{values,values2};
}

// ===== 新版 DataAnalysis(17) 输出单行 JSON 的解析结果 =====
struct GrindPlanJson {
    std::vector<double> distances;                 // N+1 个分段阈值(mm)
    std::vector<int>    x;                         // 2N 个端点索引
    std::vector<int>    y;                         // 2N 个端点码值
    double              target = 0.0;              // 目标打磨量(mm)
    std::string         raw;                       // 原始 JSON 文本，落盘供 flexiv 17 读取
};

// 运行新版脚本并解析 {"distances":[],"x":[],"y":[],"target":x}
// 与老 run_command 并存，仅在 type==17 时调用，不影响其他 type
static GrindPlanJson run_command_json(const std::string& cmd) {
    std::array<char, 256> buffer{};
    std::string result;
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) {
        throw std::runtime_error("popen() failed!");
    }
    while (fgets(buffer.data(), buffer.size(), pipe) != nullptr) {
        result += buffer.data();
    }
    pclose(pipe);

    GrindPlanJson gp;
    size_t lb = result.find("{");
    size_t rb = result.rfind("}");
    if (lb == std::string::npos || rb == std::string::npos || rb < lb) {
        throw std::runtime_error("no json found!");
    }
    std::string json_text = result.substr(lb, rb - lb + 1);
    nlohmann::json j = nlohmann::json::parse(json_text);
    gp.distances = j.at("distances").get<std::vector<double>>();
    gp.x         = j.at("x").get<std::vector<int>>();
    gp.y         = j.at("y").get<std::vector<int>>();
    gp.target    = j.at("target").get<double>();
    gp.raw       = json_text;
    return gp;
}


static int __save_data(std::vector<int> &data,std::string file)
{
    try {
        std::ofstream outputFile(file);
        if (outputFile.is_open()) 
        {
            for (size_t i = 0; i < data.size(); ++i) 
            {
                outputFile << data[i];
                if (i != data.size() - 1)
                {
                    outputFile << ",";
                }   
            } 
            outputFile << "\n"; 
            outputFile.close();
        } else {
            CC::LogUpper::Error("[srlink] 无法打开文件: {}", file);
            return -1;
        }

    } catch (const std::exception& e) {
        CC::LogUpper::Error("[srlink] CSV 处理异常: {}", e.what());
        return 1;
    }
    return 0;
}
static int __save_data(std::vector<double> &data,std::string file)
{
    try {
        std::ofstream outputFile(file);
        if (outputFile.is_open()) 
        {
            for (size_t i = 0; i < data.size(); ++i) 
            {
                outputFile << data[i];
                if (i != data.size() - 1)
                {
                    outputFile << ",";
                }   
            } 
            outputFile << "\n"; 
            outputFile.close();
        } else {
            CC::LogUpper::Error("[srlink] 无法打开文件: {}", file);
            return -1;
        }

    } catch (const std::exception& e) {
        CC::LogUpper::Error("[srlink] CSV 处理异常: {}", e.what());
        return 1;
    }
    return 0;
}

static void EulerZYX2Rotation(const double eulerZ, const double eulerY, const double eulerX,double r[9])
{
	double ci = cos(eulerX); 
	double cj = cos(eulerY); 
	double ch = cos(eulerZ); 
	double si = sin(eulerX); 
	double sj = sin(eulerY); 
	double sh = sin(eulerZ); 
	double cc = ci * ch; 
	double cs = ci * sh; 
	double sc = si * ch; 
	double ss = si * sh;
  
	r[0]=cj * ch; r[1]=sj * sc - cs; r[2]=sj * cc + ss;
	r[3]=cj * sh; r[4]=sj * ss + cc; r[5]=sj * cs - sc; 
	r[6]=-sj;     r[7]=cj * si;      r[8]=cj * ci;
}



void CameraOfflineCallBack(int dwDeviceId, int cmd)
{
    CC::LogUpper::Warn("[srlink] 相机设备离线 deviceId={} cmd={}", dwDeviceId, cmd);
}

static std::vector<int> split_ip(const std::string& ip) {
    std::vector<int> result;
    std::stringstream ss(ip);
    std::string segment;
    
    while (getline(ss, segment, '.')) {
        result.push_back(stoi(segment));
    }
    return result;
}

std::tuple<int, int> GetLink(const std::string &ip,double mapcoeff,double mapcoeffinit,std::vector<int> &data,std::vector<int> &usedata)
{
    data.clear();
    usedata.clear();
    int res=0;
    int ret=0;
    int* heightdata=NULL;
    unsigned int *encoderdata=NULL;
    int out_pos=0;
    SR7IF_ETHERNET_CONFIG SREthernetConFig;             //Ethernet communication settings
    //获取IP控件地址4个值
    std::vector<int> _ip=split_ip(ip);
    SREthernetConFig.abyIpAddress[0]=_ip[0];
    SREthernetConFig.abyIpAddress[1]=_ip[1];
    SREthernetConFig.abyIpAddress[2]=_ip[2];
    SREthernetConFig.abyIpAddress[3]=_ip[3];

    const int DEVICE_ID = 0;             //The communication device to communicate with.
    do{
        //连接相机
        int ret = SR7IF_EthernetOpenExt(DEVICE_ID, &SREthernetConFig,2000,CameraOfflineCallBack);
        if (ret != 0)
        {
            res=-1;
            CC::LogUpper::Error("[srlink] SR7IF_EthernetOpenExt 连接相机失败 error code={}", ret);
            return std::make_tuple(res, 0);
        }
    
        int width = SR7IF_ProfileDataWidth(DEVICE_ID,nullptr);
        heightdata = new int[width];
        for(int i = 0; i < width; i ++)
        {
            heightdata[i] = InvalidData;
        }
 
        encoderdata = new unsigned int[width];
        ret = SR7IF_GetSingleProfile(DEVICE_ID,heightdata,encoderdata);
        if (ret != 0)
        {
            res=-2;
            CC::LogUpper::Error("[srlink] SR7IF_GetSingleProfile 取轮廓失败 error code={}", ret);
            break;
        }
        sleep(1);

        double sum=0;
        int sum_n=0;
        for (int i = 0; i < width; i++)
        {
            //std::cout << "heightdata[" << i << "] = " << heightdata[i] << std::endl;
            if ( heightdata[i]!=InvalidData)
            {
                data.push_back(heightdata[i]);
            }
        }

        // for (int i = 0; i < (int)(data.size()*4.0/5.0); i++)
        // {
        //     sum+=data[i];
        //     sum_n++;
        //     usedata.push_back(data[i]);
        // }
        int start=(int)(data.size()*0.2778);
        for (size_t i = start; i < data.size(); i++)
        {
            sum+=data[i];
            sum_n++;
            usedata.push_back(data[i]);
        }


        out_pos=(int)(mapcoeff*(sum/sum_n-mapcoeffinit));
    }while(0);

    ret = SR7IF_CommClose(DEVICE_ID);
    if (ret != 0)
    {
        res=-3;
        CC::LogUpper::Warn("[srlink] SR7IF_CommClose 关闭通信失败 error code={}", ret);
    }
    if (NULL!=heightdata) delete heightdata;
    if (NULL!=encoderdata) delete encoderdata;
    return std::make_tuple(res, out_pos);
}

std::tuple<int, std::vector<std::vector<double>>> GetLinkForErrorCorrection(const std::string &ip,const std::vector<double> &coordinate,const std::vector<int> &cutzone,int32_t type,std::vector<int> &data,std::vector<int> &usedata)
{
    data.clear();
    usedata.clear();
    int res=0;
    int ret=0;
    int* heightdata=NULL;
    unsigned int *encoderdata=NULL;
    std::vector<std::vector<double>> out_pos;
    out_pos.clear();
    SR7IF_ETHERNET_CONFIG SREthernetConFig;             //Ethernet communication settings
    //获取IP控件地址4个值
    std::vector<int> _ip=split_ip(ip);
    SREthernetConFig.abyIpAddress[0]=_ip[0];
    SREthernetConFig.abyIpAddress[1]=_ip[1];
    SREthernetConFig.abyIpAddress[2]=_ip[2];
    SREthernetConFig.abyIpAddress[3]=_ip[3];

    const int DEVICE_ID = 0;             //The communication device to communicate with.
    do{
        //连接相机
        int ret = SR7IF_EthernetOpenExt(DEVICE_ID, &SREthernetConFig,2000,CameraOfflineCallBack);
        if (ret != 0)
        {
            res=-1;
            CC::LogUpper::Error("[srlink] SR7IF_EthernetOpenExt 连接相机失败 error code={}", ret);
            return std::make_tuple(res, out_pos);
        }
    
        int width = SR7IF_ProfileDataWidth(DEVICE_ID,nullptr);
        heightdata = new int[width];
        for(int i = 0; i < width; i ++)
        {
            heightdata[i] = InvalidData;
        }
 
        encoderdata = new unsigned int[width];
        ret = SR7IF_GetSingleProfile(DEVICE_ID,heightdata,encoderdata);
        if (ret != 0)
        {
            res=-2;
            CC::LogUpper::Error("[srlink] SR7IF_GetSingleProfile 取轮廓失败 error code={}", ret);
            break;
        }
        double x_interval =SR7IF_ProfileData_XPitch(DEVICE_ID,nullptr);

        std::vector<double> dataz_mm_tmp;
        std::vector<double> datax_mm_tmp;
        for (int i = 0; i < width; ++i)
        {
            //std::cout << "heightdata[" << i << "] = " << heightdata[i] << std::endl;
            if ( heightdata[i]!=InvalidData)
            {
                data.push_back(heightdata[i]);

                //物理转换
                dataz_mm_tmp.push_back(heightdata[i]/100000.00);
                datax_mm_tmp.push_back((i-1601) * x_interval);
            }
        }
        //printf("width:%d,%ld",width,data.size());
        std::vector<double> dataz_mm(dataz_mm_tmp.begin() + cutzone[0], dataz_mm_tmp.begin() + (dataz_mm_tmp.size()-cutzone[1]));
        std::vector<double> datax_mm(datax_mm_tmp.begin() + cutzone[0], datax_mm_tmp.begin() + (datax_mm_tmp.size()-cutzone[1]));
        std::vector<int> data_cut(data.begin() + cutzone[0], data.begin() + (data.size()-cutzone[1]));
        usedata=data_cut;
        std::string tm=_srlink_get_time();
        std::string filename="./depend/"+std::to_string(type)+"/"+tm+"_data.csv";
        __save_data(data_cut,filename);
        
        __save_data(dataz_mm,"./depend/"+std::to_string(type)+"/"+tm+"_data_z.csv");
        __save_data(datax_mm,"./depend/"+std::to_string(type)+"/"+tm+"_data_x.csv");

        std::vector<int> data_index;
        std::vector<int> data_value;
        if (type == 17) {
            sleep(10);
            // 新版脚本输出单行 JSON：取 x/y 端点(下游复用)，并把完整计划落盘供 flexiv 17 状态机读取
            GrindPlanJson plan_json = run_command_json("python3 ./depend/"+std::to_string(type)+"/"+"DataAnalysis"+std::to_string(type)+".py "+filename+" --save");
            data_index = plan_json.x;
            data_value = plan_json.y;
            std::filesystem::create_directories("./depend/17/tmp");
            std::ofstream jf("./depend/17/tmp/grind_plan.json");
            if (jf.is_open()) { jf << plan_json.raw; jf.close(); }
        } else {
            // 其他 type 保持原文本格式 {..}[..] 解析，工作流不变
            auto data_py = run_command("python3 ./depend/"+std::to_string(type)+"/"+"DataAnalysis"+std::to_string(type)+".py "+filename+" --save");
            data_index = std::get<0>(data_py);
            data_value = std::get<1>(data_py);
        }
        double r[3][3];
        double p[3]={coordinate[0],coordinate[1],coordinate[2]};
        EulerZYX2Rotation(coordinate[5], coordinate[4], coordinate[3],&(r[0][0]));

        CC::LogUpper::Debug("[srlink] ========标定齐次矩阵========");
        CC::LogUpper::Debug("[srlink] 矩阵行1 {},{},{},{}", r[0][0],r[0][1],r[0][2],p[0]);
        CC::LogUpper::Debug("[srlink] 矩阵行2 {},{},{},{}", r[1][0],r[1][1],r[1][2],p[1]);
        CC::LogUpper::Debug("[srlink] 矩阵行3 {},{},{},{}", r[2][0],r[2][1],r[2][2],p[2]);
        CC::LogUpper::Debug("[srlink] 矩阵行4 {},{},{},{}", 0.0,0.0,0.0,1.0);
        CC::LogUpper::Debug("[srlink] ==========================");

        for (size_t i=0;i<data_index.size();i++)
        {
            double tmp[3]={datax_mm[data_index[i]],0,data_value[i]/100000.00};
            std::vector<double> pw(3);
            pw[0]=r[0][0]*tmp[0]+r[0][1]*tmp[1]+r[0][2]*tmp[2]+p[0];
            pw[1]=r[1][0]*tmp[0]+r[1][1]*tmp[1]+r[1][2]*tmp[2]+p[1];
            pw[2]=r[2][0]*tmp[0]+r[2][1]*tmp[1]+r[2][2]*tmp[2]+p[2];
            out_pos.push_back(pw);
            CC::LogUpper::Debug("[srlink] 点{} 世界坐标({},{},{}) 局部坐标({},{},{})", i,pw[0],pw[1],pw[2],tmp[0],tmp[1],tmp[2]);
        }
/*
        switch (type)
        { 
            case 13:
                for (size_t i=0;i<data_index.size();i++)
                {
                    double tmp[3]={datax_mm[data_index[i]],0,dataz_mm[data_index[i]]};
                    if (i%2==1)
                    {
                        tmp[2]=dataz_mm[data_index[i-1]];
                    }
                    std::vector<double> pw(3);
                    pw[0]=r[0][0]*tmp[0]+r[0][1]*tmp[1]+r[0][2]*tmp[2]+p[0];
                    pw[1]=r[1][0]*tmp[0]+r[1][1]*tmp[1]+r[1][2]*tmp[2]+p[1];
                    pw[2]=r[2][0]*tmp[0]+r[2][1]*tmp[1]+r[2][2]*tmp[2]+p[2];
                    out_pos.push_back(pw);
                    printf("%ld:%f,%f,%f==%f,%f,%f\n",i,pw[0],pw[1],pw[2],tmp[0],tmp[1],tmp[2]);
                }
                break;
            default:
                for (size_t i=0;i<data_index.size();i++)
                {
                    double tmp[3]={datax_mm[data_index[i]],0,dataz_mm[data_index[i]]};
                    std::vector<double> pw(3);
                    pw[0]=r[0][0]*tmp[0]+r[0][1]*tmp[1]+r[0][2]*tmp[2]+p[0];
                    pw[1]=r[1][0]*tmp[0]+r[1][1]*tmp[1]+r[1][2]*tmp[2]+p[1];
                    pw[2]=r[2][0]*tmp[0]+r[2][1]*tmp[1]+r[2][2]*tmp[2]+p[2];
                    out_pos.push_back(pw);
                    printf("%ld:%f,%f,%f==%f,%f,%f\n",i,pw[0],pw[1],pw[2],tmp[0],tmp[1],tmp[2]);
                }
                break;
        }
*/
    }while(0);

    ret = SR7IF_CommClose(DEVICE_ID);
    if (ret != 0)
    {
        res=-3;
        CC::LogUpper::Warn("[srlink] SR7IF_CommClose 关闭通信失败 error code={}", ret);
    }
    if (NULL!=heightdata) delete heightdata;
    if (NULL!=encoderdata) delete encoderdata;
    return std::make_tuple(res, out_pos);
}

std::tuple<int, double> GetLinkForHigh(const std::string &ip,std::vector<int> &data,std::vector<int> &usedata)
{
    data.clear();
    usedata.clear();
    int res=0;
    double out_high=0;

    return std::make_tuple(res, out_high);
}
