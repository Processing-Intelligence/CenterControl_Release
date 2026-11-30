/*
 * CenterControlInterface.cpp
 *
 *  Created on: 2025��2��25��
 *      Author: HanBing
 */
#include "cc_log_upper.h"
#include "CenterControlInterface.h"
#include "camera.h"
#include "srlink.h"
#include "flexiv.h"
#include "strategy/GrindStrategy.h"
#include <math.h>
#include "Timer.h"

#define DIST(act) \
{ \
    if (IsRun) \
    { \
        act; \
    } \
} 

#define IMPRES(res) std::get<0>(res)
#define IMPVALUE(res) std::get<1>(res)

#define SleepMs(data) \
do{\
    for (int i=0;i<data&&IsRun;i++) \
    { \
        usleep(1000); \
    } \
}while(0)

#define IsRun (!IsWorkStop())

#define TOS 360000

#define IsTimeOut(timeout) ((std::chrono::duration<double>(std::chrono::high_resolution_clock::now()-starttime).count()>timeout)&&timeout)

// #define TimeOut(timeout,func) \
// do{\
//     auto starttime = std::chrono::high_resolution_clock::now();\
//     func\
//     if (IsTimeOut(timeout))\
//     {CC::LogUpper::Warn("Time out!");}\
// }while(0)

#define TimeOut(timeout, func) \
do{ \
    auto starttime = std::chrono::high_resolution_clock::now();\
    func\
    if (IsTimeOut(timeout)) \
    {CC::LogUpper::Warn("Time out!");} \
} while(0)

#define IsPLC(signal,value) (dplc.Read##signal()==(value))

