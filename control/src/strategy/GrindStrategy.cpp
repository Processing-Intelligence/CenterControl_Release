#include "strategy/GrindStrategy.h"
#include "flexiv.h"
#include "cc_log_upper.h"

uint8_t WOLIF::strategy::InnerDiscRiserLaserCorrectionGrindTerminationStrategy::execute(const GrindTerminationContext &ctx)
{
    return ::GetGrindTerminationSignal17(ctx.ref_pos,
        ctx.termination,
        ctx.correction_type,
        ctx.offset,
        ctx.pos_index,
        ctx.stop_state,
        ctx.plc,
        ctx.non_line_points);
}

uint8_t WOLIF::strategy::DefaultGrindTerminationStrategy::execute(const GrindTerminationContext &ctx)
{
    // 默认策略复用既有 flexiv 打磨终止判定（modbus 轮询、参考轨迹缩短/找段、
    // python 去除量校核、临时落盘等）。该实现内部依赖 flexiv.cpp 的 static 工具与
    // 全局 modbus 上下文，无法跨翻译单元直接搬移，故先以适配方式转调 flexiv.h 暴露
    // 的公开函数，行为与原 CenterControl::GrindUnit 调用完全一致；后续再逐步把算法
    // 内聚到策略层。ctx.offset 为 const 引用，按值形参在此处发生一次 vector 拷贝，
    // 与原接口按值传参语义相同。
    return ::GetGrindTerminationSignal(
        ctx.ref_pos,
        ctx.termination,
        ctx.correction_type,
        ctx.offset,
        ctx.pos_index,
        ctx.stop_state,
        ctx.plc,
        ctx.non_line_points);
}


void WOLIF::strategy::GrindTerminationStrategyPool::init()
{
    bool ok_default = addStrategy(DefaultGrindTerminationStrategy::getId(),
                std::make_unique<DefaultGrindTerminationStrategy>());
    bool ok_laser17 = addStrategy(InnerDiscRiserLaserCorrectionGrindTerminationStrategy::getId(),
                std::make_unique<InnerDiscRiserLaserCorrectionGrindTerminationStrategy>());
    CC::LogUpper::Info("[strategy] 打磨终止策略池注册完成 default(id=1)={} laser17(id=17)={}",
                  ok_default ? 1 : 0, ok_laser17 ? 1 : 0);
}

WOLIF::strategy::GrindTerminationStrategy *WOLIF::strategy::GrindTerminationStrategyPool::produce(int32_t data)
{
    if(data != 56){
        CC::LogUpper::Debug("[strategy] programNum={} 选用默认打磨终止策略 id=1", data);
        return m_table_[DefaultGrindTerminationStrategy::getId()].get();
    }
    auto it = m_table_.find(data);
    if (it == m_table_.end()) {
        CC::LogUpper::Warn("[strategy] programNum={} 需要激光纠偏策略但池中未注册，返回 nullptr", data);
        return nullptr;
    }
    CC::LogUpper::Debug("[strategy] programNum={} 选用内盘冒口激光纠偏策略 id=17", data);
    return it->second.get();
}

bool WOLIF::strategy::GrindTerminationStrategyPool::addStrategy(int id, std::unique_ptr<GrindTerminationStrategy> s)
{
    if (s == nullptr) {
        CC::LogUpper::Warn("[strategy] addStrategy 拒绝空策略 id={}", id);
        return false;
    }
    // emplace 在 key 已存在时 inserted=false 且不会接管 s；
    // s 是按值 unique_ptr，函数返回时自动释放，冲突也不会泄漏。
    bool inserted = m_table_.emplace(id, std::move(s)).second;
    if (!inserted) {
        CC::LogUpper::Warn("[strategy] 策略 id={} 已存在，本次注册被拒绝", id);
    }
    return inserted;
}
