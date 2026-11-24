/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */

/**
 * @file
 * @brief Standard event types shared by control and UI (OOP layer).
 *
 * Design:
 *   - Every event derives from the abstract base class `Event`, which carries
 *     common metadata (timestamp, source) and a small polymorphic interface
 *     (topic() / typeName() / category() / dump()).
 *   - Each concrete event struct keeps its payload fields public (value type,
 *     passed by const reference through EventBus), and exposes its default
 *     topic / category as static constexpr constants.
 *   - The EventBus itself remains template-based (subscribe<T> / publish<T>)
 *     and dispatches by typeid(T); the base class does not participate in
 *     dispatch, it only gives events a uniform OOP face.
 *
 * Topic naming: dotted namespace, e.g. "device.online", "process.6.state".
 * A subscriber on "device.*" receives every device-domain event.
 */

#ifndef __WOLIF_COMMON_EVENT_EVENTS_H__
#define __WOLIF_COMMON_EVENT_EVENTS_H__

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace WOLIF {
namespace event {

// ============================================================================
// Abstract base class
// ============================================================================

/**
 * @brief Base class for all bus events.
 *
 * Provides common metadata and a polymorphic introspection interface.
 * Concrete events derive from this and fill in topic() / typeName() / category().
 */
class Event {
public:
    virtual ~Event() = default;

    // ---- Common metadata (auto-populated at construction) ----
    // NOTE: timestamp_ms is a MONOTONIC steady-clock reading, not a wall-clock
    // epoch. Use it for interval/jitter measurement; persist a separate
    // system_clock epoch value for file naming and cross-host time alignment.
    int64_t timestamp_ms = now_ms();   ///< Steady-clock ms since an arbitrary origin.
    std::string source;                 ///< Originating module (e.g. "PLC", "scheduler").

    // ---- Polymorphic interface ----
    /// @brief Default topic this event is published on.
    virtual const char* topic() const = 0;
    /// @brief Human-readable event class name (for logging / debugging).
    virtual const char* typeName() const = 0;
    /// @brief Domain category: "device" / "process" / "recipe" / "sys" / "ui".
    virtual const char* category() const = 0;

    /// @brief One-line debug dump. Default implementation prints type + timestamp.
    virtual std::string dump() const {
        return std::string(typeName()) + " @ " + std::to_string(timestamp_ms) + "ms";
    }

    /// @return Monotonic steady-clock milliseconds (NOT a Unix epoch; the
    ///         origin is implementation-defined, typically boot time).
    static int64_t now_ms() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

protected:
    Event() = default;
    // Value semantics: allow copying concrete events (EventBus copies them).
    Event(const Event&) = default;
    Event(Event&&) = default;
    Event& operator=(const Event&) = default;
    Event& operator=(Event&&) = default;
};

// ============================================================================
// Device domain: device.*
// ============================================================================

/**
 * @brief Published when a device connection comes up.
 */
struct DeviceOnlineEvent : public Event {
    static constexpr const char* kTopic    = "device.online";
    static constexpr const char* kCategory = "device";

    std::string device;   ///< Device name (PLC / flexiv / srlink / camera / ...).
    std::string ip;       ///< Connection address.

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "DeviceOnlineEvent"; }
    const char* category() const override { return kCategory; }
};

/**
 * @brief Published when a device connection drops (drives OnDeviceLost).
 */
struct DeviceOfflineEvent : public Event {
    static constexpr const char* kTopic    = "device.offline";
    static constexpr const char* kCategory = "device";

    std::string device;
    std::string reason;   ///< e.g. "timeout", "manual close".

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "DeviceOfflineEvent"; }
    const char* category() const override { return kCategory; }
};

/**
 * @brief Generic device state transition.
 */
struct DeviceStateEvent : public Event {
    static constexpr const char* kTopic    = "device.state";
    static constexpr const char* kCategory = "device";

    std::string device;
    std::string state;    ///< online / offline / running / stopped / error.
    std::string detail;   ///< Extra info (error code, current value, ...).

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "DeviceStateEvent"; }
    const char* category() const override { return kCategory; }
};

/**
 * @brief Published by the camera driver for every grabbed frame.
 *
 * The payload lives in a shared buffer, so the EventBus copy is only a cheap
 * refcount bump: no disk IO and no frame re-copy on the publish path. The UI
 * subscribes on "vision.frame", writes the frame into its model cache and
 * repaints - "device grabs -> UI model cache -> view refresh" happens fully
 * in-process.
 *
 * Topic: "vision.frame" (also matched by a "device.*" subscription).
 */