#define WaitPLC(signal,value,timeout) \
TimeOut(timeout, \
do{ \
    if (dplc.Read##signal()==(value)||IsTimeOut(timeout)) \
    { \
         break; \
    } \
    SleepMs(10); \
}while(IsRun);\
)

#define WaitPLC2(signal,value1,value2,timeout) \
TimeOut(timeout, \
do{ \
    if (dplc.Read##signal()==(value1)||dplc.Read##signal()==(value2)||IsTimeOut(timeout)) \
    { \
         break; \
    } \
    SleepMs(10); \
}while(IsRun);\
)

#define SetPLC(signal,value) \
do { \
    if (IsRun) \
    { \
        dplc.Write##signal(value); \
    } \
}while(0)

#define GetPLC(signal) dplc.Read##signal()

#define ForceSetPLC(signal,value) \
do { \
    { \
        dplc.Write##signal(value); \
    } \
}while(0)


bool CenterControl::Init(int log_leve)
{
    struct stat fileInfo;
    // stat 函数获取路径信息，返回 0 表示成功
    if (stat("./log/", &fileInfo) != 0) {
        return false; // 路径不存在或无法访问
    }
    CC::LogUpper::InitLog("CenterControl","./log/");

    CC::LogUpper::SetLevel(spdlog::level::level_enum(log_leve));
    CC::LogUpper::Info("=<Stert CenterControl>=");
    CC::LogUpper::Info("version: 2.6.1");
    CC::LogUpper::Info("Init:start");

    CC::LogUpper::Info("Init:Initconfig.InitConfig()");
    int ret=cdata.InitConfig();
    if(0!=ret)
    {
        CC::LogUpper::Error("Init:config.InitConfig() filure");
        return false;
    }
    CC::LogUpper::Info("Init:cdata.InitData()");
    ret=cdata.InitData();
    if(0!=ret)
    {
        CC::LogUpper::Error("Init:cdata.InitData() filure");
        return false;
    }
    CC::LogUpper::Info("Init:cdata.InitProcess()");
    ret=cdata.InitProcess();
    if(0!=ret)
    {
        CC::LogUpper::Error("Init:cdata.InitProcess() filure");
        return false;
    }
    CC::LogUpper::Info("Init:tool.InitToolMagazine()");
    ret=tool.InitToolMagazine();
    if(0!=ret)
    {
        CC::LogUpper::Error("Init:tool.InitToolMagazine() filure");
        return false;
    }

    process_index=0;

    CC::LogUpper::Info("Init: start poll_error()");
    th_handle=std::thread(&CenterControl::poll_error, this);

    while (!is_init.load())
    {
        sleep(1);
    }
    dplc.SetPreSwappedMode(true);
    // 事件总线与采集会话装配：总线只跑低频控制事件，高频遥测在管理器内部队列流转
    WOLIF::event::SetEventExceptionSink([](const std::string& msg) {
        CC::LogUpper::Error("event bus handler exception: {}", msg);
    });
    i_Event_Bus.start();
    collection_mgr_ = std::make_unique<WOLIF::collection::CollectionManager>(dplc);
    collection_mgr_->start();
    CC::LogUpper::Info("Init: CollectionManager started");
    // web 工艺进度上报器：与采集管理器同层订阅事件总线，独立线程弱依赖上报
    process_reporter_ = std::make_unique<WOLIF::report::ProcessEventReporter>(
        [this]() { return this->CountGrindCutSteps(); },
        [this]() { return this->GetProcessIndex(); });
    process_reporter_->start();
    CC::LogUpper::Info("Init: ProcessEventReporter started");
    CC::LogUpper::Info("Init: GrindTerminationStrategyPool");
    WOLIF::strategy::GrindTerminationStrategyPool::instance().init();
    CC::LogUpper::Info("Init:finish"); 
    return true;
}

void CenterControl::Close()
{
    is_init=false;
    // 先闭合采集会话并落盘，再停总线，最后收 poll_error 线程
    if (collection_mgr_)
    {
        collection_mgr_->shutdown();
        collection_mgr_.reset();
    }
    // 先停上报线程并退订，再停事件总线，避免向已停总线投递
    if (process_reporter_)
    {
        process_reporter_->shutdown();
        process_reporter_.reset();
    }
    i_Event_Bus.stop();
    if (th_handle.joinable())
    {
        th_handle.join();
    }
    dplc.Close();
}

bool CenterControl::IsWorkStop()
{
    while (2==GetCmdState())
    {
        usleep(10000);
    }
    return 0!=GetCmdState();
}


int CenterControl::WaitWorkStart()
{
    while(!IsWorkStop())
    {
        if (dplc.ReadWorkState())
        {
            break;
        }
        usleep(10000);
    }
    return GetCmdState();
}

void CenterControl::SetCmd(int cmd)
{
    stop_state.store(cmd);
}

int CenterControl::GetCmdState()
{
    return stop_state.load();
}

int CenterControl::GetProcessIndex()
{
    return process_index;
}

// 统计整条 RunList 中打磨(4)/切削(5)工序条数，作为 web 进度条分母
int CenterControl::CountGrindCutSteps()
{
    int count = 0;
    for (uint32_t i = 0; i < cdata.ProcessFlowNum; ++i)
    {
        int flow_type = cdata.ProcessFlowType(i);
        if (flow_type == 4 || flow_type == 5)
        {
            ++count;
        }
    }
    return count;
}

uint8_t CenterControl::GetRunState()
{
    return state.load();
}

uint8_t CenterControl::GetError()
{
    return error.load();
}

int CenterControl::RunList(int list_pos)
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start RunList()"));
    // 新一轮流程开始：清零上一轮进度统计并上报 process_start（后端/前端据此清进度与遗留告警）
    if (process_reporter_) process_reporter_->beginRun();
    if (0!=list_pos && (uint32_t)list_pos< cdata.ProcessFlowNum && 3==cdata.ProcessFlowType(list_pos))
    {
        DIST(CC::LogUpper::Info("RunList: Get All Rotate"));
        int32_t count=0;
        for (int index=0;index<list_pos;index++)
        {
            if (3==cdata.ProcessFlowType(index))
            {
                count += cdata.ProcessFlowTypeData(index);
            }
            if (8==cdata.ProcessFlowType(index))
            {
                DIST(CC::LogUpper::Info("RunList: SetPLC(Error,9)"));
                if (0==GetPLC(ErrorState)) SetPLC(Error,9);
                SleepMs(500);
            }
        }
        DIST(CC::LogUpper::Info("RunList: CoarseLocalizationUnit()"));
        CoarseLocalizationUnit();
        DIST(CC::LogUpper::Info("RunList: PrecisionLocalizationUnit(3)"));
        PrecisionLocalizationUnit(3);
        if (count>0)
        {
            DIST(CC::LogUpper::Info("RunList: RotateUnit({})",count));
            RotateUnit(count);
        }
    }
    DIST(CC::LogUpper::Info("RunList: Start list from {}",list_pos));
    for (process_index=list_pos;process_index<cdata.ProcessFlowNum && !IsWorkStop();process_index++)
    {
        DIST(CC::LogUpper::Info("RunList:{}->ProcessFlowType({})",process_index,cdata.ProcessFlowType(process_index)));
        int ret=0;
        switch (cdata.ProcessFlowType(process_index))
        {
        case 1: 
            ret=CoarseLocalizationUnit(cdata.ProcessFlowTypeData(process_index));
            break;
        case 2:
            ret=PrecisionLocalizationUnit(cdata.ProcessFlowTypeData(process_index));
            break;
        case 3:
            ret=RotateUnit(cdata.ProcessFlowTypeData(process_index));
            break;
        case 4:
            ret=GrindUnit(cdata.ProcessFlowTypeData(process_index));
            break;
        case 5:
            ret=CutUnit(cdata.ProcessFlowTypeData(process_index));
            break; 
        case 6:
            ret=ToolChangUnit(cdata.ProcessFlowTypeData(process_index));
            break;
        case 7:
            {
                bool is_change_tool=false;
                ret=ToolInspectionUnit(cdata.ProcessFlowTypeData(process_index),is_change_tool);
                if (is_change_tool&&0==ret)
                {
                    ret=ToolChangUnit(cdata.ProcessFlowTypeData(process_index));
                }
            }
            break;
        case 8:
            ret=FlipWorkpieceUnit();
            break;
        case 9:
            ret=FinishWorkpieceUnit();
            break;
        case 10:
            ret=ErrorCorrectionUnit(cdata.ProcessFlowTypeData(process_index));
            break; 
        }
        if (0!=ret)
        {
            break;
        }
    }
    const bool finished_ok = (process_index == cdata.ProcessFlowNum);
    // 整轮结束：无论正常跑完还是中断，都上报一次 process_finished 结束本轮统计；
    // reporter 订阅该事件转发 web 进度条收尾。
    {
        WOLIF::event::ProcessFinishedEvent fe;
        fe.source = "process";
        fe.success = finished_ok;
        fe.error_msg = finished_ok ? "" : "工艺流程中断（工序失败或急停）";
        i_Event_Bus.publish(fe.kTopic, fe);
    }
    if (finished_ok)
    {
        DIST(CC::LogUpper::Info("End RunList()"));
        process_index=0;
    }
    else
    {
        DIST(CC::LogUpper::Info("Break RunList()"));
    }
    
    return GetCmdState();
}


int CenterControl::CoarseLocalizationUnit(int32_t data)
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start CoarseLocalizationUnit()"));
    DIST(CC::LogUpper::Debug("CoarseLocalization:SetPLC(Function,1)"));
    SetPLC(Function,1);
    DIST(CC::LogUpper::Debug("CoarseLocalization:WaitPLC(FunctionState,1,TOS)"));
    WaitPLC(FunctionState,1,TOS);
    DIST(CC::LogUpper::Debug("CoarseLocalization:SetPLC(AuboTpos,{})",data));
    SetPLC(AuboTpos,data);
    DIST(CC::LogUpper::Debug("CoarseLocalization:WaitPLC(AuboState,{},TOS)",data));
    WaitPLC(AuboState,data,TOS);

    while(IsRun)
    {
        DIST(CC::LogUpper::Debug("CoarseLocalization:SetPLC(RotaryTrig,0)"));
        SetPLC(RotaryTrig,0);
        SleepMs(500);
        DIST(CC::LogUpper::Debug("CoarseLocalization:GetImage()"));
        double coarseaccuracy=cdata.CoarseLocalization("CoarseAccuracy"+std::to_string(data));
        double mapcoeff = cdata.CoarseLocalization("MapCoeff"+std::to_string(data));
        double mapcoeffinit = cdata.CoarseLocalization("MapCoeffInit"+std::to_string(data));
        int coarsesearchcount = cdata.CoarseLocalization("CoarseSearchCount"+std::to_string(data));
        auto ir=GetImage(cdata.ImageProcessing("ip"),cdata.ImageProcessing("port"), mapcoeff,mapcoeffinit,coarsesearchcount,data);
        if (0!=IMPRES(ir))
        {
            DIST(CC::LogUpper::Debug("CoarseLocalization:GetImage() failure {}",IMPRES(ir)));
            if (-1==IMPRES(ir))
            {
                DIST(CC::LogUpper::Debug("CoarseLocalization:SetPLC(Error,1)"));
                if (0==GetPLC(ErrorState)) SetPLC(Error,1);
            }
            else
            {
                DIST(CC::LogUpper::Debug("CoarseLocalization:SetPLC(Error,3)"));
                if (0==GetPLC(ErrorState)) SetPLC(Error,3);
            }
            continue;
        }
        if (abs(IMPVALUE(ir)) < coarseaccuracy)
        {
            DIST(CC::LogUpper::Debug("CoarseLocalization:IMPVALUE({})<coarse_accuracy({})",IMPVALUE(ir),coarseaccuracy));
            break;
        }
        DIST(CC::LogUpper::Debug("CoarseLocalization:SetPLC(RotaryTpos,{})",IMPVALUE(ir)));
        SetPLC(RotaryTpos,IMPVALUE(ir));
        DIST(CC::LogUpper::Debug("CoarseLocalization:SetPLC(RotaryTrig,1)"));
        SetPLC(RotaryTrig,1);
        DIST(CC::LogUpper::Debug("CoarseLocalization:WaitPLC(RotaryState,1,TOS)"));
        WaitPLC(RotaryState,1,TOS);
        DIST(CC::LogUpper::Debug("CoarseLocalization:SetPLC(RotaryTpos,0)"));
        SetPLC(RotaryTpos,0);
    }

    DIST(CC::LogUpper::Debug("CoarseLocalization:SetPLC(AuboTpos,1)"));
    SetPLC(AuboTpos,1);
    DIST(CC::LogUpper::Debug("CoarseLocalization:WaitPLC(AuboState,1,TOS)"));
    WaitPLC(AuboState,1,TOS);    
    DIST(CC::LogUpper::Debug("CoarseLocalization:SetPLC(Function,0)"));
    SetPLC(Function,0);
    DIST(CC::LogUpper::Debug("CoarseLocalization:WaitPLC(FunctionState,0,TOS)"));
    WaitPLC(FunctionState,0,TOS);
    DIST(CC::LogUpper::Info("End CoarseLocalizationUnit()"));
    return GetCmdState();
}

