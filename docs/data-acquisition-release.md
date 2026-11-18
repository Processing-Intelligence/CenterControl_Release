# 打磨 / 切削数据采集功能发布说明



| 项       | 内容                                                                                 |
| ------- | ---------------------------------------------------------------------------------- |
| 分支      | `feature/data-acquisition`                                                         |
| 特性提交    | `7182a8c feat(collection): event-driven acquisition sessions for grinding/cutting` |
| 基线      | `1e15233`                                                                          |
| 命名空间    | 事件 `wolif::event`，采集 `wolif::collection`，PLC `plc`                                 |
| 语言 / 标准 | C++（实际按 `gnu++17` 编译），CMake + g++                                                  |



***

## 1. 功能概述

为打磨、切削两类工艺新增**以会话为版控单元**的高频数据采集能力：一次打磨 / 切削运行对应一个采集会话，工艺开始则开、工艺结束则关，异常（设备故障 / 急停、PLC 断连、工艺失败）也保证会话被恰好闭合一次。

设计上刻意分离两个平面：



* **控制面（低频）**：工艺状态、急停、暂停、PLC 在线 / 离线、会话生命周期事件，全部走 EventBus；

* **数据面（高频，20 ms）**：十列工艺量的采集帧**不经过 EventBus**，由独立采集线程按固定节拍读 PLC，写入有界队列，另一个落盘线程批量写 CSV。两条工作线程与主工艺线程解耦，互不阻塞。

工艺侧（`GrindUnit`/`CutUnit`）**只发布事件，不直接调用采集管理器**，因此工艺代码与采集模块无编译期耦合；原有的 flexiv 落盘（`GrindTmpData`/`CutTmpData`）保持原样，一行未动，公共接口签名不变。



***

## 2. 模块与文件清单



| 文件                                                                                  | 职责                                                                        |
| ----------------------------------------------------------------------------------- | ------------------------------------------------------------------------- |
| `control/include/event_bus.h`、`control/src/event_bus.cpp`                           | 线程安全事件总线，同步 / 异步派发均带 catch-all 异常隔离，支持异常回调注入                              |
| `control/include/events.h`                                                          | 事件定义，新增 `collection.*` 域、`CollectionKind`、`CollectionAbortReason` 及三个会话事件 |
| `control/include/collection_manager.h`、`control/src/collection_manager.cpp`         | 采集会话管理器：状态机、采集 / 落盘双线程、有界队列、CSV、CRC32、孤儿恢复                                |
| `control/include/PLC.h`、`control/src/PLC.cpp`                                       | 新增 `ReadProcessData`（分块读 DB24 输出十列工艺量）、自动重连、字节序处理                        |
| `control/include/CenterControlInterface.h`、`control/src/CenterControlInterface.cpp` | 装配管理器；`GrindUnit`/`CutUnit` 发工艺事件；`poll_error` 发急停 / 离线在线 / 兜底事件          |



***

## 3. 时序图

### 3.1 正常会话：打磨 / 切削开始 → 采集 → 正常结束



```mermaid
sequenceDiagram
    autonumber
    participant P as 工艺线程 GrindUnit/CutUnit
    participant Bus as EventBus 派发线程
    participant Mgr as CollectionManager
    participant Acq as 采集线程(20ms)
    participant Q as 有界队列(5000)
    participant Per as 落盘线程(200ms)
    participant PLC as 西门子PLC
    participant F as CSV 文件

    P->>PLC: WaitPLC(FlexivState,4/5) 设备确认进入运行态
    P->>Bus: publish ProcessStateEvent(unit=grind/cut, state=RUNNING)
    Bus->>Mgr: onProcessState（识别 grind=打磨 / cut=切削）
    Mgr->>F: 新建 {kind}_{session_id}.csv.tmp（注释头+列头）
    Mgr-->>Bus: publish CollectionStartedEvent
    Mgr->>Acq: 条件变量唤醒，进入 RUNNING

    loop 每个 20ms 节拍（steady_clock 定时）
        Acq->>PLC: ReadProcessData() 整块读 DB24
        alt 读取成功
            PLC-->>Acq: 十列工艺量（电机/工艺力/点位/姿态角）
        else 读失败/抖动
            PLC-->>Acq: 失败码
            Note over Acq: 标记 quality=0，数值列留空，不填假 0
        end
        Acq->>Acq: 打 seq/steady/wall 时间戳
        Acq->>Q: 入队；队列满则丢最新帧并累计 dropped
    end

    loop 每 200ms
        Per->>Q: 批量取帧
        Per->>F: 批量写行并 flush
    end

    P->>PLC: WaitPLC(FunctionState,0) 工艺收尾
    P->>Bus: publish ProcessStateEvent(unit=grind/cut, state=IDLE)
    Bus->>Mgr: onProcessState → commitSession
    Mgr->>Per: 排空队列，写 summary 行并计算 CRC32
    Per->>F: 原子 rename：.csv.tmp → .csv
    Mgr-->>Bus: publish CollectionCommittedEvent（样本/丢点/坏点/校验和）
```