struct CameraFrameEvent : public Event {
    static constexpr const char* kTopic    = "vision.frame";
    static constexpr const char* kCategory = "device";

    std::string device;                     ///< "vision"
    uint64_t seq = 0;                       ///< frame sequence number
    uint32_t width = 0;                     ///< image width (px)
    uint32_t height = 0;                    ///< image height (px)
    uint32_t pixel_type = 0;                ///< MvGvspPixelType (0 = synthetic stub)
    uint32_t stride = 0;                    ///< bytes per row (0 = packed rows)
    std::shared_ptr<const std::vector<uint8_t>> data;  ///< raw frame bytes (in-memory)

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "CameraFrameEvent"; }
    const char* category() const override { return kCategory; }
};

// ============================================================================
// Vision / object detection domain: vision.*
// ============================================================================

/**
 * @brief Published by the object detection service for every processed frame.
 *
 * Carries the detected boxes in original image coordinates (same space
 * as CameraFrameEvent.width/height). UI subscribes and overlays rectangles
 * on top of the live camera preview.
 *
 * Topic: "vision.detected"
 */
struct DetectionEvent : public Event {
    static constexpr const char* kTopic    = "vision.detected";
    static constexpr const char* kCategory = "vision";

    struct Box {
        float x = 0.f;      ///< left corner (px, original image space)
        float y = 0.f;      ///< top corner
        float w = 0.f;      ///< width
        float h = 0.f;      ///< height
        float score = 0.f;  ///< detection confidence 0..1
    };

    uint64_t frame_seq = 0;             ///< which CameraFrameEvent this result belongs to
    uint32_t image_width = 0;           ///< original frame width
    uint32_t image_height = 0;          ///< original frame height
    std::vector<Box> boxes;             ///< detected boxes (empty = none)
    float inference_ms = 0.f;           ///< inference time for diagnostics

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "DetectionEvent"; }
    const char* category() const override { return kCategory; }
};

// ============================================================================
// Process domain: process.*
// ============================================================================

/**
 * @brief Published when a process unit changes state.
 *
 * Topic form: "process.<unit_id>.state". Subscribe "process.*" for all units.
 */
struct ProcessStateEvent : public Event {
    static constexpr const char* kTopic    = "process.state";
    static constexpr const char* kCategory = "process";

    std::string unit;     ///< Unit name (grind / cut / rotate / tool change / ...).
    int32_t state = 0;    ///< Maps to process::UnitState (IDLE=0, RUNNING=1, ...).
    int32_t data = 0;     ///< Payload: node error code, program number, ...

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "ProcessStateEvent"; }
    const char* category() const override { return kCategory; }
};

/**
 * @brief Published when a process node changes state.
 *
 * Topic form: "process.<unit_id>.node.<node_index>.state".
 */
struct NodeStateEvent : public Event {
    static constexpr const char* kCategory = "process";

    std::string unit;        ///< Unit name (grind / cut / ...).
    std::string node;        ///< Node human-readable name.
    int32_t node_index = 0;  ///< Zero-based index inside the unit.
    int32_t state = 0;       ///< Maps to process::NodeState (IDLE=0, RUNNING=1, SUCCESS=2, FAILED=3, TIMEOUT=4, SKIPPED=5).
    int32_t error_code = 0;  ///< Node's return code on failure.

    // Note: topic is parameterized ("process.<unit>.node.<idx>.state"),
    // so kTopic is not a single constant; publishers pass the full topic.
    const char* topic() const override    { return "process.*.node.*.state"; }
    const char* typeName() const override { return "NodeStateEvent"; }
    const char* category() const override { return kCategory; }
};

/**
 * @brief Published when a whole process flow finishes (success or failure).
 *
 * Topic: "process.all.finished". Subscribers (e.g. ProductionRecordManager)
 * use this to append a MES record and notify the UI to refresh the table.
 */
struct ProcessFinishedEvent : public Event {
    static constexpr const char* kTopic    = "process.all.finished";
    static constexpr const char* kCategory = "process";

