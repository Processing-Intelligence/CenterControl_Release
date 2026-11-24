
#include "CenterControlInterface.h"
#include "cc_cmdline.h"
#include "cc_log_upper.h"
int main (int argc, char *argv[])
{
    CC::CCCmdLine arg;
    arg.parse_cmd(argc,argv);

    CenterControl CC;
    if (!CC.Init(arg.get_log()))
    {
        CC::LogUpper::Error("CC.Init() failure");
        return 0;
    }
    if (arg.get_task()=="run")
    {
        CC.RunList(arg.get_task_param());
    }else if (arg.get_task()=="1")
    {
        CC.CoarseLocalizationUnit();
    }else if (arg.get_task()=="2")
    {
        CC.PrecisionLocalizationUnit(arg.get_task_param());
    }else if (arg.get_task()=="3")
    {
        CC.RotateUnit(arg.get_task_param());
    }else if (arg.get_task()=="4")
    {
        CC.GrindUnit(arg.get_task_param());
    }else if (arg.get_task()=="5")
    {
        CC.CutUnit(arg.get_task_param());
    }else if (arg.get_task()=="6")
    {
        CC.ToolChangUnit(arg.get_task_param());
    }else if (arg.get_task()=="7")
    {
        bool is_change_tool=false;
        CC.ToolInspectionUnit(arg.get_task_param(),is_change_tool);
    }else if (arg.get_task()=="8")
    {
        CC.FlipWorkpieceUnit();
    }else if (arg.get_task()=="9")
    {
        CC.FinishWorkpieceUnit();
    }else if (arg.get_task()=="10")
    {
        CC.ErrorCorrectionUnit(arg.get_task_param());
    }else if (arg.get_task()=="ret")
    {
        CC.ReplenishTool(arg.get_task_param());
    }
    else if (arg.get_task()=="flexiv_test")
    {
        CC.FlexivTest();
    }else if (arg.get_task()=="list_test")
    {
        CC.ProcessListTest();
    }else if (arg.get_task()=="toolmaga_test")
    {
        CC.ToolMagazineTest();
    }
    CC.Close();
    return 0;
}

