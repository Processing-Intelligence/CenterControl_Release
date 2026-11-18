# 打磨终止判定策略化重构与 id=17 激光纠偏算法 — 更新说明

- 日期：2026-11-18
- 分支：`feature/data-acquisition`
- 主题：将打磨终止判断由过程式长函数重构为策略模式，并新增 id=17「内盘冒口激光纠偏·分段递进往复打磨」专用终止策略
- 验证：本地 `cmake --build build -j` 通过，`CenterControlTerminal`、`CenterControl_hmi` 均链接成功（真机工艺与算法参数待现场标定）

---

## 1. 更新背景与目标

原 `GrindUnit` 直接调用全局函数 `GetGrindTerminationSignal(...)`，存在三个问题：

1. 函数参数多达 8 个（参考轨迹、容差、纠偏类型、偏移、点位、停止标志、PLC 指针、非线性点标志），调用与扩展易错；
2. 不同工艺类型（普通打磨、内盘冒口激光纠偏等）的终止逻辑挤在同一套流程里，靠分支区分，新增工艺需改动公共函数，回归面大；
3. 旧的分段推进只按 `seg++` 单组前进，一帧内实际去除量跨多组时会出现下发点对滞后/错位。

本次目标：

- 用**策略模式**把“选哪种终止算法”与“算法本身”解耦，按工艺 `data`（ProgramNum / correction_type）分发；
- 普通工艺的默认行为保持与重构前**完全一致**，不引入回归；
- 为 id=17 增加独立的分段往复打磨状态机，并通过 JSON 计划文件与上游 `srlink` 解耦对接。

---

## 2. 整体设计（类图）

```mermaid
classDiagram
    class GrindTerminationContext {
        +const vector~vector~double~~& ref_pos
        +double termination
        +int32_t correction_type
        +const vector~double~& offset
        +int pos_index
        +atomic~int~& stop_state
        +plc::PLC* plc
        +bool non_line_points
    }

    class GrindTerminationStrategy {
        <<interface>>
        +execute(const GrindTerminationContext& ctx) uint8_t
    }

    class DefaultGrindTerminationStrategy {
        +s_id_ = 1
        +execute(ctx) uint8_t
    }

    class InnerDiscRiserLaserCorrectionGrindTerminationStrategy {
        +s_id_ = 17
        +execute(ctx) uint8_t
    }

    class GrindTerminationStrategyPool {
        -unordered_map~int, unique_ptr~GrindTerminationStrategy~~ m_table_

        +instance() GrindTerminationStrategyPool&
        +init() void
        +produce(int32_t data) GrindTerminationStrategy*
        -addStrategy(int id, unique_ptr s) bool
    }

    GrindTerminationStrategy <|.. DefaultGrindTerminationStrategy
    GrindTerminationStrategy <|.. InnerDiscRiserLaserCorrectionGrindTerminationStrategy
    GrindTerminationStrategyPool o--> GrindTerminationStrategy : 持有(unique_ptr)
    GrindTerminationStrategy ..> GrindTerminationContext : 只读入参
```

### 2.1 参数对象 `GrindTerminationContext`

- 把原 8 个零散参数聚合为一个上下文结构，字段与旧形参一一对应（`gtc→termination`、`type→correction_type`、`posn→pos_index` 等）。
- 其中 `ref_pos`、`offset`、`stop_state` 是**引用成员**，因此该结构不能默认构造后再赋值，必须在定义处用**聚合初始化**一次性绑定；`offset` 以 `const` 引用绑定临时值时，其生命期随上下文对象延长。
- `plc` 为非所有权借用指针，可空，策略内部按需判空。

### 2.2 策略与单例池

- `GrindTerminationStrategy`：抽象接口，仅一个 `execute(ctx)`，返回 `uint8_t`，语义沿用旧约定（`2` 正常结束、`3` 错误/停止/参数异常）。
- `DefaultGrindTerminationStrategy`（id=1）：默认策略，转调既有全局 `GetGrindTerminationSignal(...)`。因该函数依赖 `flexiv.cpp` 内大量 `static` 工具与全局 modbus 上下文，无法跨翻译单元搬移，故采用适配器转发，做到零复制、行为等价。
- `InnerDiscRiserLaserCorrectionGrindTerminationStrategy`（id=17）：转调新增的 `GetGrindTerminationSignal17(...)`。
- `GrindTerminationStrategyPool`：Meyers 函数内静态单例（C++11 起初始化线程安全），禁用拷贝/移动；内部以 `unordered_map<int, unique_ptr<Strategy>>` 持有策略实例，`addStrategy` 按值接收 `unique_ptr` 表达所有权移交，重复 id 返回 `false` 且不泄漏。
- `produce(data)`：`data == 17` 返回激光纠偏策略，**其余所有工艺类型统一回退默认策略**；找不到时返回 `nullptr`。