int CenterControl::PrecisionLocalizationUnit(int32_t data)
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start PrecisionLocalizationUnit()"));
    DIST(CC::LogUpper::Debug("PrecisionLocalization:SetPLC(Function,2)"));
    SetPLC(Function,2);
    DIST(CC::LogUpper::Debug("PrecisionLocalization:WaitPLC(FunctionState,2,TOS)"));
    WaitPLC(FunctionState,2,TOS);
    DIST(CC::LogUpper::Debug("PrecisionLocalization:SetPLC(AuboTpos,{})",data));
    SetPLC(AuboTpos,data);
    DIST(CC::LogUpper::Debug("PrecisionLocalization:WaitPLC(AuboState,{},TOS)",data));
    WaitPLC(AuboState,data,TOS);
    //-------------------save data
    CC::LogUpper::Debug("PrecisionLocalization: Save Data define start");
    std::vector<int> tmp;
    std::vector<int> tmp2;
    tmp.clear();
    tmp2.clear();
    int count=0;
    nlohmann::ordered_json tmp_data;
    std::vector<std::vector<int>> tmp_data2;
    std::vector<std::vector<int>> tmp_data3;
    CC::LogUpper::Debug("PrecisionLocalization: Save Data define end");
    //-------------------
    while(IsRun)
    {
        DIST(CC::LogUpper::Debug("PrecisionLocalization:SetPLC(RotaryTrig,0)"));
        SetPLC(RotaryTrig,0);
        SleepMs(500);
        DIST(CC::LogUpper::Debug("PrecisionLocalization:GetLink()"));
        double precisionaccuracy=cdata.PrecisionLocalization("PrecisionAccuracy",data);
        double mapcoeff=cdata.PrecisionLocalization("MapCoeff",data);
        double mapcoeffinit=cdata.PrecisionLocalization("MapCoeffInit",data);
        auto ir=GetLink(cdata.LineScanProcessingIP,mapcoeff,mapcoeffinit,tmp,tmp2);
        //-------------------save data
        if (!tmp.empty())
        {
            CC::LogUpper::Debug("PrecisionLocalization: Save Data to json");
            tmp_data["Srlink"][std::to_string(count)]=tmp;
            tmp_data["SrlinkDeal"][std::to_string(count++)]=tmp2;
            tmp_data2.push_back(tmp);
            tmp_data3.push_back(tmp2);
        }
        //-------------------save data
        if (0!=IMPRES(ir))
        {
            DIST(CC::LogUpper::Debug("PrecisionLocalization:GetLink() failure {}",IMPRES(ir)));
            DIST(CC::LogUpper::Debug("PrecisionLocalization:SetPLC(Error,2)"));
            if (0==GetPLC(ErrorState)) SetPLC(Error,2);
            continue;
        }
        DIST(CC::LogUpper::Debug("PrecisionLocalization:IMPVALUE({}),precision_accuracy({})",IMPVALUE(ir),precisionaccuracy));
        if (fabs(IMPVALUE(ir)) < precisionaccuracy)
        {
            DIST(CC::LogUpper::Debug("PrecisionLocalization:fabs(IMPVALUE(ir)):{}<precision_accuracy:{}",fabs(IMPVALUE(ir)),precisionaccuracy));
            break;
        }
        int32_t pos=IMPVALUE(ir);
        if (IMPVALUE(ir)>5000) pos = 5000;
        if (IMPVALUE(ir)<-5000) pos = -5000;
        DIST(CC::LogUpper::Debug("PrecisionLocalization:SetPLC(RotaryTpos,{})",pos));
        SetPLC(RotaryTpos,pos);
        DIST(CC::LogUpper::Debug("PrecisionLocalization:SetPLC(RotaryTrig,1)"));
        SetPLC(RotaryTrig,1);
        DIST(CC::LogUpper::Debug("PrecisionLocalization:WaitPLC(RotaryState,1,TOS)"));
        WaitPLC(RotaryState,1,TOS);
        DIST(CC::LogUpper::Debug("PrecisionLocalization:SetPLC(RotaryTpos,0)"));
        SetPLC(RotaryTpos,0);
    }
    //-------------------save data
    if (!tmp_data.empty())
    {
        CC::LogUpper::Debug("PrecisionLocalization: Save Data to file");
        std::string tm=get_system_time();
        std::string name="./tmp/SrlinkData_"+tm+".json";
        cdata.SaveData(tmp_data,name);
        std::string name2="./tmp/SrlinkDataRaw_"+tm+".csv";
        cdata.SaveData(tmp_data2,name2);
        std::string name3="./tmp/SrlinkDataDeal_"+tm+".csv";
        cdata.SaveData(tmp_data3,name3);
    }

    DIST(CC::LogUpper::Debug("CoarseLocalization:SetPLC(AuboTpos,1)"));
    SetPLC(AuboTpos,1);
    DIST(CC::LogUpper::Debug("CoarseLocalization:WaitPLC(AuboState,1,TOS)"));
    WaitPLC(AuboState,1,TOS);  
    DIST(CC::LogUpper::Debug("PrecisionLocalization:SetPLC(Function,0)"));
    SetPLC(Function,0);
    DIST(CC::LogUpper::Debug("CoarseLocalization:WaitPLC(FunctionState,0,TOS)"));
    WaitPLC(FunctionState,0,TOS);
    DIST(CC::LogUpper::Info("End PrecisionLocalizationUnit()"));
    return GetCmdState();
}

