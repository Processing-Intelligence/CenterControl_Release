
#include <flexiv.h>
#include <math.h>
#include <iostream>
#include <vector>
#include <filesystem>
#include <Eigen/Dense>
#include <cmath>
#include <nlohmann/json.hpp>
#include <fstream>
#include <deque>
#include <cmath>
#include <algorithm>
#include <string>
#include <modbus/modbus.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <fcntl.h>
#include <poll.h>
#include <arpa/inet.h>
#include <atomic>
#include <ctime>
#include <limits>
#include "cc_log_upper.h"
#include "PLC.h"


static double run_command(const std::string& cmd) {
    std::array<char, 256> buffer{};
    std::string result;
    double value=0;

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

    // 查找大括号内的数据部分
    size_t start_pos = result.find("{");
    size_t end_pos = result.find("}");

    if (start_pos != std::string::npos && end_pos != std::string::npos && end_pos > start_pos) {
        // 提取大括号内部的内容
        std::string data = result.substr(start_pos + 1, end_pos - start_pos - 1); // 去掉大括号
        
        try {
            value=std::stod(data); // 转换为整数并存储
        } catch (const std::invalid_argument& e) {
            // 如果无法转换为整数，则忽略此项
            std::cerr << "Invalid data: " << data << std::endl;
        }
        
    } else {
        std::cerr << "No valid data found between braces!" << std::endl;
    }

    // 返回提取的整数向量
    return value;
}

static void _save_vector_vector(std::string name,std::vector<std::vector<double>> data)
{
    std::ofstream outputFile2(name);
    if (outputFile2.is_open()) 
    {
        for (const auto& row : data) 
        {
            for (size_t i = 0; i < row.size(); ++i) 
            {
                outputFile2 << row[i];
                if (i != row.size() - 1)
                {
                    outputFile2 << ",";
                }           
            }
            outputFile2 << "\n";
        }
        outputFile2.close();
    }
}

static void _save_vector(std::string name,std::vector<double> data)
{
    std::ofstream outputFile2(name);
    if (outputFile2.is_open()) 
    {
        for (size_t i = 0; i < data.size(); ++i) 
        {
            outputFile2 << data[i];
            if (i != data.size() - 1)
            {
                outputFile2 << ",";
            }           
        }
        outputFile2 << "\n";
        outputFile2.close();
    }
}

static std::string _get_time()
{
    std::time_t now = std::time(nullptr);
    
    // 转换为本地时间（结构体 tm 包含年月日时分秒）
    std::tm* local_time = std::localtime(&now);
    if (local_time == nullptr) {
        return "";
    }
    
    // 格式化字符串（例如：2024-10-24 15:30:45）
    char time_str[100];
    //std::strftime(time_str, sizeof(time_str), "%Y-%m-%d-%H:%M:%S", local_time);
    std::strftime(time_str, sizeof(time_str), "%Y-%m-%d-%H%M%S", local_time);
    std::string result(time_str);
    return result;
}

static modbus_t *ctx=NULL;
static std::atomic<bool> is_stop;

using Vec3 = Eigen::Vector3d;

/* ======================= 数据结构 ======================= */

struct Plane {
    Vec3 point;    // 平面上一点
    Vec3 normal;   // 单位法向
};

struct Line3D {
    Vec3 point;     // 直线上一点
    Vec3 direction; // 单位方向向量
};

inline double clamp(double x, double lo, double hi)
{
    return (x < lo) ? lo : (x > hi) ? hi : x;
}

/* ======================= 工具函数 ======================= */

// ---------- 平面拟合（最小二乘 / PCA） ----------
static Plane fitPlane(const std::vector<Vec3>& points)
{
    Vec3 centroid = Vec3::Zero();
    for (const auto& p : points) centroid += p;
    centroid /= points.size();

    Eigen::MatrixXd A(points.size(), 3);
    for (size_t i = 0; i < points.size(); ++i)
        A.row(i) = (points[i] - centroid).transpose();

    Eigen::JacobiSVD<Eigen::MatrixXd> svd(
        A, Eigen::ComputeThinV);

    Vec3 normal = svd.matrixV().col(2); // 最小奇异值方向

    return { centroid, normal.normalized() };
}

// ---------- 直线拟合（TLS / PCA） ----------
static Line3D fitLinePCA(const std::vector<Vec3>& points)
{
    Vec3 centroid = Vec3::Zero();
    for (const auto& p : points) centroid += p;
    centroid /= points.size();

    Eigen::MatrixXd A(points.size(), 3);
    for (size_t i = 0; i < points.size(); ++i)
        A.row(i) = (points[i] - centroid).transpose();

    Eigen::JacobiSVD<Eigen::MatrixXd> svd(
        A, Eigen::ComputeThinV);

    Vec3 direction = svd.matrixV().col(0); // 最大奇异值方向

    return { centroid, direction.normalized() };
}

// ---------- 点投影到平面 ----------
static Vec3 projectPointToPlane(const Vec3& p, const Plane& plane)
{
    double d = plane.normal.dot(p - plane.point);
    return p - d * plane.normal;
}

// ---------- 直线投影到平面 ----------
static Line3D projectLineToPlane(const Line3D& line, const Plane& plane)
{
    Vec3 p_proj = projectPointToPlane(line.point, plane);

    Vec3 d_proj = line.direction
        - plane.normal * plane.normal.dot(line.direction);

    if (d_proj.norm() < 1e-8) {
        std::cerr << "Warning: line nearly perpendicular to plane." << std::endl;
    }

    return { p_proj, d_proj.normalized() };
}

// ---------- 直线-线段最短距离 ----------
static double distanceLineToSegment(
    const Vec3& l0, const Vec3& l1,
    const Vec3& s0, const Vec3& s1)
{
    Vec3 u = l1 - l0;
    Vec3 v = s1 - s0;
    Vec3 w = l0 - s0;

    double a = u.dot(u);
    double b = u.dot(v);
    double c = v.dot(v);
    double d = u.dot(w);
    double e = v.dot(w);

    double denom = a * c - b * b;
    double sc, tc;

    if (denom < 1e-12) {
        sc = 0.0;
        tc = e / c;
    } else {
        sc = (b * e - c * d) / denom;
        tc = (a * e - b * d) / denom;
    }

    tc = clamp(tc, 0.0, 1.0);

    Vec3 dP = w + sc * u - tc * v;
    return dP.norm();
}



// ---- 新增：重连 + timeout + keepalive（生产稳定性）----
static std::string g_modbus_ip;      // 保存连接参数，供失败重连使用
static int g_modbus_port = 502;

// TCP 连接预检测：非阻塞 connect + poll 超时（默认 10s）。
// 避免 modbus_connect（阻塞、无超时参数）在目标不可达时卡系统默认 ~2 分钟。
// 成功返回 0，失败返回 -1。
static int tcp_check_reachable(const std::string &ip, int port, int timeout_ms)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) <= 0) { close(fd); return -1; }

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    if (rc != 0 && errno != EINPROGRESS) { close(fd); return -1; }

    struct pollfd pfd = {fd, POLLOUT, 0};
    int pr = poll(&pfd, 1, timeout_ms);
    if (pr <= 0 || (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) { close(fd); return -1; }

    int err = 0;
    socklen_t len = sizeof(err);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) { close(fd); return -1; }

    fcntl(fd, F_SETFL, flags);   // 恢复原阻塞模式
    close(fd);                    // 探测连接使命完成，关闭
    return 0;
}