### 3.2 异常结束：会话被 abort（数据保留并标记，不丢弃）



```mermaid
sequenceDiagram
    autonumber
    participant P as 工艺线程
    participant PE as poll_error 线程
    participant Bus as EventBus
    participant Mgr as CollectionManager
    participant F as CSV 文件

    Note over Mgr: 会话处于 RUNNING / SUSPENDED
    alt flexiv 通信失败（sig==3）
        P->>Bus: ProcessFinishedEvent(success=false)
        Bus->>Mgr: abort(ProcessFailed=3, 错误信息)
    else 设备故障/急停（error 号 1~24 或 41）
        PE->>Bus: EstopEvent(active=true, source=plc)
        Bus->>Mgr: abort(Estop=2)
    else PLC 链路断开
        PE->>Bus: DeviceOfflineEvent
        Mgr->>Mgr: 启动 3000ms 宽限计时
        alt 3s 内恢复
            PE->>Bus: DeviceOnlineEvent
            Note over Mgr: 取消计时，会话继续，不归档
        else 超时未恢复
            Mgr->>Mgr: abort(PlcDisconnected=1)
        end
    end
    Mgr->>F: 写 summary(result=aborted,reason=N) 后原子改名保留
    Mgr-->>Bus: publish CollectionAbortedEvent
    Note over P,Mgr: 函数尾部补发的 IDLE 到达时会话已终止，管理器幂等忽略，不重复归档
```

### 3.3 B 兜底：Function\_state 轮询对账（A 主事件丢失时）



```mermaid
sequenceDiagram
    autonumber
    participant PE as poll_error(每200ms)
    participant PLC as PLC
    participant Bus as EventBus
    participant Mgr as CollectionManager

    loop 稳态轮询
        PE->>PLC: ReadFunctionState() 读 DB1.DBB0
        alt 值=4(打磨)/5(切削) 且当前无活跃会话
            PE->>Bus: 补发 ProcessStateEvent(unit, RUNNING, source=poll_error)
            Bus->>Mgr: 开启会话（与 A 主事件等价，重复则幂等忽略）
        else 值=0(无任务) 且会话仍活跃
            PE->>Bus: 补发 ProcessStateEvent(上次unit, IDLE)
            Bus->>Mgr: 闭合会话，防止泄漏
        else 值=1/2/3 等非采集工艺 或 读取失败(0xFF)
            Note over PE: 忽略；断连交由 DeviceOffline 处理
        end
    end
```



***

## 4. 打磨 / 切削 “开始” 和 “结束” 分别产生什么

### 4.1 事件挂点（两个函数完全对称）



| 时机        | GrindUnit                     | CutUnit                     | 发布事件                                  |
| --------- | ----------------------------- | --------------------------- | ------------------------------------- |
| 实际加工开始    | `WaitPLC(FlexivState,4)` 之后   | `WaitPLC(FlexivState,5)` 之后 | `ProcessStateEvent{unit, state=1}`    |
| flexiv 故障 | `sig==3` 分支内                  | `sig==3` 分支内                | `ProcessFinishedEvent{success=false}` |
| 工艺收尾      | `WaitPLC(FunctionState,0)` 之后 | 同左                          | `ProcessStateEvent{unit, state=0}`    |

> 开始点放在设备确认进入运行态之后、
>
> `GetGrind/CutTerminationSignal`
>
>  实际加工之前，因此会话只覆盖真实加工段，不包含前面的 OpenModbus 与握手等待。
>
> `unit`
>
>  取值为 
>
> `"grind"`
>
>  / 
>
> `"cut"`
>
> ，
>
> `source`
>
>  工艺侧为 
>
> `"process"`
>
> 、兜底为 
>
> `"poll_error"`
>
> 。

### 4.2 “开始” 会产生什么



1. 总线派发 `ProcessStateEvent(state=RUNNING)`，管理器状态机 `IDLE → RUNNING`；

2. 生成会话号 `session_id`（格式 `YYYYMMDD_HHMMSS_0001`，本地时间 + 进程内递增序号）；

3. 在数据目录创建临时文件 `./depend/data/{grinding|cutting}_{session_id}.csv.tmp`，写入元数据注释头与列头；