int CenterControl::RotateUnit(int32_t data)
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start RotateUnit"));
    DIST(CC::LogUpper::Debug("RotateUnit:SetPLC(Function,3)"));
    SetPLC(Function,3);
    DIST(CC::LogUpper::Debug("RotateUnit:WaitPLC(FunctionState,3,TOS)"));
    WaitPLC(FunctionState,3,TOS);
    DIST(CC::LogUpper::Debug("RotateUnit:SetPLC(RotaryTpos,{})",data));
    SetPLC(RotaryTpos,data);
    DIST(CC::LogUpper::Debug("RotateUnit:SetPLC(RotaryTrig,0)"));
    SetPLC(RotaryTrig,0);
    SleepMs(500);
    DIST(CC::LogUpper::Debug("RotateUnit:SetPLC(RotaryTrig,1)"));
    SetPLC(RotaryTrig,1);
    DIST(CC::LogUpper::Debug("RotateUnit:WaitPLC(RotaryState,1,TOS)"));
    WaitPLC(RotaryState,1,TOS);
    DIST(CC::LogUpper::Debug("RotateUnit:SetPLC(RotaryTpos,0)"));
    SetPLC(RotaryTpos,0);
    DIST(CC::LogUpper::Debug("RotateUnit:SetPLC(RotaryTrig,0)"));
    SetPLC(RotaryTrig,0);
    DIST(CC::LogUpper::Debug("RotateUnit:SetPLC(Function,0)"));
    SetPLC(Function,0);
    DIST(CC::LogUpper::Debug("RotateUnit:WaitPLC(FunctionState,0,TOS)"));
    WaitPLC(FunctionState,0,TOS);
    DIST(CC::LogUpper::Info("End RotateUnit"));
    return GetCmdState();
}
int CenterControl::GrindUnit(int32_t data)
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start GrindUnit"));
    DIST(CC::LogUpper::Debug("GrindUnit:OpenModbus()"));
    int ret=OpenModbus(cdata.Flexiv("ip"),cdata.Flexiv("port"));
    if (0!=ret)
    {
        DIST(CC::LogUpper::Error("GrindUnit:OpenModbus failure ({})",ret));
        DIST(CC::LogUpper::Debug("GrindUnit:SetPLC(Error,4)"));
        if (0==GetPLC(ErrorState)) SetPLC(Error,4);
    }
    DIST(CC::LogUpper::Debug("GrindUnit:SetPLC(Function,4)"));
    SetPLC(Function,4);
    DIST(CC::LogUpper::Debug("GrindUnit:WaitPLC(FunctionState,4,TOS)"));
    WaitPLC(FunctionState,4,TOS);
    DIST(CC::LogUpper::Debug("GrindUnit:SetPLC(ProgramNum,{})",data));
    SetPLC(ProgramNum,data);
    DIST(CC::LogUpper::Debug("GrindUnit:SetPLC(FlexivTrig,0)"));
    SetPLC(FlexivTrig,0);
    SleepMs(500);
    DIST(CC::LogUpper::Debug("GrindUnit:SetPLC(FlexivTrig,4)"));
    SetPLC(FlexivTrig,4);
    DIST(CC::LogUpper::Debug("GrindUnit:WaitPLC(FlexivState,4,TOS)"));
    WaitPLC(FlexivState,4,TOS);
    // 设备确认进入打磨态：开启采集会话（实际加工即将开始）
    {
        WOLIF::event::ProcessStateEvent se;
        se.source = "process";
        se.unit = "grind";
        se.state = 1; // RUNNING
        se.data = data; // 形参 data，即写入 PLC 的 ProgramNum，随会话落盘到文件头
        i_Event_Bus.publish(se.kTopic, se);
    }
    uint8_t sig = 0;
    auto non_line_points_datas = cdata.NonLinePointsDatas;
    auto iter = std::find(non_line_points_datas.begin(), non_line_points_datas.end() , data);
    bool non_line_points = iter != non_line_points_datas.end();
    if(IsRun){
        //flexiv data deal
        DIST(CC::LogUpper::Debug("GrindUnit:GetGrindTerminationSignal()"));
        WOLIF::strategy::GrindTerminationContext gt_ctx  {
            ref_pos,
            cdata.GrindTermination(data),
            error_correction_type,
            cdata.GrindOffset(data),
            cdata.GrindPosn(data),
            stop_state,
            &dplc,
            non_line_points
        };
        
        auto* strategy = WOLIF::strategy::GrindTerminationStrategyPool::instance().produce(data);
        if(strategy == nullptr){
            DIST(CC::LogUpper::Error("data = {} hasn ' t been registered", data));
            return GetCmdState();
        }
        sig = strategy->execute(gt_ctx);
        // sig = GetGrindTerminationSignal(ref_pos,
        //     cdata.GrindTermination(data),
        //     error_correction_type,
        //     cdata.GrindOffset(data),
        //     cdata.GrindPosn(data),
        //     stop_state,
        //     &dplc,
        //     non_line_points
        // );
    }
    if(sig == 3){
        //flexiv modbus connect error：采集会话按异常中止归档
        WOLIF::event::ProcessFinishedEvent fe;
        fe.source = "process";
        fe.success = false;
        fe.error_msg = "grind flexiv modbus connection error";
        i_Event_Bus.publish(fe.kTopic, fe);
        DIST(CC::LogUpper::Error("GrindUnit:SetPLC(FlexivTrig,0) Because Of The Connection Of Flexiv Happen Error"));
        SetPLC(FlexivTrig, 0);
        SleepMs(500);
        DIST(CC::LogUpper::Error("GrindUnit:SetPLC(FlexivTrig,2) Because Of The Connection Of Flexiv Happen Error"));
        SetPLC(FlexivTrig, 2);
        DIST(CC::LogUpper::Debug("GrindUnit:SetPLC(Error,4)"));
        if (0==GetPLC(ErrorState)) SetPLC(Error,4);
    }
    DIST(CC::LogUpper::Debug("GrindUnit:CloseModbus()"));
    CloseModbus();
    if (IsRun)
    {
        DIST(CC::LogUpper::Debug("GrindUnit:SetPLC(FlexivTrig,0)"));
        SetPLC(FlexivTrig,0);
        SleepMs(500);
        DIST(CC::LogUpper::Debug("GrindUnit:SetPLC(FlexivTrig,{})",sig));
        SetPLC(FlexivTrig,sig);
    }
    else
    {
        CC::LogUpper::Debug("GrindUnit:ForceSetPLC(FlexivTrig,0)");
        ForceSetPLC(FlexivTrig,0);
        SleepMs(500);
        CC::LogUpper::Debug("GrindUnit:ForceSetPLC(FlexivTrig,{})",sig);
        ForceSetPLC(FlexivTrig,sig);
    }

    DIST(CC::LogUpper::Debug("GrindUnit:WaitPLC(FlexivState,0,TOS)"));
    WaitPLC(FlexivState,0,TOS);
    DIST(CC::LogUpper::Debug("GrindUnit:SetPLC(ProgramNum,0)"));
    SetPLC(ProgramNum,0);
    DIST(CC::LogUpper::Debug("GrindUnit:SetPLC(Function,0)"));
    SetPLC(Function,0);
    DIST(CC::LogUpper::Debug("GrindUnit:WaitPLC(FunctionState,0,TOS)"));
    WaitPLC(FunctionState,0,TOS);
    // 打磨工艺收尾：正常结束采集会话（若已因异常中止，管理器内部幂等忽略）
    {
        WOLIF::event::ProcessStateEvent se;
        se.source = "process";
        se.unit = "grind";
        se.state = 0; // IDLE
        i_Event_Bus.publish(se.kTopic, se);
    }
    DIST(CC::LogUpper::Info("End GrindUnit"));
    return GetCmdState();
}
int CenterControl::CutUnit(int32_t data)
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start CutUnit"));
    DIST(CC::LogUpper::Debug("CutdUnit:OpenModbus()"));
    int ret=OpenModbus(cdata.Flexiv("ip"),cdata.Flexiv("port"));
    if (0!=ret)
    {
        DIST(CC::LogUpper::Error("CutdUnit:OpenModbus failure ({})",ret));
        DIST(CC::LogUpper::Debug("CutdUnit:SetPLC(Error,4)"));
        if (0==GetPLC(ErrorState)) SetPLC(Error,4);
    }
    DIST(CC::LogUpper::Debug("CutdUnit:SetPLC(Function,5)"));
    SetPLC(Function,5);
    DIST(CC::LogUpper::Debug("CutdUnit:WaitPLC(FunctionState,5,TOS)"));
    WaitPLC(FunctionState,5,TOS);
    DIST(CC::LogUpper::Debug("CutdUnit:SetPLC(ProgramNum,{})",data));
    SetPLC(ProgramNum,data);
    DIST(CC::LogUpper::Debug("CutdUnit:SetPLC(FlexivTrig,0)"));
    SetPLC(FlexivTrig,0);
    SleepMs(500);
    DIST(CC::LogUpper::Debug("CutdUnit:SetPLC(FlexivTrig,5)"));
    SetPLC(FlexivTrig,5);
    DIST(CC::LogUpper::Debug("CutdUnit:WaitPLC(FlexivState,5,TOS)"));
    WaitPLC(FlexivState,5,TOS);
    // 设备确认进入切削态：开启采集会话（实际加工即将开始）
    {
        WOLIF::event::ProcessStateEvent se;
        se.source = "process";
        se.unit = "cut";
        se.state = 1; // RUNNING
        se.data = data; // 形参 data，即写入 PLC 的 ProgramNum，随会话落盘到文件头
        i_Event_Bus.publish(se.kTopic, se);
    }
    //flexiv data deal
    uint8_t sig = 0;
    if(IsRun){
        DIST(CC::LogUpper::Debug("CutdUnit:GetCutTerminationSignal()"));
        sig = GetCutTerminationSignal(cdata.TerminationCondition("Force"),stop_state);
    }
    if(sig == 3){
        //flexiv modbus connect error：采集会话按异常中止归档
        WOLIF::event::ProcessFinishedEvent fe;
        fe.source = "process";
        fe.success = false;
        fe.error_msg = "cut flexiv modbus connection error";
        i_Event_Bus.publish(fe.kTopic, fe);
        DIST(CC::LogUpper::Error("GrindUnit:SetPLC(FlexivTrig,0) Because Of The Connection Of Flexiv Happen Error"));
        SetPLC(FlexivTrig, 0);
        SleepMs(500);
        DIST(CC::LogUpper::Error("GrindUnit:SetPLC(FlexivTrig,2) Because Of The Connection Of Flexiv Happen Error"));
        SetPLC(FlexivTrig, 2);
        DIST(CC::LogUpper::Debug("GrindUnit:SetPLC(Error,4)"));
        if (0==GetPLC(ErrorState)) SetPLC(Error,4);
    }
    DIST(CC::LogUpper::Debug("CutdUnit:CloseModbus()"));
    CloseModbus();
    if (IsRun)
    {
        DIST(CC::LogUpper::Debug("CutdUnit:SetPLC(FlexivTrig,0)"));
        SetPLC(FlexivTrig,0);
        SleepMs(500);
        DIST(CC::LogUpper::Debug("CutdUnit:SetPLC(FlexivTrig,{})",sig));
        SetPLC(FlexivTrig,sig);
    }
    else
    {
        CC::LogUpper::Debug("CutdUnit:ForceSetPLC(FlexivTrig,0)");
        ForceSetPLC(FlexivTrig,0);
        SleepMs(500);
        CC::LogUpper::Debug("CutdUnit:ForceSetPLC(FlexivTrig,{})",sig);
        ForceSetPLC(FlexivTrig,sig);
    }
    DIST(CC::LogUpper::Debug("CutdUnit:WaitPLC(FlexivState,0,TOS)"));
    WaitPLC(FlexivState,0,TOS);
    DIST(CC::LogUpper::Debug("CutdUnit:SetPLC(ProgramNum,0)"));
    SetPLC(ProgramNum,0);
    DIST(CC::LogUpper::Debug("CutdUnit:SetPLC(Function,0)"));
    SetPLC(Function,0);
    DIST(CC::LogUpper::Debug("CutdUnit:WaitPLC(FunctionState,0,TOS)"));
    WaitPLC(FunctionState,0,TOS);
    // 切削工艺收尾：正常结束采集会话（若已因异常中止，管理器内部幂等忽略）
    {
        WOLIF::event::ProcessStateEvent se;
        se.source = "process";
        se.unit = "cut";
        se.state = 0; // IDLE
        i_Event_Bus.publish(se.kTopic, se);
    }
    DIST(CC::LogUpper::Info("End CutUnit"));
    return GetCmdState();
}
int CenterControl::ToolChangUnit(int32_t data)
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start ToolChangUnit"));
    DIST(CC::LogUpper::Debug("ToolChangUnit:SetPLC(Function,6)"));
    SetPLC(Function,6);
    DIST(CC::LogUpper::Debug("ToolChangUnit:WaitPLC(FunctionState,6,TOS)"));
    WaitPLC(FunctionState,6,TOS);
    DIST(CC::LogUpper::Debug("ToolChangUnit:SetPLC(ProgramNum,{})",data));
    SetPLC(ProgramNum,data);    

    //
    do
    {
        DIST(CC::LogUpper::Debug("ToolChangUnit:tool.GetToolPos({}))",data));
        uint8_t pos=tool.GetToolPos(data);
        if (0==pos)
        {
            DIST(CC::LogUpper::Error("ToolChangUnit:tool.GetToolPos()=0)",pos));
            DIST(CC::LogUpper::Debug("ToolChangUnit:SetPLC(Error,8)"));
            if (0==GetPLC(ErrorState)) SetPLC(Error,8);
        }
        DIST(CC::LogUpper::Debug("ToolChangUnit:SetPLC(ProgramPos,{})",pos));
        SetPLC(ProgramPos,pos);    
        DIST(CC::LogUpper::Debug("ToolChangUnit:SetPLC(FlexivTrig,0)"));
        SetPLC(FlexivTrig,0);
        SleepMs(500);
        DIST(CC::LogUpper::Debug("ToolChangUnit:SetPLC(FlexivTrig,6)"));
        SetPLC(FlexivTrig,6);
        SleepMs(500);
        DIST(CC::LogUpper::Debug("ToolChangUnit:WaitPLC2(ToolPosState,1,2,TOS)"));
        WaitPLC2(ToolPosState,1,2,TOS);
    }while (IsRun && !IsPLC(ToolPosState,1));

    DIST(CC::LogUpper::Debug("ToolChangUnit:WaitPLC(FlexivState,6,TOS)"));
    WaitPLC(FlexivState,6,TOS);
    DIST(CC::LogUpper::Debug("ToolChangUnit:WaitPLC(FlexivState,0,TOS)"));
    WaitPLC(FlexivState,0,TOS);
    DIST(CC::LogUpper::Debug("ToolChangUnit:SetPLC(ProgramNum,0)"));
    SetPLC(ProgramNum,0); 
    DIST(CC::LogUpper::Debug("ToolChangUnit:SetPLC(ProgramPos,0)"));
    SetPLC(ProgramPos,0); 
    DIST(CC::LogUpper::Debug("ToolChangUnit:SetPLC(Function,0)"));
    SetPLC(Function,0);
    DIST(CC::LogUpper::Debug("ToolChangUnit:WaitPLC(FunctionState,0,TOS)"));
    WaitPLC(FunctionState,0,TOS);
    DIST(CC::LogUpper::Info("End ToolChangUnit"));
    return GetCmdState();
}
int CenterControl::ToolInspectionUnit(int32_t data,bool& is_change_tool)
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start ToolInspectionUnit"));
    DIST(CC::LogUpper::Debug("ToolInspectionUnit:SetPLC(Function,7)"));
    SetPLC(Function,7);
    DIST(CC::LogUpper::Debug("ToolInspectionUnit:WaitPLC(FunctionState,7,TOS)"));
    WaitPLC(FunctionState,7,TOS);
    DIST(CC::LogUpper::Debug("ToolInspectionUnit:SetPLC(ProgramNum,{})",data));
    SetPLC(ProgramNum,data);  
    DIST(CC::LogUpper::Debug("ToolInspectionUnit:SetPLC(FlexivTrig,0)"));
    SetPLC(FlexivTrig,0);
    SleepMs(500);
    DIST(CC::LogUpper::Debug("ToolInspectionUnit:SetPLC(FlexivTrig,7)"));
    SetPLC(FlexivTrig,7);
    DIST(CC::LogUpper::Debug("ToolInspectionUnit:WaitPLC(FlexivState,7,TOS)"));
    WaitPLC(FlexivState,7,TOS);
    DIST(CC::LogUpper::Debug("ToolInspectionUnit:WaitPLC2(FlexivState,0,1,TOS)"));
    WaitPLC2(FlexivState,0,1,TOS);
    if (IsPLC(FlexivState,0))
    {
        DIST(CC::LogUpper::Debug("ToolInspectionUnit:IsPLC(FlexivState,0)=false"));
        is_change_tool=false;
    }
    else
    {
        DIST(CC::LogUpper::Debug("ToolInspectionUnit:IsPLC(FlexivState,0)=true"));
        is_change_tool=true;
    }
    DIST(CC::LogUpper::Debug("ToolInspectionUnit:SetPLC(ProgramNum,0)"));
    SetPLC(ProgramNum,0);  
    DIST(CC::LogUpper::Debug("ToolInspectionUnit:SetPLC(Function,0)"));
    SetPLC(Function,0);
    DIST(CC::LogUpper::Debug("ToolInspectionUnit:WaitPLC(FunctionState,0,TOS)"));
    WaitPLC(FunctionState,0,TOS);
    DIST(CC::LogUpper::Info("End ToolInspectionUnit"));
    return GetCmdState();
}