// SO_KEEPALIVE idle=10s：每次 connect 都会新建 socket，必须每次重连后重新设置
static void SetupModbusKeepAlive(int fd)
{
    int keepalive = 1;
    setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &keepalive, sizeof(keepalive));
    int keepidle = 10;    // 空闲 10s 开始探测
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &keepidle, sizeof(keepidle));
    int keepintvl = 3;    // 探测间隔 3s
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &keepintvl, sizeof(keepintvl));
    int keepcnt = 3;      // 连续 3 次失败判定链路断开
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &keepcnt, sizeof(keepcnt));
}

// 建立新连接：10s 超时预检测 + new + 响应超时1s + connect + keepalive
static bool ReconnectModbus()
{
    if (ctx) { modbus_close(ctx); modbus_free(ctx); ctx = NULL; }

    // 10s 连接超时预检测：目标不可达直接判失败，避免 modbus_connect 阻塞系统默认 ~2 分钟
    // if (tcp_check_reachable(g_modbus_ip, g_modbus_port, 10000) != 0) {
    //     CC::LogUpper::Error("[modbus] reach-check FAILED (timeout 10s), skip connect");
    //     return false;
    // }

    ctx = modbus_new_tcp(g_modbus_ip.c_str(), g_modbus_port);
    if (!ctx) { CC::LogUpper::Error("[modbus] modbus_new_tcp FAILED"); return false; }

    // struct timeval tv = {1, 0};                // 响应超时 1s
    // modbus_set_response_timeout(ctx, &tv);     // 必须在 connect 前设置，每次 connect 自动应用

    if (modbus_connect(ctx) == -1) {
        CC::LogUpper::Error("[modbus] connect FAILED err={}", modbus_strerror(errno));
        modbus_free(ctx); ctx = NULL;
        return false;
    }
    SetupModbusKeepAlive(modbus_get_socket(ctx));   // 新 socket 必须重设 keepalive
    return true;
}

// 读写失败自动重连，最多重连 3 次（1 次原始调用 + 3 次重连重试）
static int ModbusRead(int addr, int nb, uint16_t *dest)
{
    if (is_stop.load()) return -1;
    int rc = -1;
    for (int retry = 0; retry <= 3 && rc == -1; ++retry) {
        if (retry > 0) {
            CC::LogUpper::Warn("[modbus] read FAILED, reconnect attempt {}/3", retry);
            if (!ReconnectModbus()) break;
        }
        rc = modbus_read_registers(ctx, addr, nb, dest);
    }
    if (rc == -1) CC::LogUpper::Error("[modbus] read FAILED err={}", modbus_strerror(errno));
    return rc;
}

static int ModbusWrite(int addr, int nb, const uint16_t *data)
{
    if (is_stop.load()) return -1;
    int rc = -1;
    for (int retry = 0; retry <= 3 && rc == -1; ++retry) {
        CC::LogUpper::Info("before modbus read count : {}, time :{}",retry, _get_time());
        if (retry > 0) {
            CC::LogUpper::Warn("[modbus] write FAILED, reconnect attempt {}/3", retry);
            if (!ReconnectModbus()) break;
        }
        rc = modbus_write_registers(ctx, addr, nb, data);
        CC::LogUpper::Info("modbus read finish, count : {}, time :{}",retry, _get_time());
        if (rc == -1) CC::LogUpper::Error("[modbus] write FAILED err={}", modbus_strerror(errno));
    }
    if (rc == -1) CC::LogUpper::Error("[modbus] write FAILED err={}", modbus_strerror(errno));
    return rc;
}