4. 发布 `CollectionStartedEvent`（topic `collection.started`）；

5. 唤醒采集线程，以 20 ms 稳态节拍开始读 DB24 十列工艺量并持续入队。

### 4.3 “结束” 会产生什么

**正常结束（state=IDLE）**：状态机转提交，排空队列、写 `# summary` 尾行、计算 CRC32，然后**原子改名**为 `{grinding|cutting}_{session_id}.csv`，发布 `CollectionCommittedEvent`（含样本数、丢点数、坏点数、最终路径、校验和）。

**异常结束**：临时文件同样原子改名为 `.csv` 保留，`summary` 中 `result=aborted` 并带原因码，发布 `CollectionAbortedEvent`。原因码枚举：



| reason | 名称              | 触发来源                                         |
| ------ | --------------- | -------------------------------------------- |
| 1      | PlcDisconnected | PLC 断连超过 3000 ms 宽限仍未恢复                      |
| 2      | Estop           | poll\_error 读到有效设备故障 / 急停 error 号            |
| 3      | ProcessFailed   | flexiv 通信失败（sig==3）等工艺失败                     |
| 4      | Timeout         | 会话看门狗 / 采集超时                                 |
| 5      | Shutdown        | 程序退出时仍有未闭合会话的兜底关闭                            |
| 6      | CrashRecovered  | 启动时发现上次崩溃遗留 `.csv.tmp`，改名为 `.incomplete.csv` |
| 7      | StorageError    | 数据目录 / 文件写入失败                                |

会话关闭严格**幂等**：重复 RUNNING 不会重开会话，已终止后到达的 IDLE/commit/abort 一律忽略，保证一个会话只归档一次。



***

## 5. 数据文件规范



* 目录：`./depend/data/`（已被根 `.gitignore` 的 `/depend/` 规则忽略，不入库）；

* 命名：`{grinding|cutting}_{session_id}.csv`，写入期为同名 `.csv.tmp`，闭合时原子改名；崩溃遗留文件在下次启动时改名为 `.incomplete.csv`；

* 表头：6 行 `#` 注释 + 1 行列头。注释行依次为 `session_id`、`kind`、`start_wall_ms`、`program_num`、配方（`recipe/version`）、工件 / 刀位（`part_no/tool_pos`）：

```
# session_id=20261118_093015_0001
# kind=grinding
# start_wall_ms=1794917415000
# program_num=12
# recipe= version=0
# part_no= tool_pos=0
```

> `program_num` 即工艺接口 `GrindUnit/CutUnit(int32_t data)` 的形参 `data`（函数内同时写入 PLC `ProgramNum`），经开始事件 `ProcessStateEvent.data` 透传进会话并落盘。正常工艺程序号为非 0；`program_num=0` 表示不正常 / 程序号未知（B 兜底 `poll_error` 补发，或上游未传形参），此时开启会话会输出一条 Warn 日志，但会话照常采集、不中止、不丢数据。

* 数据列（4 个前缀列 + 10 个工艺量列，共 14 列）：

```
seq,steady_ms,wall_ms,quality,motor_voltage,motor_current,motor_speed,process_force,pos_x,pos_y,pos_z,pos_rx,pos_ry,pos_rz
```

* 坏点：`quality=0` 且后十个工艺量列留空，**绝不填假 0**；

* 尾行：`# summary result=committed|aborted reason=N samples=N bad_quality=N end_wall_ms=N crc32=XXXXXXXX`；

### DB24 地址与工艺量映射（与智采平台点表一致）

| CSV 列 | 含义 | DB24 偏移 | 类型 | 说明 |
|---|---|---|---|---|
| `motor_voltage` | 电源电压 | 2 | INT | ÷10 |
| `motor_current` | 实时电流 | 4 | INT | ÷100 |
| `motor_speed` | 电机转速 | 10 | INT | 直取 rpm |
| `process_force` | 工艺力 | 16 / 20 | REAL | 打磨会话取打磨力(16)，切削会话取切割力(20)，合并为同列 |
| `pos_x` / `pos_y` / `pos_z` | 机器人点位 Robot-X/Y/Z | 88 / 92 / 96 | REAL | 末端位置坐标 |
| `pos_rx` / `pos_ry` / `pos_rz` | 姿态角 Robot-Rx/Ry/Rz | 100 / 104 / 108 | REAL | 末端姿态角度 |

> 注意：DB24 的 136~156（Robot-X/Y/Z 轴向力、X/Y/Z 转矩力）**不在**本采集清单内；本系统语境下的 `x/y/z、rx/ry/rz` 指点位与姿态角，不是力 / 力矩。

