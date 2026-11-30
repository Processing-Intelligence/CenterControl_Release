
#include "PLC.h"
#include "cc_log_upper.h"

namespace plc{

#define RDB_NUMBER 1
#define WDB_NUMBER 2
// 智采平台点表所在 DB 块（地址定义在 PLC 博途工程内，本程序只按相同地址只读访问）
#define COLLECT_DB_NUMBER 24

namespace {
// 重连节流间隔：故障态下最多每 5 秒尝试一次 ConnectTo
constexpr auto kReconnectInterval = std::chrono::seconds(5);

// 主机字节序自动检测：
// 优先使用编译器内置宏（编译期确定，零运行时开销），未知编译器时用内存探针兜底。
bool DetectHostLittleEndian()
{
#if defined(__BYTE_ORDER__)
    return __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__;
#elif defined(_WIN32)
    // Windows 目前支持的 CPU 均为小端
    return true;
#else
    const uint16_t probe = 0x0001u;
    uint8_t first_byte = 0;
    std::memcpy(&first_byte, &probe, 1);
    return first_byte == 0x01u;
#endif
}

// S7 网线序固定为大端（高字节在前）。以下 BE 系列按字节显式拼装/解析，
// 结果只取决于字节流，与主机 CPU 端序无关，在小端、大端机器上都得到同一数值。
int16_t DecodeInt16BE(const uint8_t* p)
{
    return static_cast<int16_t>(
        (static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]));
}

void EncodeInt16BE(int16_t value, uint8_t* p)
{
    const uint16_t u = static_cast<uint16_t>(value);
    p[0] = static_cast<uint8_t>((u >> 8) & 0xFF);
    p[1] = static_cast<uint8_t>(u & 0xFF);
}

void EncodeInt32BE(int32_t value, uint8_t* p)
{
    const uint32_t u = static_cast<uint32_t>(value);
    p[0] = static_cast<uint8_t>((u >> 24) & 0xFF);
    p[1] = static_cast<uint8_t>((u >> 16) & 0xFF);
    p[2] = static_cast<uint8_t>((u >> 8) & 0xFF);
    p[3] = static_cast<uint8_t>(u & 0xFF);
}

// Raw 系列直接按主机本地内存序解释。memcpy 的行为本身由 CPU 端序决定，
// 因此该路径也无需应用代码判断端序，会自动跟随当前机器。
int16_t DecodeInt16Raw(const uint8_t* p)
{
    int16_t value = 0;
    std::memcpy(&value, p, sizeof(value));
    return value;
}

void EncodeInt16Raw(int16_t value, uint8_t* p)
{
    std::memcpy(p, &value, sizeof(value));
}

void EncodeInt32Raw(int32_t value, uint8_t* p)
{
    std::memcpy(p, &value, sizeof(value));
}

// IEEE754 单精度 REAL（S7 大端）：先按字节拼出主机序 uint32，再按位重解释为 float
float DecodeRealBE(const uint8_t* p)
{
    const uint32_t u =
        (static_cast<uint32_t>(p[0]) << 24) |
        (static_cast<uint32_t>(p[1]) << 16) |
        (static_cast<uint32_t>(p[2]) << 8) |
        static_cast<uint32_t>(p[3]);
    float value = 0.0f;
    std::memcpy(&value, &u, sizeof(value));
    return value;
}

// 透传模式：缓冲区已与主机本地序一致，直接重解释
float DecodeRealRaw(const uint8_t* p)
{
    float value = 0.0f;
    std::memcpy(&value, p, sizeof(value));
    return value;
}
}  // namespace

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

PLC::PLC()
    : error(false),
      _rack(0),
      _slot(1),
      _pre_swapped_mode(false),
      _last_reconnect_tp()
{
}

PLC::~PLC()
{
    std::lock_guard<std::mutex> lk(mtx);
    _plc.Disconnect();
}

bool PLC::IsHostLittleEndian()
{
    return DetectHostLittleEndian();
}

