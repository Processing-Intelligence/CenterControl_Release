#ifndef WOLIF_STRATEGY_GRIND_STRATEGY_H__
#define WOLIF_STRATEGY_GRIND_STRATEGY_H__
#include <thread>
#include <atomic>
#include <chrono>
#include <vector>
#include <unordered_map>
#include <memory>
#include <cmath>
#include <iostream>
#include <algorithm>
namespace plc{
class PLC;
}
namespace wolif{
namespace strategy{

struct GrindTerminationContext {
    const std::vector<std::vector<double>>& ref_pos;
    double       termination;       // 原 gtc = cdata.GrindTermination(data)
    int32_t      correction_type;   // 原 type = error_correction_type
    const std::vector<double>&      offset;   // const 引用，不再拷贝
    int          pos_index;         // 原 posn
    std::atomic<int>& stop_state;
    plc::PLC*    plc = nullptr;     // 非所有权借用，可空，内部判空
    bool         non_line_points = false;
};

class GrindTerminationStrategy{
public:
    virtual ~GrindTerminationStrategy() = default;
    virtual uint8_t execute(const GrindTerminationContext& ctx) = 0;
};

class InnerDiscRiserLaserCorrectionGrindTerminationStrategy: public GrindTerminationStrategy {
public: 
    virtual uint8_t execute(const GrindTerminationContext& ctx) override;
    static int getId(){return s_id_;}
private:
    static constexpr int s_id_ = 17;
};

class DefaultGrindTerminationStrategy: public GrindTerminationStrategy {
public:
    virtual uint8_t execute(const GrindTerminationContext& ctx) override;
    static int getId() {return s_id_;}
private:
    static constexpr int s_id_ = 1;
};

class GrindTerminationStrategyPool{
public:
    static GrindTerminationStrategyPool& instance(){
        static GrindTerminationStrategyPool inst;
        return inst;
    }
    GrindTerminationStrategyPool(const GrindTerminationStrategyPool&) = delete;
    GrindTerminationStrategyPool(GrindTerminationStrategyPool &&) = delete;
    GrindTerminationStrategyPool& operator=(const GrindTerminationStrategyPool&) = delete;
    GrindTerminationStrategyPool& operator=(GrindTerminationStrategyPool &&) = delete;
    void init();
    GrindTerminationStrategy* produce(int32_t data);
private:
   bool addStrategy(int id, std::unique_ptr<GrindTerminationStrategy> s);
    GrindTerminationStrategyPool() = default;
    std::unordered_map<int, std::unique_ptr<GrindTerminationStrategy > > m_table_;
};
}
}


#endif