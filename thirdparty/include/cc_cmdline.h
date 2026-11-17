/*
 * igh_cmdline.h
 *
 *  Created on: Aug 29, 2021
 *      Author: hanbing
 */

#ifndef INCLUDE_CMDLINE_CC_CMDLINE_H_
#define INCLUDE_CMDLINE_CC_CMDLINE_H_
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <cmdline/cmdline.h>
namespace CC
{

class CCCmdLine
{
public:
	CCCmdLine()
	{
		cmd.add<std::string>("task",'t',"run,1,2,3,4,5,6,7,8,9,10,ret,flexiv_test,list_test,toolmaga_test",false, "run",cmdline::oneof<std::string>("run", "1","2","3","4","5","6","7","8","9","10","ret","flexiv_test","list_test","toolmaga_test"));
		cmd.add("step",'\0',"Use for debug");
		cmd.add<int>("log",'l',"log level,0:trace;1:debug;2:info;3:warn;4:err;5:critical;6:off",false, 2,cmdline::range(0, 6));
		cmd.add<int>("param",'p',"program nubmer 0 1,2,...",false, 0,cmdline::range(-2e17, 2e17));
	}
	virtual  ~CCCmdLine(){}


	void parse_cmd(int argc, char **argv)
	{
		cmd.parse_check(argc, argv);
	}

	std::string get_task()
	{
		return cmd.get<std::string>("task");
	}

	int get_log()
	{
		return cmd.get<int>("log");
	}

    bool get_step()
    {
        return cmd.exist("step");
    }

	int get_task_param()
	{
		return cmd.get<int>("param");
	}

private:
	cmdline::parser cmd;


};

}



#endif /* INCLUDE_CMDLINE_IGH_CMDLINE_H_ */