bool PLC::_reconnectLocked()
{
    if (_ip.empty())
    {
        error.store(true);
        return false;
    }
    // 先断开并清理可能处于半开状态的旧连接，再重新建立连接，忽略 Disconnect 的返回值
    _plc.Disconnect();
    if (0 == _plc.ConnectTo(_ip.c_str(), _rack, _slot))
    {
        error.store(false);
        _last_reconnect_tp = std::chrono::steady_clock::now();
        CC::LogUpper::Info("PLC reconnect ok: ip={}, host_little_endian={}, pre_swapped_mode={}",
                      _ip, IsHostLittleEndian(), _pre_swapped_mode.load());
        return true;
    }
    error.store(true);
    _last_reconnect_tp = std::chrono::steady_clock::now();
    return false;
}

bool PLC::_ensureConnectedLocked()
{
    if (!error.load())
    {
        return true;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now - _last_reconnect_tp < kReconnectInterval)
    {
        return false;
    }
    return _reconnectLocked();
}

bool PLC::Open(std::string ip, int rack, int slot)
{
    std::lock_guard<std::mutex> lk(mtx);
    _ip = std::move(ip);
    _rack = rack;
    _slot = slot;
    _last_reconnect_tp = std::chrono::steady_clock::time_point{};
    if (0 == _plc.ConnectTo(_ip.c_str(), _rack, _slot))
    {
        error.store(false);
        // 启动即打印端序与解析模式，现场可直接在日志中核对数值解释方式
        CC::LogUpper::Info("PLC connect ok: ip={}, rack={}, slot={}, host_little_endian={}, pre_swapped_mode={}",
                      _ip, _rack, _slot, IsHostLittleEndian(), _pre_swapped_mode.load());
        return true;
    }
    error.store(true);
    _last_reconnect_tp = std::chrono::steady_clock::now();
    return false;
}

void PLC::Close()
{
    std::lock_guard<std::mutex> lk(mtx);
    _plc.Disconnect();
    error.store(true);
}

bool PLC::IsError()
{
    return error.load();
}

void PLC::SetPreSwappedMode(bool enabled)
{
    _pre_swapped_mode.store(enabled);
}

bool PLC::Reconnect()
{
    std::lock_guard<std::mutex> lk(mtx);
    _last_reconnect_tp = std::chrono::steady_clock::time_point{};
    return _reconnectLocked();
}

uint8_t PLC::ReadFunctionState()
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return 0;}
    uint8_t value = 0xFF;
    if (0 != _plc.DBRead(RDB_NUMBER, 0, 1, (void*)&value))
    {
        error.store(true);
    }
    return value;
}

uint8_t PLC::ReadAuboState()
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return 0;}
    uint8_t value = 0xFF;
    if (0 != _plc.DBRead(RDB_NUMBER, 1, 1, (void*)&value))
    {
        error.store(true);
    }
    return value;
}

uint8_t PLC::ReadRotaryState()
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return 0;}
    uint8_t value = 0xFF;
    if (0 != _plc.DBRead(RDB_NUMBER, 2, 1, (void*)&value))
    {
        error.store(true);
    }
    CC::LogUpper::Debug("READ ROTARY STATE ,value is {}",value);
    return value;
}

uint8_t PLC::ReadWorkState()
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return 0;}
    uint8_t value = 0xFF;
    if (0 != _plc.DBRead(RDB_NUMBER, 3, 1, (void*)&value))
    {
        error.store(true);
    }
    return value;
}

uint8_t PLC::ReadFlexivState()
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return 0;}
    uint8_t value = 0xFF;
    if (0 != _plc.DBRead(RDB_NUMBER, 4, 1, (void*)&value))
    {
        error.store(true);
    }
    return value;
}

uint8_t PLC::ReadErrorState()
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return 0;}
    uint8_t value = 0xFF;
    if (0 != _plc.DBRead(RDB_NUMBER, 5, 1, (void*)&value))
    {
        error.store(true);
    }
    return value;
}

uint8_t PLC::ReadToolPosState()
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return 0;}
    uint8_t value = 0xFF;
    if (0 != _plc.DBRead(RDB_NUMBER, 6, 1, (void*)&value))
    {
        error.store(true);
    }
    return value;
}