---

## 3. 调用时序

```mermaid
sequenceDiagram
    participant U as GrindUnit(data)
    participant P as StrategyPool
    participant S as ConcreteStrategy
    participant F as flexiv 算法函数
    participant M as PLC/Modbus + Python

    U->>P: instance().produce(data)
    alt data == 17
        P-->>U: InnerDiscRiser...(id17)
    else 其它类型
        P-->>U: Default(id1)
    end
    U->>U: 聚合初始化 GrindTerminationContext
    U->>S: execute(ctx) -> sig
    S->>F: GetGrindTerminationSignal17 / GetGrindTerminationSignal
    F->>M: 读写寄存器、落盘帧、调用 Terminatio*.py
    M-->>F: 状态标志 / 实际去除量
    F-->>S: 返回 2(正常) 或 3(错误/停止)
    S-->>U: sig
    U->>U: sig == 3 时发布 ProcessFinishedEvent(失败) 并复位 FlexivTrig
```

策略池在 `CenterControl::Init()` 中通过 `GrindTerminationStrategyPool::instance().init()` 一次性注册，随后每次 `GrindUnit` 复用同一单例。

---

## 4. id=17 核心算法：分段递进往复打磨终止判定

### 4.1 上下游数据契约 `grind_plan.json`

id=17 采用“上游生成计划、下游消费计划”的文件契约，解耦 `srlink` 与 `flexiv`：

- 生产者（`srlink.cpp`）：新增 `run_command_json()` 运行 `DataAnalysis17.py`，解析其输出的单行 JSON，字段为
  `{"distances":[...], "x":[...], "y":[...], "target": <double>}`，
  其中 `distances` 为分段阈值（mm）、`x/y` 为端点索引与码值、`target` 为目标打磨量（mm）；解析后把原始 JSON 文本落盘到 `./depend/17/tmp/grind_plan.json`，`x/y` 仍供原有下游流程复用。
- 消费者（`flexiv.cpp`）：`loadGrindPlan17()` 在策略执行时读取该文件填充 `GrindPlan17`。
- 该分支**仅在 `type == 17` 时启用**；其它类型仍走原 `run_command()` 的 `{..}[..]` 文本解析，工作流不变。

### 4.2 状态机流程（`GetGrindTerminationSignal17`）

1. 前置校验：modbus 上下文有效且未停止；`ref_pos` 点数 ≥2 且为偶数（成对），否则返回 `3`。
2. 读取 `grind_plan.json` 失败返回 `3`；计算有效目标 `effective_target = target - 0.1`（常量 `GRIND17_TARGET_FIXED = 0.1mm`，对应工艺步骤“实际目标 = 目标 − 固定修正值”）。
3. 先下发第 1 组点对 P1/P2 到保持寄存器 **144（12 个寄存器，`writeGrindPointPair`）**。
4. 主循环按既有节拍轮询：
   - 每 10ms 读寄存器 **168** 获取运行标志；非线性点模式下结合 `p_plc->ReadFlexivState()==0` 退出；
   - 标志有效时每 20ms 从寄存器 **84** 读 6 个寄存器，还原 float 后 `×1000`（米→毫米）得到 x/y/z，累积为轨迹点；
   - 第 1 帧固定落盘 `./depend/17/tmp/1.csv` 作为基准，后续帧落盘 `./depend/17/tmp/<count>.csv`。
5. 自第 2 帧起调用 `Terminatio17.py` 比对基准帧得到带符号距离，取绝对值 `removal` 作为实际去除量（向内磨为负值）。
6. 两个判断：
   - **完成判断**：`removal + 1e-9 >= effective_target` 即结束（`1e-9` 容差规避 `target − 固定值` 的浮点表示误差），返回 `2`；
   - **跳级/错位修正**：用 `while` 把当前段 `seg` 连续推进到 `removal` 实际所属分段，支持一帧跨多组，并立即下发与当前去除量匹配的特定点对（`ref_pos[2*seg] / ref_pos[2*seg+1]`），修复旧逻辑只 `seg++` 单组前进导致的下发滞后。