int CenterControl::FlipWorkpieceUnit()
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start FlipWorkpieceUnit"));
    DIST(CC::LogUpper::Debug("FlipWorkpieceUnit:SetPLC(Function,8)"));
    SetPLC(Function,8);
    DIST(CC::LogUpper::Debug("FlipWorkpieceUnit:WaitPLC(FunctionState,8,TOS)"));
    WaitPLC(FunctionState,8,TOS);
    DIST(CC::LogUpper::Debug("FlipWorkpieceUnit: SetPLC(WorkTrig,8)"));
    SetPLC(WorkTrig,8);
    DIST(CC::LogUpper::Debug("FlipWorkpieceUnit: WaitPLC(WorkState,0,TOS)"));
    WaitPLC(WorkState,0,TOS);
    DIST(CC::LogUpper::Debug("FlipWorkpieceUnit:SetPLC(Function,0)"));
    SetPLC(Function,0);
    DIST(CC::LogUpper::Debug("FlipWorkpieceUnit:WaitPLC(FunctionState,0,TOS)"));
    WaitPLC(FunctionState,0,TOS);
    DIST(CC::LogUpper::Debug("FlipWorkpieceUnit: WaitPLC(WorkState,1,TOS)"));
    WaitPLC(WorkState,1,TOS);
    DIST(CC::LogUpper::Info("End FlipWorkpieceUnit"));
    return GetCmdState();
}