int OpenModbus(std::string ip,int port) {
    if (NULL!=ctx)
    {
        return 0;
    }
    g_modbus_ip = ip;
    g_modbus_port = port;
    // 连接失败重试 3 次，间隔 1s（每次重试内部自带 10s 连接超时预检测）
    for (int attempt = 1; attempt <= 3; ++attempt) {
        if (ReconnectModbus()) {
            is_stop.store(false);
            return 0;
        }
        CC::LogUpper::Warn("[modbus] OpenModbus attempt {}/3 FAILED", attempt);
        if (attempt < 3) std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    return -1;
}

static float ConvertToFloatUsingPointer(uint16_t low, uint16_t high) {
    // // 组合两个16位值为32位整数（小端序）
    // uint32_t combined = (static_cast<uint32_t>(high) << 16) | low;
    
    // // 通过指针重新解释类型（危险但高效）
    // return *reinterpret_cast<float*>(&combined);
    uint32_t combined = (static_cast<uint32_t>(high) << 16) | low;
    float value;
    
    // 安全地将整数位拷贝到 float 变量中
    std::memcpy(&value, &combined, sizeof(float));
    
    return value;
}

void ConvertFromFloatUsingPointer(float value, uint16_t &low, uint16_t &high) {
    // // 1. 获取 float 的原始二进制位
    // // 警告：违反严格别名规则 (Strict Aliasing Rule)，但在旧编译器或特定嵌入式环境下常用
    // uint32_t combined = *reinterpret_cast<uint32_t*>(&value);

    // // 2. 提取低 16 位
    // low = static_cast<uint16_t>(combined & 0xFFFF);

    // // 3. 提取高 16 位 (右移 16 位)
    // high = static_cast<uint16_t>(combined >> 16);

    uint32_t combined;
    // std::memcpy 是合法的“类型双关”方式
    // 现代编译器会将其优化为寄存器操作，没有函数调用开销
    std::memcpy(&combined, &value, sizeof(float));

    // 提取高低位 (假设小端序)
    low = static_cast<uint16_t>(combined & 0xFFFF);
    high = static_cast<uint16_t>(combined >> 16);
}


static void shortenSegments(std::vector<std::vector<double>> &ref_pos,double START_MOVE_DISTANCE=1.0,double END_MOVE_DISTANCE=1.0) {
    // 步长为2，每次处理一对点 (i 为起点, i+1 为终点)
    for (size_t i = 0; i + 1 < ref_pos.size(); i += 2) {
        // 获取起点和终点的引用
        std::vector<double>& start = ref_pos[i]; // 起点只读
        std::vector<double>& end = ref_pos[i+1];       // 终点需要修改

        // 确保数据维度正确 (3D)
        if (start.size() != 3 || end.size() != 3) {
            std::cerr << "Warning: Data at index " << i << " is not 3D." << std::endl;
            continue;
        }

        // 1. 计算向量 vec = end - start
        double dx = end[0] - start[0];
        double dy = end[1] - start[1];
        double dz = end[2] - start[2];

        // 2. 计算模长 (Length)
        double length = std::sqrt(dx * dx + dy * dy + dz * dz);

        // 3. 计算并移动
        // 防止除以零（如果起点和终点重合，则不处理）
        if (length > START_MOVE_DISTANCE+END_MOVE_DISTANCE) {
            // 计算缩放比例: 1mm / 当前长度
            double s_ratio = START_MOVE_DISTANCE / length;
            double e_ratio = END_MOVE_DISTANCE / length;
            // 如果线段长度小于 1mm，通常有两种处理方式：
            // A. 让终点越过起点（按数学公式会发生这种情况）
            // B. 让终点与起点重合（Clamp to start）
            // 这里采用标准向量减法。如果需要防止翻转，可以加上: if(length < 1.0) ratio = 1.0;

            // 更新终点坐标: End_new = End_old - (Vector * ratio)

            start[0] += dx * s_ratio;
            start[1] += dy * s_ratio;
            start[2] += dz * s_ratio;

            end[0] -= dx * e_ratio;
            end[1] -= dy * e_ratio;
            end[2] -= dz * e_ratio;
        }
    }
}

/*
uint8_t GetGrindTerminationSignal(const std::vector<std::vector<double>> &ref_pos,double gtc,std::atomic<int> &stop_state)
{
    int ret=3;
    if (NULL==ctx||is_stop.load()){return 3;}
    int count=0;
    if (ref_pos.size()<2 || ref_pos.size() % 2 != 0) 
    {
        return 3;
    }
    _save_vector_vector("./tmp/ref_pos.csv",ref_pos);
    std::vector<std::vector<double>> ref_pos_mod=ref_pos;
    shortenSegments(ref_pos_mod,5,8);
    _save_vector_vector("./tmp/ref_pos_mod.csv",ref_pos_mod);

    {
        uint16_t data[12]={0,0,0,0,0,0,0,0,0,0,0,0};
        
        // ConvertFromFloatUsingPointer(ref_pos_mod[0][0], data[0], data[1]);
        // ConvertFromFloatUsingPointer(ref_pos_mod[0][1], data[2], data[3]);
        // ConvertFromFloatUsingPointer(ref_pos_mod[0][2], data[4], data[5]);
        // ConvertFromFloatUsingPointer(ref_pos_mod[1][0], data[6], data[7]);
        // ConvertFromFloatUsingPointer(ref_pos_mod[1][1], data[8], data[9]);
        // ConvertFromFloatUsingPointer(ref_pos_mod[1][2], data[10], data[11]);
        
        int n=ref_pos_mod.size();
        ConvertFromFloatUsingPointer(ref_pos_mod[n-4][0], data[0], data[1]);
        ConvertFromFloatUsingPointer(ref_pos_mod[n-4][1], data[2], data[3]);
        ConvertFromFloatUsingPointer(ref_pos_mod[n-4][2], data[4], data[5]);
        ConvertFromFloatUsingPointer(ref_pos_mod[n-3][0], data[6], data[7]);
        ConvertFromFloatUsingPointer(ref_pos_mod[n-3][1], data[8], data[9]);
        ConvertFromFloatUsingPointer(ref_pos_mod[n-3][2], data[10], data[11]);


        if (ModbusWrite(144, 12, data) == -1) {
            return 3;
        }
    }
    

    double dis_max=std::numeric_limits<double>::max();
    std::vector<std::pair<Vec3, Vec3>> segments;
    std::vector<Vec3> plane_points;
    for (size_t i=0;i<ref_pos_mod.size();i=i+2)
    {
        segments.push_back({{ref_pos_mod[i][0], ref_pos_mod[i][1], ref_pos_mod[i][2]},{ref_pos_mod[i+1][0], ref_pos_mod[i+1][1], ref_pos_mod[i+1][2]} });
        plane_points.push_back({ref_pos_mod[i][0], ref_pos_mod[i][1], ref_pos_mod[i][2]});
        plane_points.push_back({ref_pos_mod[i+1][0], ref_pos_mod[i+1][1], ref_pos_mod[i+1][2]});
    }
    Plane P = fitPlane(plane_points);
    std::vector<Vec3> line_points;

    ////////////////
    nlohmann::ordered_json tmp_data;
    std::vector<std::vector<double>> tmp_data2;
    int tmp_count=0;
    ////////////////


    while (!is_stop.load()&&(0==stop_state.load()||2==stop_state.load()))
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        uint16_t flag=0;
        if (ModbusRead(168, 1, &flag) == -1) 
        {
            std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
            return 3;
        }
        line_points.clear();
        while ((0x0001&flag)&&!is_stop.load()&&(0==stop_state.load()||2==stop_state.load()))
        {
            auto start_time = std::chrono::steady_clock::now();
            uint16_t data[6]={0,0,0,0,0,0};

            if (ModbusRead(84, 6, data) == -1) {
                std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
                return 3;
            }
            double x=ConvertToFloatUsingPointer(data[0], data[1])*1000;
            double y=ConvertToFloatUsingPointer(data[2], data[3])*1000;
            double z=ConvertToFloatUsingPointer(data[4], data[5])*1000;
            line_points.push_back({x,y,z});
            if (ModbusRead(168, 1, &flag) == -1) 
            {
                std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
                return 3;
            }
            if (0==(0x0001&flag))
            {
                break;
            }
            auto elapsed = std::chrono::steady_clock::now() - start_time;
            auto sleep_time = std::chrono::milliseconds(20) - elapsed;
            if (sleep_time > std::chrono::milliseconds(0))
                std::this_thread::sleep_for(sleep_time);
            else
                std::this_thread::yield(); // 任务执行时间超出间隔，放弃时间片   
        }

        if (line_points.size()>0)
        {

            ////////////////////////////////////////
            std::vector<double> tmp;
            for (size_t i=0;i<line_points.size();i++)
            {
                tmp.push_back(line_points[i].x());
                tmp.push_back(line_points[i].y());
                tmp.push_back(line_points[i].z());
            }
            tmp_data[std::to_string(tmp_count++)]=tmp;//////////
            tmp_data2.push_back(tmp);
            ///////////////////////////////////////

            Line3D A = fitLinePCA(line_points);
            Line3D B = projectLineToPlane(A, P);

            double min_dist = std::numeric_limits<double>::max();
            int closest_idx = 0;
            for (size_t i = 0; i < segments.size(); ++i) 
            {
                double d = distanceLineToSegment(
                                B.point,
                                B.point + B.direction,
                                segments[i].first,
                                segments[i].second);
                if (d<1e-6)
                {
                    closest_idx = static_cast<int>(i);
                    break;
                }
                if (d < min_dist) {
                    min_dist = d;
                    closest_idx = static_cast<int>(i);
                }
            }

            //起点和终点写入寄存器
            uint16_t data[12]={0,0,0,0,0,0,0,0,0,0,0,0};
            
            // ConvertFromFloatUsingPointer(segments[closest_idx].first.x(), data[0], data[1]);
            // ConvertFromFloatUsingPointer(segments[closest_idx].first.y(), data[2], data[3]);
            // ConvertFromFloatUsingPointer(segments[closest_idx].first.z(), data[4], data[5]);
            // ConvertFromFloatUsingPointer(segments[closest_idx].second.x(), data[6], data[7]);
            // ConvertFromFloatUsingPointer(segments[closest_idx].second.y(), data[8], data[9]);
            // ConvertFromFloatUsingPointer(segments[closest_idx].second.z(), data[10], data[11]);
            // printf("start pos:%f,%f,%f\n",segments[closest_idx].first.x(),segments[closest_idx].first.y(),segments[closest_idx].first.z());
            // printf("start end:%f,%f,%f\n",segments[closest_idx].second.x(),segments[closest_idx].second.y(),segments[closest_idx].second.z());
            
            int n=ref_pos_mod.size();
            ConvertFromFloatUsingPointer(ref_pos_mod[n-4][0], data[0], data[1]);
            ConvertFromFloatUsingPointer(ref_pos_mod[n-4][1], data[2], data[3]);
            ConvertFromFloatUsingPointer(ref_pos_mod[n-4][2], data[4], data[5]);
            ConvertFromFloatUsingPointer(ref_pos_mod[n-3][0], data[6], data[7]);
            ConvertFromFloatUsingPointer(ref_pos_mod[n-3][1], data[8], data[9]);
            ConvertFromFloatUsingPointer(ref_pos_mod[n-3][2], data[10], data[11]);
            printf("start pos:%f,%f,%f\n",ref_pos_mod[n-4][0],ref_pos_mod[n-4][1],ref_pos_mod[n-4][2]);
            printf("start end:%f,%f,%f\n",ref_pos_mod[n-3][0],ref_pos_mod[n-3][1],ref_pos_mod[n-3][2]);
            
            if (ModbusWrite(144, 12, data) == -1) {
                return 3;
            }

            double dis=distanceLineToSegment(
                            B.point,
                            B.point + B.direction,
                            segments[segments.size()-1].first,
                            segments[segments.size()-1].second);
            if (dis<gtc)
            {
                ret=2;
                break;
            }
            if (dis<=dis_max)
            {
                dis_max=dis;
                count=0;
            }
            else
            {
                count++;
            }
            if (count>20)
            {
                ret=3;
                break;
            }
        }
    }

    /////////////////////////////////////
    if (!tmp_data.empty())
    {
        std::string tm=_get_time();
        std::string name="./tmp/GrindTmpData_"+tm+".json";
        std::ofstream outputFile(name);
        if (outputFile.is_open()) 
        {
                outputFile << tmp_data.dump(); // 缩进2个空格
                outputFile.close();
        }

        std::string name2="./tmp/GrindTmpData_"+tm+".csv";
        _save_vector_vector(name2,tmp_data2);

    }
    ////////////////////////////////
    return ret;
}
*/

double getDist(const std::vector<double>& p1, const std::vector<double>& p2) {
    double dx = p1[0] - p2[0];
    double dy = p1[1] - p2[1];
    double dz = p1[2] - p2[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

/**
 * @brief 查找第一个长度超过最后一条线段的线段，并计算两者平均距离
 * * @param ref_pos       [输入] 点集数组 (每两行为一条线段: 0-1, 2-3, ...)
 * @param out_target_p1 [输出] 找到的目标线段起点
 * @param out_target_p2 [输出] 找到的目标线段终点
 * @param out_base_p1   [输出] 基准线段(最后一条)起点
 * @param out_base_p2   [输出] 基准线段(最后一条)终点
 * @param out_avg_dist  [输出] 目标线段与基准线段的平均距离
 * @return true         如果找到了符合条件的线段
 * @return false        如果没找到，或者数据格式错误
 */
/*
bool findFirstLongerSegment(
    const std::vector<std::vector<double>>& ref_pos,
    std::vector<double>& out_target_p1,
    std::vector<double>& out_target_p2,
    std::vector<double>& out_base_p1,
    std::vector<double>& out_base_p2,
    double& out_dist // <--- 新增参数：平均距离
) {
    size_t n = ref_pos.size();

    // 1. 数据校验：至少需要 4 个点（2个组成目标，2个组成基准）
    if (n < 4 || n % 2 != 0) {
        std::cerr << "[Warning] Data size is invalid (size: " << n << ")" << std::endl;
        return false;
    }

    // 2. 提取基准线段（最后两个点）
    out_base_p1 = ref_pos[n - 2];
    out_base_p2 = ref_pos[n - 1];
    
    // 基准线方向向量 D = P2 - P1
    double dx = out_base_p2[0] - out_base_p1[0];
    double dy = out_base_p2[1] - out_base_p1[1];
    double dz = out_base_p2[2] - out_base_p1[2];
    double D_len_sq = dx*dx + dy*dy + dz*dz;

    if (D_len_sq < 1e-9) {
        std::cerr << "[Error] Baseline length is too short." << std::endl;
        return false;
    }

    double baselineLen = std::sqrt(D_len_sq);

    // 3. 遍历查找前面的线段
    for (size_t i = 0; i < n - 2; i += 2) {
        const auto& p1 = ref_pos[i];
        const auto& p2 = ref_pos[i + 1];
        double currentLen = getDist(p1, p2);

        // 判断长度是否满足要求（基准长度的 75%）
        if (currentLen > 0.001 * baselineLen) {
            
            // A. 填充输出点
            out_target_p1 = p1;
            out_target_p2 = p2;

            // B. 计算目标线段的中点 M
            double mx = (p1[0] + p2[0]) / 2.0;
            double my = (p1[1] + p2[1]) / 2.0;
            double mz = (p1[2] + p2[2]) / 2.0;

            // C. 计算向量 A = M - out_base_p1
            double ax = mx - out_base_p1[0];
            double ay = my - out_base_p1[1];
            double az = mz - out_base_p1[2];

            // D. 计算 A 在基准方向 D 上的投影比例 t
            // t = (A · D) / |D|^2
            double t = (ax * dx + ay * dy + az * dz) / D_len_sq;

            // E. 计算投影点 P_proj 在直线上的坐标
            double proj_x = out_base_p1[0] + t * dx;
            double proj_y = out_base_p1[1] + t * dy;
            double proj_z = out_base_p1[2] + t * dz;

            // F. 最终距离 = 中点 M 到投影点 P_proj 的距离
            out_dist = std::sqrt(std::pow(mx - proj_x, 2) +
                                 std::pow(my - proj_y, 2) +
                                 std::pow(mz - proj_z, 2));

            return true; 
        }
    }

    return false; // 未找到符合长度条件的线段
}
*/
bool findFirstLongerSegment(
    const std::vector<std::vector<double>>& ref_pos,
    std::vector<double>& out_target_p1,
    std::vector<double>& out_target_p2,
    std::vector<double>& out_base_p1,
    std::vector<double>& out_base_p2,
    double& out_dist // <--- 新增参数：平均距离
) {
    size_t n = ref_pos.size();

    // 1. 数据校验：至少需要 4 个点（2个组成目标，2个组成基准）
    if (n < 4 || n % 2 != 0) {
        std::cerr << "[Warning] Data size is invalid (size: " << n << ")" << std::endl;
        return false;
    }

    // 2. 提取基准线段（最后两个点）
    out_base_p1 = ref_pos[n - 2];
    out_base_p2 = ref_pos[n - 1];
    
    // 基准线方向向量 D = P2 - P1
    double dx = out_base_p2[0] - out_base_p1[0];
    double dy = out_base_p2[1] - out_base_p1[1];
    double dz = out_base_p2[2] - out_base_p1[2];
    double D_len_sq = dx*dx + dy*dy + dz*dz;

    if (D_len_sq < 1e-9) {
        std::cerr << "[Error] Baseline length is too short." << std::endl;
        return false;
    }

    //double baselineLen = std::sqrt(D_len_sq);

    size_t num_candidates = (n - 2) / 2;
    std::vector<double> lengths(num_candidates);
    double sum_len = 0.0;
    for (size_t i = 0; i < num_candidates; ++i) {
        lengths[i] = getDist(ref_pos[i * 2], ref_pos[i * 2 + 1]);
        sum_len += lengths[i];
    }
    double raw_avg_len = sum_len / num_candidates;

    size_t count=0;
    sum_len = 0.0;
    for (size_t i = 0; i < num_candidates; ++i) {
        lengths[i] = getDist(ref_pos[i * 2], ref_pos[i * 2 + 1]);
        if (lengths[i]>0.75*raw_avg_len)
        {
            sum_len += lengths[i];
            count++;
        }
    }
    raw_avg_len = sum_len / count;


    // 3. 遍历查找前面的线段
    for (size_t i = 0; i < n - 2; i += 2) {
        const auto& p1 = ref_pos[i];
        const auto& p2 = ref_pos[i + 1];
        double currentLen = getDist(p1, p2);

        // 判断长度是否满足要求（基准长度的 95%）
        if (currentLen > 0.95 * raw_avg_len) {
            
            // A. 填充输出点
            out_target_p1 = p1;
            out_target_p2 = p2;
            break;
        }
    }

    //遍历查找前面的线段
    for (size_t i = 0; i < n - 2; i += 2) {
        const auto& p1 = ref_pos[i];
        const auto& p2 = ref_pos[i + 1];
        double currentLen = getDist(p1, p2);

        // 判断长度是否满足要求（基准长度的 95%）
        if (currentLen > 0.5 * raw_avg_len) {

            // B. 计算目标线段的中点 M
            double mx = (p1[0] + p2[0]) / 2.0;
            double my = (p1[1] + p2[1]) / 2.0;
            double mz = (p1[2] + p2[2]) / 2.0;

            // C. 计算向量 A = M - out_base_p1
            double ax = mx - out_base_p1[0];
            double ay = my - out_base_p1[1];
            double az = mz - out_base_p1[2];

            // D. 计算 A 在基准方向 D 上的投影比例 t
            // t = (A · D) / |D|^2
            double t = (ax * dx + ay * dy + az * dz) / D_len_sq;

            // E. 计算投影点 P_proj 在直线上的坐标
            double proj_x = out_base_p1[0] + t * dx;
            double proj_y = out_base_p1[1] + t * dy;
            double proj_z = out_base_p1[2] + t * dz;

            // F. 最终距离 = 中点 M 到投影点 P_proj 的距离
            out_dist = std::sqrt(std::pow(mx - proj_x, 2) +
                                 std::pow(my - proj_y, 2) +
                                 std::pow(mz - proj_z, 2));

            return true; 
        }
    }


    return false; // 未找到符合长度条件的线段
}




/*
uint8_t GetGrindTerminationSignal(const std::vector<std::vector<double>> &ref_pos,double gtc,std::atomic<int> &stop_state)
{
    if (NULL==ctx||is_stop.load()){return 3;}
    if (ref_pos.size()<2 || ref_pos.size() % 2 != 0) 
    {
        return 3;
    }
    _save_vector_vector("./tmp/ref_pos.csv",ref_pos);
    std::vector<std::vector<double>> ref_pos_mod=ref_pos;
    shortenSegments(ref_pos_mod,2);
    
    std::vector<double> out_target_p1;
    std::vector<double> out_target_p2;
    std::vector<double> out_base_p1;
    std::vector<double> out_base_p2;
    double out_avg_dist;
    bool ret=findFirstLongerSegment(ref_pos_mod,out_target_p1,out_target_p2,out_base_p1,out_base_p2,out_avg_dist);
    if (!ret)
    {
        return 3;
    }

    ref_pos_mod.clear();
    ref_pos_mod.push_back(out_target_p1);
    ref_pos_mod.push_back(out_target_p2);
    ref_pos_mod.push_back(out_base_p1);
    ref_pos_mod.push_back(out_base_p2);
    _save_vector_vector("./tmp/ref_pos_mod.csv",ref_pos_mod);

    {
        uint16_t data[26];
        memset(data,0,sizeof(data));
        ConvertFromFloatUsingPointer(out_target_p1[0], data[0], data[1]);
        ConvertFromFloatUsingPointer(out_target_p1[1], data[2], data[3]);
        ConvertFromFloatUsingPointer(out_target_p1[2], data[4], data[5]);
        ConvertFromFloatUsingPointer(out_target_p2[0], data[6], data[7]);
        ConvertFromFloatUsingPointer(out_target_p2[1], data[8], data[9]);
        ConvertFromFloatUsingPointer(out_target_p2[2], data[10], data[11]);

        ConvertFromFloatUsingPointer(out_base_p1[0], data[12], data[13]);
        ConvertFromFloatUsingPointer(out_base_p1[1], data[14], data[15]);
        ConvertFromFloatUsingPointer(out_base_p1[2], data[16], data[17]);
        ConvertFromFloatUsingPointer(out_base_p2[0], data[18], data[19]);
        ConvertFromFloatUsingPointer(out_base_p2[1], data[20], data[21]);
        ConvertFromFloatUsingPointer(out_base_p2[2], data[22], data[23]);

        ConvertFromFloatUsingPointer(out_avg_dist, data[24], data[25]);

        if (modbus_write_registers(ctx, 144, 26, data) == -1) {
            return 3;
        }
    }

    ////////////////
    nlohmann::ordered_json tmp_data;
    std::vector<std::vector<double>> tmp_data2;
    int tmp_count=0;
    ////////////////
    std::vector<Vec3> line_points;

    while (!is_stop.load()&&(0==stop_state.load()||2==stop_state.load()))
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        uint16_t flag=0;
        if (ModbusRead(168, 1, &flag) == -1) 
        {
            std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
            return 3;
        }
        line_points.clear();
        while ((0x0001&flag)&&!is_stop.load()&&(0==stop_state.load()||2==stop_state.load()))
        {
            auto start_time = std::chrono::steady_clock::now();
            uint16_t data[6]={0,0,0,0,0,0};

            if (ModbusRead(84, 6, data) == -1) {
                std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
                return 3;
            }
            double x=ConvertToFloatUsingPointer(data[0], data[1])*1000;
            double y=ConvertToFloatUsingPointer(data[2], data[3])*1000;
            double z=ConvertToFloatUsingPointer(data[4], data[5])*1000;
            line_points.push_back({x,y,z});
            if (ModbusRead(168, 1, &flag) == -1) 
            {
                std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
                return 3;
            }
            if (0==(0x0001&flag))
            {
                break;
            }
            auto elapsed = std::chrono::steady_clock::now() - start_time;
            auto sleep_time = std::chrono::milliseconds(20) - elapsed;
            if (sleep_time > std::chrono::milliseconds(0))
                std::this_thread::sleep_for(sleep_time);
            else
                std::this_thread::yield(); // 任务执行时间超出间隔，放弃时间片   
        }

        if (line_points.size()>0)
        {

            ////////////////////////////////////////
            std::vector<double> tmp;
            for (size_t i=0;i<line_points.size();i++)
            {
                tmp.push_back(line_points[i].x());
                tmp.push_back(line_points[i].y());
                tmp.push_back(line_points[i].z());
            }
            tmp_data[std::to_string(tmp_count++)]=tmp;//////////
            tmp_data2.push_back(tmp);
            ///////////////////////////////////////
            break;
        }
    }

    /////////////////////////////////////
    if (!tmp_data.empty())
    {
        std::string tm=_get_time();
        std::string name="./tmp/GrindTmpData_"+tm+".json";
        std::ofstream outputFile(name);
        if (outputFile.is_open()) 
        {
                outputFile << tmp_data.dump(); // 缩进2个空格
                outputFile.close();
        }

        std::string name2="./tmp/GrindTmpData_"+tm+".csv";
        _save_vector_vector(name2,tmp_data2);

    }

    return 2;
}
*/

uint8_t GetGrindTerminationSignal(const std::vector<std::vector<double>> &ref_pos,
    double gtc,int32_t type,
    std::vector<double> offset,
    int posn,
    std::atomic<int> &stop_state,
    plc::PLC* p_plc, 
    bool non_line_points)
{
    //if(non_line_points) return 3;
    if (NULL==ctx||is_stop.load()){return 3;}
    double out_avg_dist=0;
    if(!non_line_points)
    {
        if (ref_pos.size()<2 || ref_pos.size() % 2 != 0) 
        {
            return 3;
        }

        // if (ref_pos.size()/2<=(size_t)posn)
        // {
        //     return 3;
        // }

        _save_vector_vector("./tmp/ref_pos.csv",ref_pos);
        std::vector<std::vector<double>> ref_pos_mod=ref_pos;
        if (offset.size()!=2)
        {
            shortenSegments(ref_pos_mod,0,0);
        }
        else
        {
            shortenSegments(ref_pos_mod,offset[0],offset[1]);
        }
        
        std::vector<double> out_target_p1;
        std::vector<double> out_target_p2;
        std::vector<double> out_base_p1;
        std::vector<double> out_base_p2;
        bool ret=findFirstLongerSegment(ref_pos_mod,out_target_p1,out_target_p2,out_base_p1,out_base_p2,out_avg_dist);
        if (!ret)
        {
            return 3;
        }
        std::vector<std::vector<double>> ref_pos_mod2;
        ref_pos_mod2.clear();
        ref_pos_mod2.push_back(out_target_p1);
        ref_pos_mod2.push_back(out_target_p2);
        ref_pos_mod2.push_back(out_base_p1);
        ref_pos_mod2.push_back(out_base_p2);
        _save_vector_vector("./tmp/ref_pos_mod.csv",ref_pos_mod2);

        {
            uint16_t data[12];
            memset(data,0,sizeof(data));
            int n=ref_pos_mod.size();
            /*
            ConvertFromFloatUsingPointer(ref_pos_mod[n-2-2*posn][0], data[0], data[1]);
            ConvertFromFloatUsingPointer(ref_pos_mod[n-2-2*posn][1], data[2], data[3]);
            ConvertFromFloatUsingPointer(ref_pos_mod[n-2-2*posn][2], data[4], data[5]);
            ConvertFromFloatUsingPointer(ref_pos_mod[n-1-2*posn][0], data[6], data[7]);
            ConvertFromFloatUsingPointer(ref_pos_mod[n-1-2*posn][1], data[8], data[9]);
            ConvertFromFloatUsingPointer(ref_pos_mod[n-1-2*posn][2], data[10], data[11]);
            */
            ConvertFromFloatUsingPointer(out_target_p1[0], data[0], data[1]);
            ConvertFromFloatUsingPointer(out_target_p1[1], data[2], data[3]);
            ConvertFromFloatUsingPointer(out_target_p1[2], data[4], data[5]);
            ConvertFromFloatUsingPointer(out_target_p2[0], data[6], data[7]);
            ConvertFromFloatUsingPointer(out_target_p2[1], data[8], data[9]);
            ConvertFromFloatUsingPointer(out_target_p2[2], data[10], data[11]);

            if (ModbusWrite(144, 12, data) == -1) {
                //std::cerr << "Write failed: " << modbus_strerror(errno) << "\n";
                return 3;
            }
        }

    }
    int count=0;
    ////////////////
    nlohmann::ordered_json tmp_data;
    std::vector<std::vector<double>> tmp_data2;
    int tmp_count=0;
    ////////////////
    std::vector<Vec3> line_points;

    while (!is_stop.load()&&(0==stop_state.load()||2==stop_state.load()))
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        uint16_t flag=0;
        
        //CC::LogUpper::Info("modbus start read 168, tm is {}",_get_time());
        if (ModbusRead(168, 1, &flag) == -1)
        {
            //std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
            return 3;
        }
        //CC::LogUpper::Info("modbus start read 168 finish, tm is {}",_get_time());
        if(non_line_points && p_plc != nullptr && p_plc->ReadFlexivState() == 0) break;
        line_points.clear();
        while ((0x0001&flag)&&!is_stop.load()&&(0==stop_state.load()||2==stop_state.load()))
        {
            auto start_time = std::chrono::steady_clock::now();
            uint16_t data[6]={0,0,0,0,0,0};

            if (ModbusRead(84, 6, data) == -1) {
                //std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
                return 3;
            }
            double x=ConvertToFloatUsingPointer(data[0], data[1])*1000;
            double y=ConvertToFloatUsingPointer(data[2], data[3])*1000;
            double z=ConvertToFloatUsingPointer(data[4], data[5])*1000;
            line_points.push_back({x,y,z});
            if (ModbusRead(168, 1, &flag) == -1) 
            {
                //std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
                return 3;
            }
            if (0==(0x0001&flag))
            {
                break;
            }
            auto elapsed = std::chrono::steady_clock::now() - start_time;
            auto sleep_time = std::chrono::milliseconds(20) - elapsed;
            if (sleep_time > std::chrono::milliseconds(0))
                std::this_thread::sleep_for(sleep_time);
            else
                std::this_thread::yield(); // 任务执行时间超出间隔，放弃时间片   
        }

        if (line_points.size()>0)
        {

            ////////////////////////////////////////
            std::vector<double> tmp;
            for (size_t i=0;i<line_points.size();i++)
            {
                tmp.push_back(line_points[i].x());
                tmp.push_back(line_points[i].y());
                tmp.push_back(line_points[i].z());
            }
            tmp_data[std::to_string(tmp_count++)]=tmp;//////////
            tmp_data2.push_back(tmp);
            ///////////////////////////////////////
            count++;
            std::string dir = std::string("./depend/"+std::to_string(type)+"/tmp/");
            // std::string line_points_dir = dir + _get_time() + "/";
            // std::filesystem::path p = line_points_dir;
            // std::filesystem::create_directories(p);
            // std::string line_points_file_name = line_points_dir + std::to_string(count)+".csv";
            std::string line_points_file_name = dir + std::to_string(count)+".csv";
            _save_vector(line_points_file_name, tmp);
            if (count>1)
            {
                double dis=run_command("python3 ./depend/"+std::to_string(type)+"/Terminatio"+std::to_string(type)+".py ./depend/"+std::to_string(type)+"/tmp/1.csv ./depend/"+std::to_string(type)+"/tmp/"+ std::to_string(count)+".csv");
                if(!non_line_points)
                {
                    CC::LogUpper::Debug("实际打磨去除量:{},目标打磨去除量:{} + {}\n",dis,out_avg_dist,gtc);
                    if (dis>(out_avg_dist-gtc))
                    {
                        break;
                    }
                }else {
                    CC::LogUpper::Debug("实际打磨去除量： {}", dis);
                }
                
            }
        }
    }

    /////////////////////////////////////
    if (!tmp_data.empty())
    {
        std::string tm=_get_time();
        std::string name="./tmp/GrindTmpData_"+tm+".json";
        std::ofstream outputFile(name);
        if (outputFile.is_open()) 
        {
                outputFile << tmp_data.dump(); // 缩进2个空格
                outputFile.close();
        }

        std::string name2="./tmp/GrindTmpData_"+tm+".csv";
        _save_vector_vector(name2,tmp_data2);

    }

    return 2;
}

// id=17 内盘冒口激光纠偏·分段递进往复打磨终止判定。
// 数据契约以 grind_workflow.html 为准：读取 srlink 阶段落盘的 grind_plan.json，
// 按 4 组点对逐段下发，Terminatio 算实际去除量，达到 target-固定值 即终止。
// 策略层(GrindStrategy)签名与调用处保持不变。

// grind_plan.json 内存结构
struct GrindPlan17 {
    std::vector<double> distances;
    std::vector<int>    x;
    std::vector<int>    y;
    double              target = 0.0;
};

// 读取 srlink 落盘的完整计划
static bool loadGrindPlan17(const std::string& path, GrindPlan17& out) {
    try {
        std::ifstream f(path);
        if (!f.is_open()) return false;
        nlohmann::json j;
        f >> j;
        out.distances = j.at("distances").get<std::vector<double>>();
        out.x         = j.at("x").get<std::vector<int>>();
        out.y         = j.at("y").get<std::vector<int>>();
        out.target    = j.at("target").get<double>();
    } catch (const std::exception& e) {
        std::cerr << "load grind plan error: " << e.what() << "\n";
        return false;
    }
    return true;
}

// 下发一组点对(P1/P2)到 Modbus 144(12 寄存器)，返回 0 成功、-1 失败
static int writeGrindPointPair(const std::vector<double>& p1,
                               const std::vector<double>& p2) {
    uint16_t data[12];
    memset(data, 0, sizeof(data));
    ConvertFromFloatUsingPointer((float)p1[0], data[0], data[1]);
    ConvertFromFloatUsingPointer((float)p1[1], data[2], data[3]);
    ConvertFromFloatUsingPointer((float)p1[2], data[4], data[5]);
    ConvertFromFloatUsingPointer((float)p2[0], data[6], data[7]);
    ConvertFromFloatUsingPointer((float)p2[1], data[8], data[9]);
    ConvertFromFloatUsingPointer((float)p2[2], data[10], data[11]);
    return ModbusWrite(144, 12, data);
}

// 固定目标修正值(mm)，对应 grind_workflow.html 步骤④：实际目标 = target - 该值
static constexpr double GRIND17_TARGET_FIXED = 0.1;

uint8_t GetGrindTerminationSignal17(
    const std::vector<std::vector<double>> &ref_pos,
    double gtc, int32_t type,
    std::vector<double> offset,
    int posn, std::atomic<int> &stop_state,
    plc::PLC* p_plc,
    bool non_line_points)
{
    // 新分段流程不使用老的容差/位置参数，保留签名以兼容策略层；offset 补偿在下方按默认方式加回
    (void)gtc; (void)posn;
    if (NULL==ctx || is_stop.load()) { return 3; }
    if (ref_pos.size()<2 || ref_pos.size()%2 != 0) { return 3; }

    GrindPlan17 plan;
    if (!loadGrindPlan17("./depend/17/tmp/grind_plan.json", plan)) {
        std::cerr << "grind_plan.json 读取失败\n";
        return 3;
    }
    size_t pair_count = ref_pos.size()/2;                 // 点对组数(4)
    CC::LogUpper::Info("offset is x{} y{}" ,offset[0], offset[1]);
    double effective_target = plan.target - GRIND17_TARGET_FIXED;

    _save_vector_vector("./tmp/ref_pos.csv", ref_pos);

    // 与默认 GetGrindTerminationSignal 完全一致的 offset 补偿：复制后按 offset 缩短每对点
    std::vector<std::vector<double>> ref_pos_mod = ref_pos;
    if (offset.size() != 2) {
        shortenSegments(ref_pos_mod, 0, 0);
    } else {
        shortenSegments(ref_pos_mod, offset[0], offset[1]);
    }

    nlohmann::ordered_json tmp_data;
    std::vector<std::vector<double>> tmp_data2;
    int tmp_count = 0;
    int count = 0;
    size_t seg = 0;

    // 初始下发第 1 组点对（使用 offset 补偿后的点）
    CC::LogUpper::Info("origin point : start_x = {} y = {} z{} end x = {} y = {} z={}",
        ref_pos[0][0],ref_pos[0][1],ref_pos[0][2],
        ref_pos[1][0],ref_pos[1][1],ref_pos[1][2]);
    if (writeGrindPointPair(ref_pos_mod[0], ref_pos_mod[1]) == -1) { return 3; }
    CC::LogUpper::Info("after calibration point : start_x = {} y = {} z{} end x = {} y = {} z={}",
        ref_pos_mod[0][0],ref_pos_mod[0][1],ref_pos_mod[0][2],
        ref_pos_mod[1][0],ref_pos_mod[1][1],ref_pos_mod[1][2]);
    std::vector<Vec3> line_points;
    while (!is_stop.load() && (0==stop_state.load()||2==stop_state.load()))
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        uint16_t flag = 0;
        if (ModbusRead(168, 1, &flag) == -1) { return 3; }
        if(non_line_points && p_plc != nullptr && p_plc->ReadFlexivState() == 0) break;
        line_points.clear();
        while ((0x0001&flag) && !is_stop.load() &&
               (0==stop_state.load()||2==stop_state.load()))
        {
            auto start_time = std::chrono::steady_clock::now();
            uint16_t data[6] = {0,0,0,0,0,0};
            if (ModbusRead(84, 6, data) == -1) { return 3; }
            double x = ConvertToFloatUsingPointer(data[0], data[1])*1000;
            double y = ConvertToFloatUsingPointer(data[2], data[3])*1000;
            double z = ConvertToFloatUsingPointer(data[4], data[5])*1000;
            line_points.push_back({x,y,z});
            if (ModbusRead(168, 1, &flag) == -1) { return 3; }
            if (0==(0x0001&flag)) { break; }
            auto elapsed = std::chrono::steady_clock::now() - start_time;
            auto sleep_time = std::chrono::milliseconds(20) - elapsed;
            if (sleep_time > std::chrono::milliseconds(0))
                std::this_thread::sleep_for(sleep_time);
            else
                std::this_thread::yield();
        }

        if (line_points.size()>0)
        {
            std::vector<double> tmp;
            for (size_t i=0;i<line_points.size();i++) {
                tmp.push_back(line_points[i].x());
                tmp.push_back(line_points[i].y());
                tmp.push_back(line_points[i].z());
            }
            tmp_data[std::to_string(tmp_count++)] = tmp;
            tmp_data2.push_back(tmp);

            count++;
            // 基准帧(第1帧)固定存 tmp/1.csv，后续帧存 tmp/<count>.csv
            std::filesystem::create_directories("./depend/17/tmp");
            std::string frame_file = "./depend/17/tmp/" + std::to_string(count) + ".csv";
            _save_vector(frame_file, tmp);

            if (count>1)
            {
                double signed_dis = run_command("python3 ./depend/"+std::to_string(type)+
                    "/Terminatio"+std::to_string(type)+".py ./depend/17/tmp/1.csv "+frame_file);
                // Terminatio 输出负值(向内磨)，取绝对值为正的实际去除量
                double removal = std::abs(signed_dis);
                double next_thr = (seg+1<plan.distances.size()) ? plan.distances[seg+1]
                                                                : effective_target;
                CC::LogUpper::Debug("实际打磨去除量:{},实际目标:{},当前段:{},下段切换阈值:{}",
                    removal, effective_target, seg+1, next_thr);

                // 判断1：达到实际目标 → 完成跳出（加 1e-9 容差，规避 target-固定值 的浮点表示误差）
                if (removal + 1e-9 >= effective_target) { break; }
                // 判断2(错位/跳级)：连续推进到 removal 实际落入的分段，支持一帧跨多组，
                // 直接下发与当前去除量匹配的特定点对（老逻辑只 seg++ 前进一组，会滞后）
                size_t old_seg = seg;
                while (seg+1 < pair_count &&
                       seg+1 < plan.distances.size() &&
                       removal > plan.distances[seg+1]) {
                    seg++;
                }
                CC::LogUpper::Info("origin point : start_x = {} y = {} z{} end x = {} y = {} z={}",
                    ref_pos[2*seg][0],ref_pos[2*seg][1],ref_pos[2*seg][2],
                    ref_pos[2*seg + 1][0],ref_pos[2*seg + 1][1],ref_pos[2*seg + 1][2]);
                if (seg != old_seg) {
                    if (writeGrindPointPair(ref_pos_mod[2*seg], ref_pos_mod[2*seg+1]) == -1) {
                        return 3;
                    }
                    CC::LogUpper::Debug("跳级切换到第 {} 组点对(原第 {} 组)", seg+1, old_seg+1);
                }
                CC::LogUpper::Info("after calibration point : start_x = {} y = {} z{} end x = {} y = {} z={}",
                    ref_pos_mod[2*seg][0],ref_pos_mod[2*seg][1],ref_pos_mod[2*seg][2],
                    ref_pos_mod[2*seg + 1][0],ref_pos_mod[2*seg + 1][1],ref_pos_mod[2*seg + 1][2]);
            }
        }
    }

    if (!tmp_data.empty()) {
        std::string tm = _get_time();
        std::string name = "./tmp/GrindTmpData_"+tm+".json";
        std::ofstream outputFile(name);
        if (outputFile.is_open()) {
            outputFile << tmp_data.dump();
            outputFile.close();
        }
        std::string name2 = "./tmp/GrindTmpData_"+tm+".csv";
        _save_vector_vector(name2, tmp_data2);
    }
    return 2;
}



//ctc:0~100
uint8_t GetCutTerminationSignal(double ctc,std::atomic<int> &stop_state)
{
    if (NULL==ctx||is_stop.load()){return -1;}
    bool dflag=false;

    //////////////////
    nlohmann::ordered_json tmp_data;
    std::vector<double> tmp;
    tmp.clear();
    std::vector<std::vector<double>> tmp_data2;
    //////////////////

    while (!is_stop.load()&&(0==stop_state.load()||2==stop_state.load()))
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        uint16_t flag=0;
        if (ModbusRead(168, 1, &flag) == -1) 
        {
            //std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
            return 3;
        }

        while ((0x0001&flag)&&!is_stop.load()&&(0==stop_state.load()||2==stop_state.load()))
        {
            auto start_time = std::chrono::steady_clock::now();

            uint16_t data[6]={0,0,0,0,0,0};
            // if (modbus_read_registers(ctx, 108, 2, data) == -1) {
            //     std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
            //     return 3;
            // }
            // double x=ConvertToFloatUsingPointer(data[0], data[1]);
            // data[0]=0;data[1]=0;
            // if (modbus_read_registers(ctx, 110, 2, data) == -1) {
            //     std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
            //     return 3;
            // }
            // double y=ConvertToFloatUsingPointer(data[0], data[1]);
            // data[0]=0;data[1]=0;
            // if (modbus_read_registers(ctx, 112, 2, data) == -1) {
            //     std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
            //     return 3;
            // }
            // double z=ConvertToFloatUsingPointer(data[0], data[1]);

            if (ModbusRead(108, 6, data) == -1) {
                CC::LogUpper::Error("[modbus] read FAILED err={}", modbus_strerror(errno));
                return 3;
            }else {
                CC::LogUpper::Debug("[modbus] read");
            }
            double x=ConvertToFloatUsingPointer(data[0], data[1]);
            double y=ConvertToFloatUsingPointer(data[2], data[3]);
            double z=ConvertToFloatUsingPointer(data[4], data[5]);

            //判断是否存在向下阶跃
            dflag=true;
            tmp.push_back(sqrt(x*x+y*y+z*z));////////
            tmp_data2.push_back(tmp);
            if (ModbusRead(168, 1, &flag) == -1) 
            {
                //std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
                CC::LogUpper::Error("[modbus] read FAILED err={}", modbus_strerror(errno));
                return 3;
            }
            // if (0==(0x0001&flag)&&dflag)
            // {
            //     break;
            // }
            auto elapsed = std::chrono::steady_clock::now() - start_time;
            auto sleep_time = std::chrono::milliseconds(20) - elapsed;
            if (sleep_time > std::chrono::milliseconds(0))
                std::this_thread::sleep_for(sleep_time);
            else
                std::this_thread::yield(); // 任务执行时间超出间隔，放弃时间片    
        }
        if (dflag)
        {
            break;
        }
    }


    /////////////////////////////////////
    if (!tmp_data.empty())
    {
        std::string tm=_get_time();
        std::string name="./tmp/CutTmpData_"+tm+".json";
        tmp_data["1"]=tmp;
        std::ofstream outputFile(name);
        if (outputFile.is_open())
        {
            outputFile << tmp_data.dump(); // 缩进2个空格
            outputFile.close();
        }

        std::string name2="./tmp/CutTmpData_"+tm+".csv";
        _save_vector_vector(name2,tmp_data2);

    }
    ////////////////////////////////

    return 2;
}