* 标度：电压 ÷10、电流 ÷100、转速直取；工艺力、点位、姿态角均为 REAL，其量纲与是否已在 PLC 侧标定以现场核对为准。

### 默认配置（`CollectionConfig`）



| 参数                      | 默认值             | 说明                                  |
| ----------------------- | --------------- | ----------------------------------- |
| `period_ms`             | 20              | 采集节拍                                |
| `queue_capacity`        | 5000            | 有界队列容量（20 ms 下约 100 s 缓冲），满则丢最新帧并计数 |
| `flush_interval_ms`     | 200             | 落盘线程批量写 /flush 间隔                   |
| `disconnect_timeout_ms` | 3000            | PLC 离线宽限，超时才 abort                  |
| `data_dir`              | `./depend/data` | 输出目录                                |



***

## 6. 事件 Topic 一览



| Topic                                            | 发布者                              | 采集管理器动作                     |
| ------------------------------------------------ | -------------------------------- | --------------------------- |
| `process.state`                                  | GrindUnit/CutUnit、poll\_error 兜底 | RUNNING 开会话 / IDLE 提交       |
| `process.all.finished`                           | GrindUnit/CutUnit（sig==3）        | abort(ProcessFailed)        |
| `estop.state`                                    | poll\_error（error 号）             | active=true 时 abort (Estop) |
| `process.pause`                                  | 暂停来源                             | 挂起 / 恢复会话，文件保持打开            |
| `device.offline` / `device.online`               | poll\_error                      | 断连宽限计时 / 取消计时               |
| `collection.started` / `.committed` / `.aborted` | CollectionManager                | 对外通知会话生命周期，供其他模块订阅          |



***

## 7. 构建与验证

### 构建

新增 `.cpp` 后需先重新配置再编译（`aux_source_directory` 非递归扫描）：



```
cmake -S <工程根> -B <工程根>/build
cmake --build build -j$(nproc)
```

产物为静态库 `CenterControlTerminalLib` 及可执行 `CenterControlTerminal`、`CenterControl_hmi`，运行时需 `LD_LIBRARY_PATH=thirdparty/lib`。

### 离线测试结论（均通过）



| 测试程序                     | 覆盖内容                                                                    | 结果               |
| ------------------------ | ----------------------------------------------------------------------- | ---------------- |
| test\_event\_safety      | 同步 / 异步 handler 抛 std 异常与 throw int 均被吞、正常 handler 不受影响、dispatcher 干净退出 | ALL SAFE         |
| test\_collection\_events | 三个采集会话事件的收发与 topic                                                      | EVENTS OK        |
| test\_collection\_mgr    | 真实 PLC 对象不连接下的暂停零增长、提交 / 坏点 / CRC、急停 abort、孤儿恢复、shutdown                | ALL OK           |
| test\_wiring             | 工艺事件 → 会话开始 / 提交 / 失败中止 / 幂等的完整接线链路                                     | ALL OK（连跑 5 次稳定） |
| test\_fallback           | B 兜底事件等价性、急停 abort (reason=2)、复位无二次迁移                                   | ALL OK           |

### 待真机（PLC 192.168.1.5 上线）核对项



1. 字节序：对比标准大端与 pre-swapped 两组读值，确认哪组物理合理；

2. 切削时 `Function_state` 回显是否确为 `5`（DB1 旧注释仅列到 4，本实现按 CutUnit 的 Function=5 对称推断）；

3. 拔线 / PLC 重启的自动重连与断连 abort 行为；

4. 电压 ÷10、电流 ÷100 标度，工艺力(16/20)、点位(88~96)、姿态角(100~108) 等 REAL 量的量纲与 PLC 侧标定是否正确；

5. 物理急停按钮对应的具体 error 号（当前实现对 1\~24、41 任意有效故障均安全中止）。

独立真机 harness（`/tmp/plc_harness`，不进 CMake、不入库、不影响主程序）已就绪，设备可达后即可运行验证。



***

## 8. 兼容性与安全边界



* 既有公共接口签名保持不变，原 flexiv `GrindTmpData`/`CutTmpData` 落盘逻辑未改动；

* 高频数据不走事件总线，采集 / 落盘线程异常均在内部 catch-all，不会传播到主工艺线程；

* EventBus 派发异常被统一隔离并回注 `CC::Log`，单个订阅者抛异常不影响同批其他订阅者；

* 会话在任何退出路径（正常、异常、shutdown、崩溃重启）下都会被闭合或识别为孤儿文件，不会产生无主临时文件。