int CenterControl::FinishWorkpieceUnit()
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start FinishWorkpieceUnit"));
    DIST(CC::LogUpper::Debug("FinishWorkpieceUnit:SetPLC(Function,9)"));
    SetPLC(Function,9);
    DIST(CC::LogUpper::Debug("FinishWorkpieceUnit:WaitPLC(FunctionState,9,TOS)"));
    WaitPLC(FunctionState,9,TOS);
    DIST(CC::LogUpper::Debug("FinishWorkpieceUnit: SetPLC(WorkTrig,9)"));
    SetPLC(WorkTrig,9);
    DIST(CC::LogUpper::Debug("FinishWorkpieceUnit: WaitPLC(WorkState,0,TOS)"));
    WaitPLC(WorkState,0,TOS);
    DIST(CC::LogUpper::Debug("FinishWorkpieceUnit:SetPLC(Function,0)"));
    SetPLC(Function,0);
    DIST(CC::LogUpper::Debug("FinishWorkpieceUnit:WaitPLC(FunctionState,0,TOS)"));
    WaitPLC(FunctionState,0,TOS);
    DIST(CC::LogUpper::Info("End FinishWorkpieceUnit"));
    return GetCmdState();
}

int CenterControl::ErrorCorrectionUnit(int32_t data)
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start ErrorCorrectionUnit()"));
    DIST(CC::LogUpper::Debug("ErrorCorrectionUnit:SetPLC(Function,10)"));
    SetPLC(Function,10);
    DIST(CC::LogUpper::Debug("ErrorCorrectionUnit:WaitPLC(FunctionState,2,TOS)"));
    WaitPLC(FunctionState,10,TOS);
    DIST(CC::LogUpper::Debug("ErrorCorrectionUnit:SetPLC(AuboTpos,{})",abs(data)));
    SetPLC(AuboTpos,abs(data));
    DIST(CC::LogUpper::Debug("ErrorCorrectionUnit:WaitPLC(AuboState,{},TOS)",abs(data)));
    WaitPLC(AuboState,abs(data),TOS);
    //-------------------save data
    CC::LogUpper::Debug("ErrorCorrectionUnit: Save Data define start");
    std::vector<int> tmp;
    std::vector<int> tmp2;
    tmp.clear();
    tmp2.clear();
    int count=0;
    nlohmann::ordered_json tmp_data;
    std::vector<std::vector<int>> tmp_data2;
    std::vector<std::vector<int>> tmp_data3;
    CC::LogUpper::Debug("ErrorCorrectionUnit: Save Data define end");
    //-------------------
    DIST(CC::LogUpper::Debug("ErrorCorrectionUnit:GetLinkForErrorCorrection()"));
    if (data>0)
    {
        auto ir=GetLinkForErrorCorrection(cdata.LineScanProcessingIP,cdata.CalibrateCoordinatesData(data),cdata.CalibrateCoordinatesCutZone(data),abs(data),tmp,tmp2);
        DIST(CC::LogUpper::Debug("ErrorCorrectionUnit:GetLinkForErrorCorrection()={}",IMPRES(ir)));
        ref_pos=IMPVALUE(ir);
        error_correction_type=abs(data);
    }
    else
    {
        auto ir=GetLinkForHigh(cdata.LineScanProcessingIP,tmp,tmp2);
        DIST(CC::LogUpper::Debug("ErrorCorrectionUnit:GetLinkForErrorCorrection()={},{}",IMPRES(ir),IMPVALUE(ir)));
    }

    //-------------------save data
    if (!tmp.empty())
    {
        CC::LogUpper::Debug("ErrorCorrectionUnit: Save Data to json");
        tmp_data["Srlink"][std::to_string(count)]=tmp;
        tmp_data["SrlinkDeal"][std::to_string(count++)]=tmp2;
        tmp_data2.push_back(tmp);
        tmp_data3.push_back(tmp2);

        CC::LogUpper::Debug("ErrorCorrectionUnit: Save Data to file");
        std::string tm=get_system_time();
        std::string name="./tmp/SrlinkDataEC_"+tm+".json";
        cdata.SaveData(tmp_data,name);
        std::string name2="./tmp/SrlinkDataRawEC_"+tm+".csv";
        cdata.SaveData(tmp_data2,name2);
        std::string name3="./tmp/SrlinkDataDealEC_"+tm+".csv";
        cdata.SaveData(tmp_data3,name3);
    }

    DIST(CC::LogUpper::Debug("ErrorCorrectionUnit:SetPLC(AuboTpos,1)"));
    SetPLC(AuboTpos,1);
    DIST(CC::LogUpper::Debug("ErrorCorrectionUnit:WaitPLC(AuboState,1,TOS)"));
    WaitPLC(AuboState,1,TOS);  
    DIST(CC::LogUpper::Debug("PrecisionLocalization:SetPLC(Function,0)"));
    SetPLC(Function,0);
    DIST(CC::LogUpper::Debug("ErrorCorrectionUnit:WaitPLC(FunctionState,0,TOS)"));
    WaitPLC(FunctionState,0,TOS);
    DIST(CC::LogUpper::Info("End ErrorCorrectionUnit()"));
    return GetCmdState();
}

