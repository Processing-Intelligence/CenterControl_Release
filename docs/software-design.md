# 数据采集软件开发文档（类设计与实现）

| 项 | 内容 |
|---|---|
| 分支 | `feature/data-acquisition` |
| 适用模块 | 打磨/切削高频数据采集（EventBus + CollectionManager + PLC 数采） |
| 命名空间 | `wolif::event`（事件总线/事件）、`wolif::collection`（采集）、`plc`（PLC 访问）；主控类 `CenterControl` 无命名空间 |
| 语言标准 | C++17（实际 `gnu++17`） |
| 配套文档 | [data-acquisition-release.md](./data-acquisition-release.md)（发布说明、时序图、DB24 点表） |

本文面向维护开发，描述静态类结构、动态线程模型与会话状态机。运行期消息时序见发布文档。

---

## 1. 设计原则

1. **控制面与数据面分离**：低频控制事件走 EventBus；20 ms 高频遥测只在采集/落盘线程与有界队列内流转，不经过总线，避免事件派发成为节拍瓶颈。
2. **工艺与采集解耦**：`GrindUnit`/`CutUnit` 只发布事件，不持有、不调用采集管理器；管理器通过订阅事件驱动，工艺代码对采集模块零编译期依赖。
3. **会话即版控单元**：一次打磨/切削运行对应一个会话，严格闭合一次（commit 或 abort），崩溃后可识别并恢复孤儿临时文件。
4. **故障不扩散**：事件回调、采集线程、落盘线程均 catch-all，单点异常不允许传播到主工艺线程或使进程终止。
5. **背压有界、绝不阻塞节拍**：队列满时丢最新帧并计数，磁盘慢也不拖慢 20 ms 采集。

---

## 2. 类图

### 2.1 核心类结构与关系

```mermaid
classDiagram
    direction LR

    class CenterControl {
        -Config::SystemConfig cdata
        -plc::PLC dplc
        -atomic~int~ stop_state
        -atomic~bool~ is_init
        -thread th_handle
        -unique_ptr~CollectionManager~ collection_mgr_
        +Init(log_level) bool
        +Close() void
        +GrindUnit(data) int
        +CutUnit(data) int
        -poll_error() void
    }

    class PLC {
        -TS7Client _plc
        -mutex mtx
        -atomic~bool~ error
        -atomic~bool~ pre_swapped_mode
        +Open(ip,rack,slot) bool
        +Close() void
        +IsError() bool
        +ReadProcessData(map& out) int
        +ReadErrorState() uint8
        +ReadFunctionState() uint8
        +SetPreSwappedMode(bool) void
    }

    class CollectionManager {
        -PLC& plc_
        -CollectionConfig config_
        -BoundedSampleQueue queue_
        -vector~SubscriptionHandle~ subscriptions_
        -thread acquire_thread_
        -thread persist_thread_
        -atomic~bool~ stopped_
        -mutex mtx_
        -condition_variable state_cv_
        -RunState run_state_
        -Session session_
        -ofstream output_
        -uint32 crc32_
        +start() void
        +shutdown() void
        +beginSession(kind,meta) void
        +commitSession() void
        +abortSession(reason,detail) void
        +setSuspended(bool) void
        +notifyPlcOnline() void
        +notifyPlcOffline() void
        +isSessionActive() bool
        -acquireLoop() void
        -persistLoop() void
        -openSessionFile() void
        -closeSessionFile() void
        -onProcessState(ev) void
        -onEstop(ev) void
    }

    class BoundedSampleQueue {
        -deque~TelemetrySample~ queue_
        -size_t capacity_
        -atomic~uint64~ dropped_
        -mutex mtx_
        -condition_variable cv_
        +push(sample) bool
        +takeBatch(out,max,wait_ms) size_t
        +wakeAll() void
        +droppedCount() uint64
    }

    class TelemetrySample {
        +uint64 seq
        +int64 steady_ms
        +int64 wall_ms
        +bool quality_ok
        +array~double,10~ values
    }

    class CollectionConfig {
        +int period_ms = 20
        +size_t queue_capacity = 5000
        +int flush_interval_ms = 200
        +int disconnect_timeout_ms = 3000
        +string data_dir
    }

    class Session {
        +string id
        +CollectionKind kind
        +SessionMetadata metadata
        +int64 wall_start_ms
        +int64 steady_start_ms
        +string tmp_path
        +string final_path
        +uint64 seq
        +uint64 sample_count
        +uint64 bad_quality_count
        +bool abnormal
        +int abort_reason
    }

    class EventBus {
        <<singleton>>
        +static instance() EventBus&
        +start() void
        +stop() void
        +publish(topic,event) void
        +subscribe~T~(pattern,handler) SubscriptionHandle
    }

    class SubscriptionHandle {
        <<RAII>>
        -uint64 id
        -string pattern
        +disconnect() void
    }

    CenterControl *-- PLC : 独占 dplc
    CenterControl *-- CollectionManager : unique_ptr 装配
    CollectionManager --> PLC : 引用 plc_ 只读采集
    CollectionManager *-- BoundedSampleQueue : 持有
    CollectionManager *-- Session : 当前会话
    CollectionManager ..> CollectionConfig : 使用
    BoundedSampleQueue o-- TelemetrySample : 缓冲帧
    Session ..> TelemetrySample : 统计样本
    CenterControl ..> EventBus : 发布工艺/急停/链路事件
    CollectionManager ..> EventBus : 订阅控制事件/发布会话事件
    EventBus ..> SubscriptionHandle : subscribe 返回
```