    bool success = false;              ///< Overall result of the flow.
    std::string process_name;          ///< e.g. "完整工艺流程（9 步）".
    std::string part_no;               ///< Workpiece / part number.
    std::string operator_name;         ///< Operator name.
    std::vector<std::string> sequence; ///< Human-readable step names executed.
    int32_t total_duration_sec = 0;   ///< Wall-clock duration of the flow.
    std::string error_code;            ///< Error code when failed.
    std::string error_msg;             ///< Human-readable error message.

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "ProcessFinishedEvent"; }
    const char* category() const override { return kCategory; }
};

// ============================================================================
// Safety / tooling domain
// ============================================================================

/**
 * @brief Emergency stop activation / reset.
 *
 * Any unit may subscribe and react immediately on estop.state.
 */
struct EstopEvent : public Event {
    static constexpr const char* kTopic    = "estop.state";
    static constexpr const char* kCategory = "safety";

    bool active = false;        ///< true = estop triggered, false = reset.
    std::string source;         ///< estop_button / plc / hmi.

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "EstopEvent"; }
    const char* category() const override { return kCategory; }
};

struct PauseEvent : public Event {
    static constexpr const char* kTopic    = "process.pause";
    static constexpr const char* kCategory = "process";

    bool paused = false;        ///< true = pause, false = resume.

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "PauseEvent"; }
    const char* category() const override { return kCategory; }
};

/**
 * @brief Published after tool change unit finishes.
 * RecipeManager subscribes and updates tool magazine transactionally.
 */
struct ToolChangeEvent : public Event {
    static constexpr const char* kTopic    = "process.tool_change.changed";
    static constexpr const char* kCategory = "process";

    uint8_t tool_pos = 0;      ///< new tool position after change
    bool success = false;       ///< true if change succeeded
    std::string unit_name = "tool_change";

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "ToolChangeEvent"; }
    const char* category() const override { return kCategory; }
};

// ============================================================================
// Method registration domain
// ============================================================================

/**
 * @brief Published when a driver registers a method.
 * UI subscribes and builds the device method tree dynamically.
 */
struct MethodRegisteredEvent : public Event {
    static constexpr const char* kTopic    = "device.method.registered";
    static constexpr const char* kCategory = "device";

    std::string device;         ///< device domain: "plc", "flexiv", "vision"
    std::string method;         ///< method meta name: "read.function_state", "write.xxx"
    std::string access;         ///< "read" or "write"

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "MethodRegisteredEvent"; }
    const char* category() const override { return kCategory; }
};

/**
 * @brief UI sends this when it's ready to receive method list.
 * Backend responds by re-sending all registered methods via MethodRegisteredEvent.
 */
struct RequestMethodsEvent : public Event {
    static constexpr const char* kTopic    = "device.method.request";
    static constexpr const char* kCategory = "device";

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "RequestMethodsEvent"; }
    const char* category() const override { return kCategory; }
};

// ============================================================================
// Recipe domain: recipe.*
// ============================================================================

/**
 * @brief Published after RecipeManager commits a new recipe version.
 */
struct RecipeCommittedEvent : public Event {
    static constexpr const char* kTopic    = "recipe.committed";
    static constexpr const char* kCategory = "recipe";

    std::string name;
    int32_t version = 0;

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "RecipeCommittedEvent"; }
    const char* category() const override { return kCategory; }
};

/**
 * @brief Published when a recipe file is loaded from disk.
 */
struct RecipeLoadedEvent : public Event {
    static constexpr const char* kTopic    = "recipe.loaded";
    static constexpr const char* kCategory = "recipe";

    std::string file;       ///< Path that was loaded.
    uint64_t version = 0;   ///< Recipe version after load.

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "RecipeLoadedEvent"; }
    const char* category() const override { return kCategory; }
};

// ============================================================================
// SRLink profile domain: srlink.profile.*
// ============================================================================

/**
 * @brief Published right after the line-scan driver reads a raw profile.
 *
 * The heightdata payload is a shared immutable vector (COW-friendly): it holds
 * EVERY column value as read, including SrOnlineCamera::InvalidData (是什么存
 * 什么，不剔除). Subscribers can draw the raw contour; the material layer
 * (ProfileMaterial) subscribes to this event and owns the persistence pipeline
 * from session open onwards (see Recipe/ProfileMaterial.h).
 *
 * NOTE: seq is intentionally NOT set here - the profile sequence number is
 * allocated by the material layer when it opens the transaction.
 *
 * Topic: "srlink.profile.read" (also matched by a "device.*" subscription).
 */