int CenterControl::ReplenishTool(int32_t data)
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start ReplenishTool"));

    DIST(CC::LogUpper::Debug("ReplenishTool:tool.ReplenishTool({})",data));
    tool.ReplenishTool((uint16_t)data);

    
    DIST(CC::LogUpper::Info("End ReplenishTool"));
    return 0;
}

int CenterControl::ClearTool(int32_t data)
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start ClearTool"));

    DIST(CC::LogUpper::Debug("ClearTool:tool.ClearTool({})",data));
    tool.ClearTool((uint16_t)data);

    
    DIST(CC::LogUpper::Info("End ClearTool"));
    return 0;
}

std::vector<std::vector<int>> CenterControl::GetToolInventory()
{
    return tool.GetToolInventory();
}

int CenterControl::FlexivTest()
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start FlexivTest"));
    DIST(CC::LogUpper::Debug("FlexivTest:OpenModbus()"));
    int ret=OpenModbus(cdata.Flexiv("ip"),cdata.Flexiv("port"));
    if (0!=ret)
    {
        DIST(CC::LogUpper::Error("FlexivTest:OpenModbus failure ({})",ret));
        return -1;
    }
    DIST(CC::LogUpper::Debug("FlexivTest:TestModbus()"));
    ret = TestModbus();
    DIST(CC::LogUpper::Debug("FlexivTest:TestModbus()={}",ret));
    DIST(CC::LogUpper::Debug("FlexivTest:CloseModbus()"));
    CloseModbus();
    DIST(CC::LogUpper::Info("End FlexivTest"));
    return 0;
}

int CenterControl::ProcessListTest()
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start ProcessListTest"));
    for (process_index=0;process_index<cdata.ProcessFlowNum && !IsWorkStop();process_index++)
    {
        DIST(CC::LogUpper::Info("ProcessListTest:ProcessFlowType({})",cdata.ProcessFlowType(process_index)));
        switch (cdata.ProcessFlowType(process_index))
        {
        case 1: 
            DIST(CC::LogUpper::Info("ProcessListTest:data:null"));
            break;
        case 2:
            DIST(CC::LogUpper::Info("ProcessListTest:data:null"));
            break;
        case 3:
            DIST(CC::LogUpper::Info("ProcessListTest:data:{}",cdata.ProcessFlowTypeData(process_index)));
            break;
        case 4:
            DIST(CC::LogUpper::Info("ProcessListTest:data:{}",cdata.ProcessFlowTypeData(process_index)));
            break;
        case 5:
            DIST(CC::LogUpper::Info("ProcessListTest:data:{}",cdata.ProcessFlowTypeData(process_index)));
            break; 
        case 6:
            DIST(CC::LogUpper::Info("ProcessListTest:data:{}",cdata.ProcessFlowTypeData(process_index)));
            break;
        case 7:
            DIST(CC::LogUpper::Info("ProcessListTest:data:{}",cdata.ProcessFlowTypeData(process_index)));
            break;
        case 8: 
            DIST(CC::LogUpper::Info("ProcessListTest:data:null"));
            break;
        case 9:
            DIST(CC::LogUpper::Info("ProcessListTest:data:null"));
            break;    
        }

    }

    DIST(CC::LogUpper::Info("End ProcessListTest"));
    return GetCmdState();
}


int CenterControl::ToolMagazineTest()
{
    if (!is_init) return 0;
    DIST(CC::LogUpper::Info("Start ToolMagazineTest"));
    DIST(CC::LogUpper::Info("ToolMagazineTest: tool.GetToolPos(1)"));
    int pos=tool.GetToolPos(1);
    DIST(CC::LogUpper::Info("ToolMagazineTest: tool.GetToolPos(1)={}",pos));

    DIST(CC::LogUpper::Info("ToolMagazineTest: tool.GetToolPos(2)"));
    pos=tool.GetToolPos(2);
    DIST(CC::LogUpper::Info("ToolMagazineTest: tool.GetToolPos(2)={}",pos));

    DIST(CC::LogUpper::Info("End ToolMagazineTest"));
    return 0;
}