关系要点：

- **所有权（组合 `*--`）**：`CenterControl` 独占 `PLC`（值成员）与 `CollectionManager`（`unique_ptr`，`Init` 创建、`Close` 销毁）；管理器独占有界队列和当前会话对象。
- **非拥有引用（`-->`）**：管理器构造时接收 `PLC&`，只调用其读取接口，不负责 PLC 生命周期，避免双重管理连接。
- **事件依赖（虚线 `..>`）**：主控与管理器都只在编译期依赖 `EventBus`/事件类型，彼此不直接引用，是本方案解耦的关键。
- **RAII**：`subscribe` 返回的 `SubscriptionHandle` 析构即自动退订，管理器 `shutdown` 时随成员向量销毁统一退订。

### 2.2 事件类型继承层次

所有事件均派生自抽象基类 `Event`，携带 `kTopic` 常量与 RTTI 类型信息；总线按 topic 字符串匹配、按 `typeid` 过滤具体类型。

```mermaid
classDiagram
    direction LR
    class Event {
        <<abstract>>
        +topic()* const char*
        +typeName()* const char*
        +category()* const char*
        +int64 now_ms()
    }
    class ProcessStateEvent {
        +string source
        +string unit
        +int state
        +int data
    }
    class ProcessFinishedEvent {
        +string source
        +bool success
        +string error_msg
    }
    class EstopEvent {
        +bool active
        +string source
    }
    class PauseEvent {
        +bool paused
    }
    class DeviceOnlineEvent {
        +string device
    }
    class DeviceOfflineEvent {
        +string device
        +string reason
    }
    class CollectionStartedEvent {
        +string session_id
        +int kind
        +SessionMetadata 元数据
    }
    class CollectionCommittedEvent {
        +uint64 sample_count
        +uint64 dropped_count
        +uint64 bad_quality_count
        +string data_file
        +string checksum
    }
    class CollectionAbortedEvent {
        +int reason
        +string detail
        +uint64 sample_count
    }

    Event <|-- ProcessStateEvent
    Event <|-- ProcessFinishedEvent
    Event <|-- EstopEvent
    Event <|-- PauseEvent
    Event <|-- DeviceOnlineEvent
    Event <|-- DeviceOfflineEvent
    Event <|-- CollectionStartedEvent
    Event <|-- CollectionCommittedEvent
    Event <|-- CollectionAbortedEvent
```

事件 topic 与触发/响应关系见发布文档第 6 节。

---

## 3. 类职责说明

| 类 | 头文件 / 源文件 | 职责 |
|---|---|---|
| `CenterControl` | `CenterControlInterface.h/.cpp` | 主控与工艺编排；`Init` 装配总线和管理器，`GrindUnit`/`CutUnit` 发工艺边沿事件，`poll_error` 发急停/链路/兜底事件 |
| `plc::PLC` | `PLC.h/.cpp` | snap7 连接管理、自动重连、加锁读写、字节序解码；`ReadProcessData` 分块读 DB24 输出 11 个 map 键（10 列工艺量，力含打磨/切割两键） |
| `wolif::event::EventBus` | `event_bus.h/.cpp` | 进程内单例发布订阅；同步 inline 与异步 dispatcher 两种派发，全部经 `InvokeSafely` 异常隔离 |
| `wolif::collection::CollectionManager` | `collection_manager.h/.cpp` | 会话状态机、事件订阅、双工作线程、CSV 生命周期与 CRC、孤儿恢复 |
| `BoundedSampleQueue` | 同上 | 固定容量 deque + 条件变量；满则丢最新帧并累加 `dropped_` |
| `TelemetrySample` | 同上 | 单帧数据：序号、单调/墙上时间戳、质量位、10 个工艺量 |
| `CollectionConfig` / `SessionMetadata` | 同上 | 节拍/队列/目录等可调参数；会话版控元数据（程序号 program_num、配方、工件、刀位、操作员） |
| `Session`（管理器内部） | 同上 | 一个会话的全部运行期状态与文件句柄，外部不可见 |