std::tuple<int, double> GetGridWear()
{
    if (NULL==ctx||is_stop.load()){return std::make_tuple(-1, 0);}
    uint16_t data[2]={0,0};
    if (ModbusRead(324, 2, data) == -1) {
        std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
        return std::make_tuple(-1, 0);
    }
    return std::make_tuple(0,ConvertToFloatUsingPointer(data[0], data[1]));
}

std::tuple<int, double> GetCutWear()
{
    if (NULL==ctx||is_stop.load()){return std::make_tuple(-1, 0);}
    uint16_t data[2]={0,0};
    if (ModbusRead(326, 2, data) == -1) {
        std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
        return std::make_tuple(-1, 0);
    }
    return std::make_tuple(0,ConvertToFloatUsingPointer(data[0], data[1]));
}

int TestModbus()
{
    if (NULL==ctx||is_stop.load()){return -1;}
    int count=0;
    while (!is_stop.load())
    {
        count++;
        if (count>200) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        auto start_time = std::chrono::steady_clock::now();
        uint16_t flag=0;
        if (ModbusRead(168, 1, &flag) == -1) 
        {
            std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
            return -1;
        }
        printf("flexiv===>168(1):%u, ",0x0001&flag);
        uint16_t data[6]={0,0,0,0,0,0};
        if (ModbusRead(84, 6, data) == -1) {
            std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
            return -1;
        }
        double px=ConvertToFloatUsingPointer(data[0], data[1]);
        printf("84(2):%f, ",px);
        // data[0]=0;data[1]=0;
        // if (modbus_read_registers(ctx, 86, 2, data) == -1) {
        //     std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
        //     return -1;
        // }
        double py=ConvertToFloatUsingPointer(data[2], data[3]);
        printf("86(2):%f, ",py);
        // data[0]=0;data[1]=0;
        // if (modbus_read_registers(ctx, 88, 2, data) == -1) {
        //     std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
        //     return -1;
        // }
        double pz=ConvertToFloatUsingPointer(data[4], data[5]);
        printf("88(2):%f, ",pz);

        printf("84-88:%f, ",sqrt(px*px+py*py+pz*pz));

        auto elapsed1 = std::chrono::steady_clock::now() - start_time;


        data[0]=0;data[1]=0;data[2]=0;data[3]=0;data[4]=0;data[5]=0;
        if (ModbusRead(108, 6, data) == -1) {
            std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
            return -1;
        }
        double x=ConvertToFloatUsingPointer(data[0], data[1]);
        printf("108(2):%f, ",x);

        // data[0]=0;data[1]=0;
        // if (modbus_read_registers(ctx, 110, 2, data) == -1) {
        //     std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
        //     return -1;
        // }
        double y=ConvertToFloatUsingPointer(data[2], data[3]);
        printf("110(2):%f, ",y);

        // data[0]=0;data[1]=0;
        // if (modbus_read_registers(ctx, 112, 2, data) == -1) {
        //     std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
        //     return -1;
        // }
        double z=ConvertToFloatUsingPointer(data[4], data[5]);
        printf("112(2):%f, ",z);

        printf("108-112:%f, ",sqrt(x*x+y*y+z*z));

        data[0]=0;data[1]=0;
        if (ModbusRead(324, 2, data) == -1) {
            std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
            return -1;
        }
        printf("324(2):%f, ",ConvertToFloatUsingPointer(data[0], data[1]));

        data[0]=0;data[1]=0;
        if (ModbusRead(326, 2, data) == -1) {
            std::cerr << "Read failed: " << modbus_strerror(errno) << "\n";
            return -1;
        }
        printf("326(2):%f\n",ConvertToFloatUsingPointer(data[0], data[1]));
        auto elapsed = std::chrono::steady_clock::now() - start_time;
        auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
        auto ms1=std::chrono::duration_cast<std::chrono::milliseconds>(elapsed1).count();
        printf("all time:%ld ms; pos time:%ld ms\n",ms,ms1);

    }
    return 0;
}

void CloseModbus()
{
    if (NULL!=ctx && !is_stop.load())
    {
        // 关闭连接
        is_stop.store(true);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        modbus_close(ctx);
        modbus_free(ctx);
        ctx=NULL;
    }
}