struct SrlProfileReadEvent : public Event {
    static constexpr const char* kTopic    = "srlink.profile.read";
    static constexpr const char* kCategory = "device";

    std::string device = "srlink";                  ///< line-scan controller
    uint32_t width = 0;                             ///< number of columns (X points)
    double x_pitch = 0.0;                           ///< spacing per column, mm (每行间距)
    std::shared_ptr<const std::vector<int>> heightdata;  ///< raw heights, InvalidData kept
    std::shared_ptr<const std::vector<double>> xdata;    ///< per-column X mm (centered)

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "SrlProfileReadEvent"; }
    const char* category() const override { return kCategory; }
};

/**
 * @brief Published after the profile transaction is committed (CSV persisted).
 *
 * The heightdata here is the same shared immutable buffer that went into the
 * COW snapshot (ProfileMaterial::GetSnapshot()), so subscribers get a stable
 * view without copying.
 *
 * Topic: "srlink.profile.committed"
 */
struct SrlProfileCommittedEvent : public Event {
    static constexpr const char* kTopic    = "srlink.profile.committed";
    static constexpr const char* kCategory = "recipe";   // 版控域：物料版本提交

    uint64_t version = 0;                   ///< material version after commit
    uint64_t seq = 0;                       ///< profile sequence number
    uint32_t width = 0;                     ///< number of columns
    double x_pitch = 0.0;                   ///< spacing per column, mm
    std::string csv_file;                   ///< persisted height CSV path
    std::string xdata_file;                 ///< persisted X-coordinate CSV path
    std::shared_ptr<const std::vector<int>> heightdata;  ///< committed heights (COW)
    std::shared_ptr<const std::vector<double>> xdata;    ///< per-column X mm (centered)

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "SrlProfileCommittedEvent"; }
    const char* category() const override { return kCategory; }
};

/**
 * @brief Published when the material layer fails to persist a read profile.
 *
 * The data itself is fine (the driver already returned it); only the CSV
 * persistence (or transaction commit) failed. UI can show "数据已采集但落盘
 * 失败" without blocking the driver, which never sees the material layer.
 *
 * Topic: "srlink.profile.persist_failed"
 */
struct SrlProfilePersistFailedEvent : public Event {
    static constexpr const char* kTopic    = "srlink.profile.persist_failed";
    static constexpr const char* kCategory = "recipe";   // 版控域：物料持久化失败

    uint32_t width = 0;                     ///< number of columns
    double x_pitch = 0.0;                   ///< spacing per column, mm
    std::string csv_file;                   ///< target CSV path that failed
    int error_code = 0;                     ///< persist return code (<0)

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "SrlProfilePersistFailedEvent"; }
    const char* category() const override { return kCategory; }
};

// ============================================================================
// System domain: sys.*
// ============================================================================

/**
 * @brief Cross-thread log record.
 */
struct SysLogEvent : public Event {
    static constexpr const char* kTopic    = "sys.log";
    static constexpr const char* kCategory = "sys";

    std::string level;    ///< info / warn / error.
    std::string source;   ///< Module name (PLC / flexiv / tool magazine / ...).
    std::string message;

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "SysLogEvent"; }
    const char* category() const override { return kCategory; }
};

/**
 * @brief Motor telemetry data (voltage, current, rpm, temperature).
 * Published periodically by heartbeat, subscribed by DeviceModel.
 */
struct MotorTelemetryEvent : public Event {
    static constexpr const char* kTopic    = "motor.telemetry";
    static constexpr const char* kCategory = "sys";

    double voltage = 0.0;
    double current = 0.0;
    double rpm = 0.0;
    double temp = 0.0;

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "MotorTelemetryEvent"; }
    const char* category() const override { return kCategory; }
};

// ============================================================================
// UI command domain: ui.cmd
// ============================================================================

/**
 * @brief UI interaction event emitted by the View through the Controller.
 */
struct UiCmdEvent : public Event {
    static constexpr const char* kTopic    = "ui.cmd";
    static constexpr const char* kCategory = "ui";

    std::string cmd;   ///< start / pause / resume / stop / role / tool_in / tool_out /
                       ///< tool_allin / tool_sel / flow_save / flow_move / flow_del /
                       ///< flow_sel / traj_sel / pwm / log_level / nav.
    std::string data;  ///< Parameters (role name / tool slot / step index / trajectory / ...).

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "UiCmdEvent"; }
    const char* category() const override { return kCategory; }
};