7. 结束时与默认流程一致，输出 `./tmp/GrindTmpData_<时间戳>.json/.csv` 临时数据。
8. 新流程不使用旧的容差/偏移/点位参数（代码中以 `(void)gtc; (void)offset; (void)posn;` 显式忽略），但**保留函数签名**以兼容策略层与调用处。

### 4.3 与默认算法的关键差异

| 维度 | 默认 id=1 `GetGrindTerminationSignal` | id=17 `GetGrindTerminationSignal17` |
|---|---|---|
| 参考处理 | `shortenSegments` + `findFirstLongerSegment` 动态找段 | 直接读取 `grind_plan.json` 的预计算分段 |
| 段切换 | 单组 `seg++` 推进 | `while` 跳级到实际所属段，可一帧跨多组并立即重下发点对 |
| 终止阈值 | `dis > out_avg_dist - gtc` | `removal >= target - 0.1`（带 1e-9 容差） |
| 距离符号 | 直接使用脚本输出 | 脚本输出取绝对值 `abs` |
| 数据落盘 | `./depend/<type>/tmp/...` | 固定 `./depend/17/tmp/...`，基准帧 `1.csv` |

---

## 5. 改动文件清单

| 文件 | 改动内容 |
|---|---|
| `control/include/strategy/GrindStrategy.h`（新增） | Context 结构、策略抽象接口、id=1/id=17 具体策略、单例策略池声明 |
| `control/src/strategy/GrindStrategy.cpp`（新增） | 两个策略的适配器实现、池的 `init/produce/addStrategy` |
| `control/src/CenterControlInterface.cpp` | 引入策略头；`Init` 初始化策略池；`GrindUnit` 改为构造 Context 并经 `Pool::produce()->execute()` 取 `sig` |
| `control/include/flexiv.h` | 新增 `GetGrindTerminationSignal17` 声明；清理冗余 `#include <iostream>` |
| `control/src/flexiv.cpp` | 新增 `GrindPlan17`、`loadGrindPlan17`、`writeGrindPointPair` 及 `GetGrindTerminationSignal17` 完整分段往复打磨状态机（约 170 行） |
| `control/src/srlink.cpp` | 新增 `GrindPlanJson`/`run_command_json`；`type==17` 走 JSON 解析并落盘 `grind_plan.json`，其它类型保持原逻辑 |
| `control/CMakeLists.txt` | 新增 `aux_source_directory(src/strategy ...)` 并把策略源编入静态库（`aux_source_directory` 不递归子目录） |

---

## 6. 兼容性与回归边界

- **普通工艺零回归**：所有 `data != 17` 的工艺经 `produce` 回退到默认策略，最终仍调用原 `GetGrindTerminationSignal`，算法、落盘、返回码语义不变；`sig == 3` 的失败处理与 `FlexivTrig` 复位逻辑保持原样。
- **srlink 向后兼容**：JSON 解析分支仅对 `type == 17` 生效，其余类型仍用原文本解析。
- **返回码约定不变**：`2` 正常结束、`3` 错误/停止/参数异常，调用方与采集会话的异常归档逻辑无需改动。
- **构建方式不变**：新增源文件已纳入 CMake，新增源文件后需重新执行一次 CMake 配置（`aux_source_directory` 在配置期扫描），再 `make`。

## 7. 已知约束与后续事项

1. `GrindUnit` 当前直接 `produce(data)->execute(ctx)` 未做空指针判断，其正确性依赖 `Init()` 已先完成策略注册；如对初始化顺序有疑虑，可在接线处补 `nullptr` 兜底。
2. id=17 运行期依赖 `./depend/17/tmp/grind_plan.json`、`DataAnalysis17.py`、`Terminatio17.py` 以及对应目录的写权限，部署时需随程序一并提供，且工作目录（CWD）需与相对路径一致。
3. `GRIND17_TARGET_FIXED = 0.1mm`、分段阈值、20ms 节拍与 `×1000` 单位换算等参数，需在真机结合 `grind_workflow.html` 数据契约完成标定与验证。
4. 默认策略目前为转发适配，待条件成熟可再将 `flexiv.cpp` 中的文件局部工具去 `static`、抽公共编译单元，把默认算法也内聚到策略层。
5. 本次改动为本地提交，尚未推送远端。
