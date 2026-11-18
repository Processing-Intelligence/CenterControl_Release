#include "strategy/GrindStrategy.h"
#include "flexiv.h"

uint8_t wolif::strategy::InnerDiscRiserLaserCorrectionGrindTerminationStrategy::execute(const GrindTerminationContext &ctx)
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

uint8_t wolif::strategy::DefaultGrindTerminationStrategy::execute(const GrindTerminationContext &ctx)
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


void wolif::strategy::GrindTerminationStrategyPool::init()
{
    addStrategy(DefaultGrindTerminationStrategy::getId(),
                std::make_unique<DefaultGrindTerminationStrategy>());
    addStrategy(InnerDiscRiserLaserCorrectionGrindTerminationStrategy::getId(),
                std::make_unique<InnerDiscRiserLaserCorrectionGrindTerminationStrategy>());
}

wolif::strategy::GrindTerminationStrategy *wolif::strategy::GrindTerminationStrategyPool::produce(int32_t data)
{
    if(data != 17){
        return m_table_[DefaultGrindTerminationStrategy::getId()].get();
    }
    auto it = m_table_.find(data);
    return it == m_table_.end() ?  nullptr : it->second.get();
    
}

bool wolif::strategy::GrindTerminationStrategyPool::addStrategy(int id, std::unique_ptr<GrindTerminationStrategy> s)
{
    if (s == nullptr) {
        return false;
    }
    // emplace 在 key 已存在时 inserted=false 且不会接管 s；
    // s 是按值 unique_ptr，函数返回时自动释放，冲突也不会泄漏。
    return m_table_.emplace(id, std::move(s)).second;
}