// ============================================================================
// Device command domain: srlink.req / srlink.resp / flexiv.req / flexiv.resp
//
// UI 不直接查询 MethodRegistry；操作测试页把请求发布到事件总线，设备驱动
// 订阅请求、调用自身注册的方法、再把结果以响应事件发回。UI 订阅响应更新
// 界面，前后端只通过话题与事件类型耦合（与 config.read/snapshot 同一约定）。
// ============================================================================

/// UI 向 SRLink 驱动发起的设备操作请求。
struct SrlRequestEvent : public Event {
    static constexpr const char* kTopic    = "srlink.req";
    static constexpr const char* kCategory = "device";

    std::string action;         ///< open / start / stop / close / status /
                                ///< measure（srlink.get.link）/
                                ///< single（srlink.get.single）/
                                ///< switch_program / probe_program
    std::string ip;             ///< 控制器 IP（空 = 驱动按配置/默认解析）
    double map_coeff = 0.0;     ///< 测量标定系数（measure/single）
    double map_coeff_init = 0.0;
    int program = 0;            ///< 配方号（switch_program，0-63）
    int device_id = 0;          ///< 在线操作 deviceId
    int timeout_ms = 2000;      ///< open 超时

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "SrlRequestEvent"; }
    const char* category() const override { return kCategory; }
};

/// SRLink 驱动执行完请求后发布的结果（message 携带设备域语义文案）。
struct SrlResponseEvent : public Event {
    static constexpr const char* kTopic    = "srlink.resp";
    static constexpr const char* kCategory = "device";

    std::string action;         ///< 对应 SrlRequestEvent::action
    bool ok = false;            ///< rc == 0
    int rc = 0;                 ///< 驱动返回码（0=成功；-982 相机不在线 / -983 批处理模式冲突 / -987 连接已存在）
    std::string message;        ///< 人类可读结果（含设备语义提示）
    int pos = 0;                ///< measure：测量位置
    int count = 0;              ///< measure/single：数据点数
    int program_no = -1;        ///< switch_program / probe_program：当前配方号（-1=未知）
    bool online = false;        ///< status：相机是否在线

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "SrlResponseEvent"; }
    const char* category() const override { return kCategory; }
};

/// UI 向 Flexiv 驱动发起的设备操作请求。
struct FlexivRequestEvent : public Event {
    static constexpr const char* kTopic    = "flexiv.req";
    static constexpr const char* kCategory = "device";

    std::string action;         ///< open / close / move / read
    std::string ip;             ///< 机器人 IP
    int port = 502;             ///< Modbus 端口
    std::vector<double> p1;     ///< move：目标点 1 (x,y,z) mm
    std::vector<double> p2;     ///< move：目标点 2 (x,y,z) mm

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "FlexivRequestEvent"; }
    const char* category() const override { return kCategory; }
};

/// Flexiv 驱动执行完请求后发布的结果。
struct FlexivResponseEvent : public Event {
    static constexpr const char* kTopic    = "flexiv.resp";
    static constexpr const char* kCategory = "device";

    std::string action;         ///< 对应 FlexivRequestEvent::action
    bool ok = false;            ///< rc == 0
    int rc = 0;                 ///< 驱动返回码（-1=未连接 -2=参数错 -3=写寄存器失败）
    std::string message;        ///< 人类可读结果
    std::vector<double> pos;    ///< read：当前末端位置 (x,y,z) mm

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "FlexivResponseEvent"; }
    const char* category() const override { return kCategory; }
};

// ============================================================================
// Config domain: config.*
// ============================================================================

/// UI asks backend to send the current config snapshot.
struct ConfigReadEvent : public Event {
    static constexpr const char* kTopic    = "config.read";
    static constexpr const char* kCategory = "config";
    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "ConfigReadEvent"; }
    const char* category() const override { return kCategory; }
};

/// Backend pushes the current config as a flat JSON object (key: string value).
struct ConfigSnapshotEvent : public Event {
    static constexpr const char* kTopic    = "config.snapshot";
    static constexpr const char* kCategory = "config";
    std::string json;   ///< Flat JSON: {"plc.ip":"192.168.0.10","plc.port":102,...}
    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "ConfigSnapshotEvent"; }
    const char* category() const override { return kCategory; }
};