int CenterControl::UpdateToolMagazine(){
    tool.InitToolMagazine();
    return 0;
}
int CenterControl::GetCutToolNum(std::vector<int>& data){
    if (!is_init)
        return 0;
    DIST(CC::LogUpper::Info("Start GetCutToolNum"));
    DIST(CC::LogUpper::Debug("GetCutToolNum:tool.GetCutToolNum()"));
    data = tool.GetCutTools();
    DIST(CC::LogUpper::Info("End GetCutToolNum"));
    return 0;
}
int CenterControl::GetGrindToolNum(std::vector<int>& data){

}
int CenterControl::SetAutoMotorPWM(int16_t pwm){
    auto_motor_pwm = pwm;
    return 0; 
}
int CenterControl::WriteManualMotorPWM(int16_t pwm){
    dplc.WriteMotorPWM(pwm); 
    return 0;
}

int CenterControl::TaskRun(int type,int param){
    return this->TaskRun(std::to_string(type), type, param);
}
int CenterControl::TaskRun(std::string id,int type,int param)

{
    if (GetError()||dplc.IsError()) 
    {
        CC::LogUpper::Warn("TaskRun: Device have error");
        return 0;
    }
    DIST(CC::LogUpper::Info("TaskRun: Part ID({})>>>>>start",id));
    int ret=0;
    state.store(type);
    switch (type)
    {
    case 0:
        ret=RunList(param);
        break;
    case 1:
        ret=CoarseLocalizationUnit(param);
        break;
    case 2:
        ret=PrecisionLocalizationUnit(param);
        break;
    case 3:
        ret=RotateUnit(param);
        break;
    case 4:
        ret=GrindUnit(param);
        break;
    case 5:
        ret=CutUnit(param);
        break;
    case 6:
        ret=ToolChangUnit(param);
        break;
    case 7:
        {
            bool is_change_tool=false;
            ret=ToolInspectionUnit(param,is_change_tool);
            if (is_change_tool&&0==ret)
            {
                ret=ToolChangUnit(param);
            }
        }
        break;
    case 8:
        ret=FlipWorkpieceUnit();
        break;
    case 9:
        ret=FinishWorkpieceUnit();
        break;
    case 10:
        ret=ErrorCorrectionUnit(param);
        break;
    }
    state.store(0xFF);
    DIST(CC::LogUpper::Info("TaskRun: Part ID({}), result:{} <<<<<end",id,GetCmdState()));
    return ret;
}

Config::SystemConfig* CenterControl::GetSystemConfig()
{
    return &cdata;
}

void CenterControl::poll_error()
{
    CC::LogUpper::Info("poll_error:dplc.Open()");
    while (true)
    {
        if (!dplc.Open(cdata.PLC("ip"),cdata.PLC("rack"),cdata.PLC("slot")))
        {
            CC::LogUpper::Error("poll_error:dplc.Open() failure");
            sleep(1);
            continue;
        }
        else
        {
            CC::LogUpper::Info("poll_error:dplc.Open() finish");
            CC::LogUpper::Debug("poll_error:SetPLC(Error,0)");
            SetPLC(Error,0);
            break;
        }
    }

    is_init.store(true);
    std::string last_unit; // B 兜底：记录最近一次打磨/切削工艺单元
    while (is_init)
    {
        usleep(200000);//200ms
        if (dplc.IsError())
        {
            error.store(0xFF);
            dplc.Close();
            // 链路断开：通知采集管理器启动断连计时（超时未恢复则异常中止会话）
            {
                WOLIF::event::DeviceOfflineEvent oe;
                oe.source = "poll_error";
                oe.device = "plc";
                oe.reason = "link error";
                i_Event_Bus.publish(oe.kTopic, oe);
            }
            if (3!=GetCmdState())
            {
                CC::LogUpper::Info("poll_error:SetCmd(3)");
                SetCmd(3);
            }
            CC::LogUpper::Info("poll_error: wait dplc.Open()");
            while (!dplc.Open(cdata.PLC("ip"),cdata.PLC("rack"),cdata.PLC("slot")) && is_init)
            {
                if (3!=GetCmdState())
                {
                    CC::LogUpper::Info("poll_error:SetCmd(3)");
                    SetCmd(3);
                }
                usleep(100000);
            }
            if (is_init)
            {
                CC::LogUpper::Info("poll_error:dplc.Open() finish");
                // 链路恢复：取消断连计时，会话若仍存活则继续
                WOLIF::event::DeviceOnlineEvent on;
                on.source = "poll_error";
                on.device = "plc";
                i_Event_Bus.publish(on.kTopic, on);
            }
        }
        else
        {
            uint8_t ret=dplc.ReadErrorState();
            error.store(ret);
            if ((ret>=1 && ret<=24)||41==ret)
            {
                if (0!=ret)
                {
                    if (3!=GetCmdState())
                    {
                        CC::LogUpper::Info("poll_error:SetCmd(3),error is {}",ret);
                        // 设备故障/急停：异常中止当前采集会话（仅故障首次生效时发一次）
                        WOLIF::event::EstopEvent ee;
                        ee.active = true;
                        ee.source = "plc";
                        i_Event_Bus.publish(ee.kTopic, ee);
                        SetCmd(3);
                        SetPLC(Error,0);
                    }
                }
            }

            // B 兜底：轮询 Function_state(DB1.DBB0) 与采集会话状态对账，
            // A 主工艺事件丢失时补发同一 ProcessStateEvent，管理器侧幂等去重。
            // 编码与工艺命令一致：4=打磨 5=切削 0=无任务；1/2/3 等不采集。
            uint8_t fs = dplc.ReadFunctionState();
            if (0xFF != fs)
            {
                const bool session_active =
                    static_cast<bool>(collection_mgr_) && collection_mgr_->isSessionActive();
                if (4 == fs || 5 == fs)
                {
                    const std::string unit = (4 == fs) ? "grind" : "cut";
                    last_unit = unit;
                    if (!session_active)
                    {
                        CC::LogUpper::Warn("poll_error: fallback process start (func_state={},unit={})", fs, unit);
                        WOLIF::event::ProcessStateEvent se;
                        se.source = "poll_error";
                        se.unit = unit;
                        se.state = 1;
                        i_Event_Bus.publish(se.kTopic, se);
                    }
                }
                else if (0 == fs)
                {
                    if (session_active && !last_unit.empty())
                    {
                        CC::LogUpper::Warn("poll_error: fallback process end (func_state=0,unit={})", last_unit);
                        WOLIF::event::ProcessStateEvent se;
                        se.source = "poll_error";
                        se.unit = last_unit;
                        se.state = 0;
                        i_Event_Bus.publish(se.kTopic, se);
                    }
                    last_unit.clear();
                }
            }
        }
    }
}

std::string CenterControl::get_system_time()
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

int CenterControl::GetMotorParams(std::map<std::string, double> &params)
{
    if (!is_init)
        return -1;
    // 检查dplc状态
    if (dplc.IsError())
    {
        return -1;
    }
    int ret = dplc.ReadMotorParams(params);
    if (0 != ret)
    {
        return ret;
    }
    return 0;
}