---

## 4. 线程模型

| 线程 | 归属 | 周期/触发 | 主要职责 | 异常策略 |
|---|---|---|---|---|
| 工艺线程 | 调用方（TaskRun） | 工艺流程驱动 | 执行 Grind/Cut，发布工艺事件 | 维持原工艺逻辑，事件失败不阻塞工艺 |
| `poll_error` | `CenterControl::th_handle` | 200 ms 轮询 | 首连/重连、读 error 号发急停、发在线/离线、Function_state 兜底对账 | 循环内捕获，连接失败持续重试 |
| EventBus dispatcher | EventBus 内部 | 事件驱动 | 异步执行订阅回调 | `InvokeSafely` catch-all，单回调异常不影响同批其他回调，可接异常 sink 写日志 |
| 采集线程 acquire | CollectionManager | steady_clock 20 ms | 调 `ReadProcessData`、组帧打时间戳、入队 | catch-all 记坏点/错误，不逃逸 |
| 落盘线程 persist | CollectionManager | 200 ms/队列通知 | 批量取帧、写 CSV 并 flush、收尾 CRC 与原子改名 | catch-all，存储错误转 `StorageError` 中止 |

线程间共享数据全部经互斥量/原子量/有界队列传递：会话状态用 `mtx_ + state_cv_` 保护，条件变量只负责唤醒与挂起，不驱动高频节拍；高频数据只经 `BoundedSampleQueue` 单向流动。

---

## 5. 会话状态机

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> RUNNING: ProcessState RUNNING\n(beginSession)
    RUNNING --> SUSPENDED: PauseEvent paused=true
    SUSPENDED --> RUNNING: PauseEvent paused=false
    RUNNING --> CLOSING: IDLE 提交 / abort(急停·断连·工艺失败·存储错误)
    SUSPENDED --> CLOSING: 同上
    CLOSING --> COMMITTED: 正常收尾, tmp→csv 原子改名
    CLOSING --> ABORTED: 异常收尾, 保留数据并写 reason
    COMMITTED --> IDLE
    ABORTED --> IDLE
    IDLE --> ABORTED: shutdown 时仍有会话(reason=Shutdown)
```

- 所有迁移在管理器内部加锁，`begin/commit/abort` 幂等：非 IDLE 收到 begin 忽略，已 CLOSING/终态收到结束信号忽略，保证恰好闭合一次。
- 暂停（SUSPENDED）**不关闭文件**，仅停止累计新样本，恢复后继续写同一文件。
- PLC 离线有 `disconnect_timeout_ms=3000` 宽限：期内恢复回到 RUNNING，超时才进入 CLOSING 并以 `PlcDisconnected` abort。
- 启动时扫描数据目录，将上次崩溃遗留的 `*.csv.tmp` 改名为 `.incomplete.csv`（对应 reason=CrashRecovered）。

---

## 6. 可靠性约定（实现约束）

- 时间戳：节拍与抖动测量用 `steady_clock`（单调，不受系统时间回拨影响），归档对齐另存 `system_clock` 墙上时间。
- 坏点：`ReadProcessData` 失败或任一键缺失时整帧 `quality_ok=false`，数值列留空，禁止填假 0，并累加 `bad_quality_count`。
- 文件原子性：始终先写 `{name}.csv.tmp`，闭合时才 `rename` 为 `.csv`；每批 `flush`，尾行写 CRC32（IEEE）校验。
- 物理层：连接句柄可重建，I/O 失败置错误位并由 `poll_error` 节流重连（约 5 s），不做无界忙等。
- 异常 sink：`SetEventExceptionSink` 在 `Init` 中绑定到 `CC::Log::Error`，事件回调中的任何异常都被吞掉并留日志。

---

## 7. 扩展指引

- **新增一个采集量**：在 `PLC::ReadProcessData` 增加 DB24 读取与 map 键 → 在 `collection_manager.h` 的 `kMetricCount`/`MetricIndex` 追加列 → 在 `metricKey()` 与 CSV 列头同步加列（三处必须一致，坏点完整性按列数自动校验）。
- **新增一类会话事件**：在 `events.h` 派生 `Event` 并定义 `kTopic` → 管理器 `start()` 中 `subscribe` 并实现 handler → 工艺侧仅 `publish`，勿直接调用管理器。
- **调整节拍/队列/目录**：修改 `CollectionConfig` 默认值或构造时传入，不影响状态机与文件格式。