/// UI submits edited config. Backend validates, UpdateConfig() + Save().
struct ConfigSaveEvent : public Event {
    static constexpr const char* kTopic    = "config.save";
    static constexpr const char* kCategory = "config";
    std::string json;
    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "ConfigSaveEvent"; }
    const char* category() const override { return kCategory; }
};

/// Backend confirms save result.
struct ConfigSavedEvent : public Event {
    static constexpr const char* kTopic    = "config.saved";
    static constexpr const char* kCategory = "config";
    bool ok = false;
    std::string message;
    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "ConfigSavedEvent"; }
    const char* category() const override { return kCategory; }
};

// ============================================================================
// Error / exception domain: error.*
// ============================================================================

/// Severity levels for ErrorEvent.
enum class ErrorSeverity : int {
    Info    = 0,
    Warning = 1,
    Error   = 2,
    Fatal   = 3,
};

/// Published whenever a subsystem detects an error (device / process /
/// communication / system). UI subscribes and surfaces red banners / logs.
struct ErrorEvent : public Event {
    static constexpr const char* kTopic    = "error.raised";
    static constexpr const char* kCategory = "error";

    int  code = 0;               ///< Domain-specific error code.
    int  severity = (int)ErrorSeverity::Error;
    std::string source;          ///< e.g. "plc", "flexiv", "scheduler", "ui"
    std::string message;
    bool recoverable = true;     ///< false => process should exit / watchdog restarts.

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "ErrorEvent"; }
    const char* category() const override { return kCategory; }
};

/// Published by cc every HEARTBEAT_INTERVAL_MS; watchdog touches a file.
struct HeartbeatEvent : public Event {
    static constexpr const char* kTopic    = "sys.heartbeat";
    static constexpr const char* kCategory = "sys";
    int64_t uptime_ms = 0;
    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "HeartbeatEvent"; }
    const char* category() const override { return kCategory; }
};

// ============================================================================
// Data collection session domain: collection.*
//
// A session brackets one grinding/cutting data-acquisition lifecycle and is
// the unit of version-controlled persistence. High-frequency samples do NOT
// travel over the bus; only the low-frequency session boundaries below do.
//
// Lifecycle: started -> (paused/resumed internally, no event) -> committed on
// normal completion, or aborted on estop / PLC disconnect / process failure.
// Every path, including crashes recovered at next startup, closes the session.
// ============================================================================

/// Process kind a acquisition session is attached to.
enum class CollectionKind : int {
    Unknown  = 0,
    Grinding = 1,
    Cutting  = 2,
};

/// Why a session was closed abnormally (CollectionAbortedEvent only).
enum class CollectionAbortReason : int {
    PlcDisconnected = 1,   ///< PLC link stayed down past the configured threshold.
    Estop           = 2,   ///< Operator pressed the emergency stop.
    ProcessFailed   = 3,   ///< A process node failed / the flow was aborted.
    Timeout         = 4,   ///< Session watchdog / acquisition timeout.
    Shutdown        = 5,   ///< Process exit closed an open session as a safety net.
    CrashRecovered  = 6,   ///< Orphan temp file found and reconciled at startup.
    StorageError    = 7,   ///< Data directory / file write failure.
};

/// Published when a session opens and the acquisition threads start running.
struct CollectionStartedEvent : public Event {
    static constexpr const char* kTopic    = "collection.started";
    static constexpr const char* kCategory = "collection";

    std::string session_id;          ///< File-name-safe unique session id.
    int kind = (int)CollectionKind::Unknown;
    int64_t wall_epoch_ms = 0;       ///< system_clock epoch ms, for naming/archiving.

    // Version-control metadata captured at session open.
    int32_t program_num = 0;         ///< GrindUnit/CutUnit argument (PLC ProgramNum). 0 means abnormal/unknown (fallback start or missing arg).
    std::string recipe_name;
    int32_t recipe_version = 0;
    std::string part_no;
    uint8_t tool_pos = 0;
    std::string operator_name;

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "CollectionStartedEvent"; }
    const char* category() const override { return kCategory; }
};

/// Published when a session closes normally and its data file is committed.
struct CollectionCommittedEvent : public Event {
    static constexpr const char* kTopic    = "collection.committed";
    static constexpr const char* kCategory = "collection";