int PLC::ReadMotorParams(std::map<std::string, double> &params)
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return -1;}

    // 电机参数连续分布在 DB1 偏移 8~21，一次整块读取（14 字节），再本地切片解析
    uint8_t buffer[14];
    if (0 != _plc.DBRead(RDB_NUMBER, 8, sizeof(buffer), (void*)buffer))
    {
        error.store(true);
        return -1;
    }

    // 默认走 BE：显式按 S7 大端解析，与主机端序无关；
    // 仅当现场确认 PLC 侧已预交换时，才用 Raw 按主机本地序解释（memcpy 自动适配端序）
    const bool pre_swapped = _pre_swapped_mode.load();
    auto decode = [pre_swapped](const uint8_t* p) -> int16_t {
        return pre_swapped ? DecodeInt16Raw(p) : DecodeInt16BE(p);
    };

    // DB1.8：电源电压，PLC 中存储值为实际值的 10 倍
    const int16_t voltage = decode(buffer + 0);
    params["motor_voltage"] = static_cast<double>(voltage) / 10.0;
    // DB1.10：实时电流，PLC 中存储值为实际值的 100 倍
    const int16_t current = decode(buffer + 2);
    params["motor_current"] = static_cast<double>(current) / 100.0;
    // DB1.16：速度/精度系数标志，=1 系数取 1，否则取 0.1
    const int16_t flag = decode(buffer + 8);
    const double is_true_speed = static_cast<int>(flag) == 1 ? 1.0 : 0.1;
    // DB1.12：实时 PWM 值，存储值为实际值的 10 倍
    const int16_t pwm = decode(buffer + 4);
    params["motor_pwm"] = static_cast<double>(pwm) / 10.0;
    // DB1.14：换相精度
    const int16_t accuracy = decode(buffer + 6);
    params["motor_accuracy"] = static_cast<double>(accuracy) * is_true_speed;
    // DB1.18：电机转速，直接为 rpm 整数值，无需换算
    const int16_t speed = decode(buffer + 10);
    params["motor_speed"] = static_cast<double>(speed);
    // DB1.20：电机温度，存储值为实际值的 10 倍
    const int16_t temperature = decode(buffer + 12);
    params["motor_temperature"] = static_cast<double>(temperature) / 10.0;
    return 0;
}

int PLC::ReadProcessData(std::map<std::string, double> &params)
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return -1;}

    const bool pre_swapped = _pre_swapped_mode.load();
    // auto decode_i16 = [pre_swapped](const uint8_t* p) -> int16_t {
    //     return pre_swapped ? DecodeInt16Raw(p) : DecodeInt16BE(p);
    // };
    // auto decode_real = [pre_swapped](const uint8_t* p) -> float {
    //     return pre_swapped ? DecodeRealRaw(p) : DecodeRealBE(p);
    // };
    auto decode_i16 = [&](const uint8_t* p)->int16_t {
        return DecodeInt16BE(p);
    };
    auto decode_real = [&](const uint8_t* p) -> int16_t{
        return DecodeRealBE(p);
    };   
    // 块1：DB24 偏移 2 起读 10 字节，覆盖电源电压(2)、实时电流(4)、电机转速(10)
    // 地址与智采平台 PLC 配置页完全一致；标度沿用 DB1 ReadMotorParams 的既有约定
    uint8_t motor_buf[10];
    if (0 != _plc.DBRead(COLLECT_DB_NUMBER, 2, sizeof(motor_buf), (void*)motor_buf))
    {
        error.store(true);
        return -1;
    }
    const int16_t voltage = decode_i16(motor_buf + 0);  // DB24.2
    const int16_t current = decode_i16(motor_buf + 2);  // DB24.4
    const int16_t speed   = decode_i16(motor_buf + 8);  // DB24.10
    params["motor_voltage"] = static_cast<double>(voltage) / 10.0;
    params["motor_current"] = static_cast<double>(current) / 100.0;
    params["motor_speed"]   = static_cast<double>(speed);

    // 块2：DB24 偏移 16 起读 8 字节，打磨力(16) 与切割力(20) 两个连续 REAL。
    // 采集管理器按当前会话类型选用其一写入 process_force 列。
    uint8_t force_buf[8];
    if (0 != _plc.DBRead(COLLECT_DB_NUMBER, 16, sizeof(force_buf), (void*)force_buf))
    {
        error.store(true);
        return -1;
    }
    params["grinding_force"] = static_cast<double>(decode_real(force_buf + 0)); // DB24.16
    params["cutting_force"]  = static_cast<double>(decode_real(force_buf + 4)); // DB24.20

    // 块3：DB24 偏移 88 起读 24 字节，6 个连续 REAL：
    // 机器人点位 Robot-X/Y/Z(88/92/96)，姿态角 Robot-Rx/Ry/Rz(100/104/108)。
    uint8_t pose_buf[24];
    if (0 != _plc.DBRead(COLLECT_DB_NUMBER, 88, sizeof(pose_buf), (void*)pose_buf))
    {
        error.store(true);
        return -1;
    }
    params["pos_x"]  = static_cast<double>(decode_real(pose_buf + 0));  // DB24.88
    params["pos_y"]  = static_cast<double>(decode_real(pose_buf + 4));  // DB24.92
    params["pos_z"]  = static_cast<double>(decode_real(pose_buf + 8));  // DB24.96
    params["pos_rx"] = static_cast<double>(decode_real(pose_buf + 12)); // DB24.100
    params["pos_ry"] = static_cast<double>(decode_real(pose_buf + 16)); // DB24.104
    params["pos_rz"] = static_cast<double>(decode_real(pose_buf + 20)); // DB24.108
    return 0;
}