    std::string session_id;
    int kind = (int)CollectionKind::Unknown;
    int64_t wall_start_ms = 0;
    int64_t wall_end_ms = 0;
    uint64_t sample_count = 0;       ///< Samples actually written.
    uint64_t dropped_count = 0;      ///< Frames dropped because the queue was full.
    uint64_t bad_quality_count = 0;  ///< Frames flagged with a read/quality error.
    std::string data_file;           ///< Final file path after atomic rename.
    std::string checksum;            ///< Hex checksum of the data file.

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "CollectionCommittedEvent"; }
    const char* category() const override { return kCategory; }
};

/// Published when a session closes abnormally. Data is kept and flagged, not
/// discarded; data_file may be empty when no sample had been written.
struct CollectionAbortedEvent : public Event {
    static constexpr const char* kTopic    = "collection.aborted";
    static constexpr const char* kCategory = "collection";

    std::string session_id;
    int kind = (int)CollectionKind::Unknown;
    int reason = 0;                  ///< One of CollectionAbortReason.
    int64_t wall_start_ms = 0;
    int64_t wall_end_ms = 0;
    uint64_t sample_count = 0;
    uint64_t dropped_count = 0;
    uint64_t bad_quality_count = 0;
    std::string data_file;
    std::string detail;              ///< Human-readable abort detail.

    const char* topic() const override    { return kTopic; }
    const char* typeName() const override { return "CollectionAbortedEvent"; }
    const char* category() const override { return kCategory; }
};

// ============================================================================
// Backward-compatible topic constants (prefer XxxEvent::kTopic in new code)
// ============================================================================
namespace topic {

inline constexpr const char* kDeviceOnline  = DeviceOnlineEvent::kTopic;
inline constexpr const char* kDeviceOffline = DeviceOfflineEvent::kTopic;
inline constexpr const char* kDeviceState   = DeviceStateEvent::kTopic;
inline constexpr const char* kCameraFrame   = CameraFrameEvent::kTopic;

inline constexpr const char* kProcessState  = ProcessStateEvent::kTopic;
inline constexpr const char* kProcessAllFinished = ProcessFinishedEvent::kTopic;

inline constexpr const char* kEstop         = EstopEvent::kTopic;
inline constexpr const char* kToolChange    = ToolChangeEvent::kTopic;
inline constexpr const char* kMethodRegistered = MethodRegisteredEvent::kTopic;
inline constexpr const char* kRequestMethods = RequestMethodsEvent::kTopic;

inline constexpr const char* kRecipeCommit  = RecipeCommittedEvent::kTopic;
inline constexpr const char* kRecipeLoaded  = RecipeLoadedEvent::kTopic;

inline constexpr const char* kSysLog        = SysLogEvent::kTopic;

inline constexpr const char* kSrlProfileRead      = SrlProfileReadEvent::kTopic;
inline constexpr const char* kSrlProfileCommitted = SrlProfileCommittedEvent::kTopic;
inline constexpr const char* kSrlProfilePersistFailed = SrlProfilePersistFailedEvent::kTopic;

inline constexpr const char* kUiCmd         = UiCmdEvent::kTopic;

inline constexpr const char* kSrlReq        = SrlRequestEvent::kTopic;
inline constexpr const char* kSrlResp       = SrlResponseEvent::kTopic;
inline constexpr const char* kFlexivReq     = FlexivRequestEvent::kTopic;
inline constexpr const char* kFlexivResp    = FlexivResponseEvent::kTopic;

inline constexpr const char* kConfigRead    = ConfigReadEvent::kTopic;
inline constexpr const char* kConfigSnapshot = ConfigSnapshotEvent::kTopic;
inline constexpr const char* kConfigSave     = ConfigSaveEvent::kTopic;
inline constexpr const char* kConfigSaved   = ConfigSavedEvent::kTopic;
inline constexpr const char* kErrorRaised   = ErrorEvent::kTopic;
inline constexpr const char* kHeartbeat      = HeartbeatEvent::kTopic;

inline constexpr const char* kCollectionStarted   = CollectionStartedEvent::kTopic;
inline constexpr const char* kCollectionCommitted = CollectionCommittedEvent::kTopic;
inline constexpr const char* kCollectionAborted   = CollectionAbortedEvent::kTopic;

} // namespace topic

} // namespace event
} // namespace WOLIF

#endif // __WOLIF_COMMON_EVENT_EVENTS_H__