void PLC::WriteFunction(uint8_t value)
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return;}
    if (0 != _plc.DBWrite(WDB_NUMBER, 0, 1, &value))
    {
        error.store(true);
    }
}

void PLC::WriteAuboTpos(uint8_t value)
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return;}
    if (0 != _plc.DBWrite(WDB_NUMBER, 1, 1, &value))
    {
        error.store(true);
    }
}

void PLC::WriteRotaryTpos(int32_t value)
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return;}
    uint8_t buffer[4];
    if (_pre_swapped_mode.load())
    {
        EncodeInt32Raw(value, buffer);
    }
    else
    {
        EncodeInt32BE(value, buffer);
    }
    if (0 != _plc.DBWrite(WDB_NUMBER, 2, sizeof(buffer), buffer))
    {
        error.store(true);
    }
}

void PLC::WriteRotaryTrig(uint8_t value)
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return;}
    if (0 != _plc.DBWrite(WDB_NUMBER, 6, 1, &value))
    {
        error.store(true);
    }
}

void PLC::WriteProgramNum(uint8_t value)
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return;}
    if (0 != _plc.DBWrite(WDB_NUMBER, 7, 1, &value))
    {
        error.store(true);
    }
}

void PLC::WriteFlexivTrig(uint8_t value)
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return;}
    if (0 != _plc.DBWrite(WDB_NUMBER, 8, 1, &value))
    {
        error.store(true);
    }
}

void PLC::WriteProgramPos(uint8_t value)
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return;}
    if (0 != _plc.DBWrite(WDB_NUMBER, 9, 1, &value))
    {
        error.store(true);
    }
}

void PLC::WriteWorkTrig(uint8_t value)
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return;}
    if (0 != _plc.DBWrite(WDB_NUMBER, 10, 1, &value))
    {
        error.store(true);
    }
}

void PLC::WriteError(uint8_t value)
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return;}
    if (0 != _plc.DBWrite(WDB_NUMBER, 11, 1, &value))
    {
        error.store(true);
    }
}

void PLC::WriteMotorPWM(int16_t value)
{
    std::lock_guard<std::mutex> lk(mtx);
    if (!_ensureConnectedLocked()) {return;}
    uint8_t buffer[2];
    if (_pre_swapped_mode.load())
    {
        EncodeInt16Raw(value, buffer);
    }
    else
    {
        EncodeInt16BE(value, buffer);
    }
    if (0 != _plc.DBWrite(WDB_NUMBER, 12, sizeof(buffer), buffer))
    {
        error.store(true);
    }
}
}
