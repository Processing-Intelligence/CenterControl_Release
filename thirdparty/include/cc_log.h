/*
 * igh_log.h
 *
 *  Created on: Aug 31, 2021
 *      Author: hanbing
 */

#ifndef INCLUDE_cc_log_H_
#define INCLUDE_cc_log_H_
#include <memory>
#include <string>
#include <cctype>
#include "spdlog/spdlog.h"
#include "spdlog/async.h"
#include "spdlog/sinks/basic_file_sink.h"
#include "spdlog/sinks/rotating_file_sink.h"
#include "spdlog/logger.h"
#include "spdlog/pattern_formatter.h"

namespace CC
{

// 自定义 pattern 标志 %L：输出大写级别名（TRACE/DEBUG/INFO/WARNING/ERROR/CRITICAL），
// 替代 spdlog 默认小写的 %l
class UpperLevelFormatter : public spdlog::custom_flag_formatter
{
public:
	void format(const spdlog::details::log_msg &msg, const std::tm &/*tm_time*/,
	            spdlog::memory_buf_t &dest) override
	{
		const std::string name(spdlog::level::to_string_view(msg.level).data());
		for (char ch : name)
		{
			dest.push_back(static_cast<char>(
			    std::toupper(static_cast<unsigned char>(ch))));
		}
	}

	std::unique_ptr<spdlog::custom_flag_formatter> clone() const override
	{
		return spdlog::details::make_unique<UpperLevelFormatter>();
	}
};

// 构造带大写级别标志的 pattern formatter，保持原日志外观：
// [2026-11-24 10:00:00.000] [logger名] [INFO] 消息
inline std::unique_ptr<spdlog::pattern_formatter> makeUpperLevelPattern()
{
	auto formatter = spdlog::details::make_unique<spdlog::pattern_formatter>();
	formatter->add_flag<UpperLevelFormatter>('L');
	formatter->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%n] [%L] %v");
	return formatter;
}

class CCLog
{
public:
	CCLog()
	{
		_cc_log=NULL;
		_log_level=spdlog::level::debug;
	}
	virtual  ~CCLog(){}

	int InitLog(std::string log_name,std::string log_path)
	{
		if (NULL!=_cc_log)
		{
			return 0;
		}
		struct tm *cur_time;
		time_t local_time;
		time(&local_time);
		cur_time = localtime(&local_time);
		/* 通过时间命名日志文件 */
		char filename[200];
//		strftime(filename, 100, "_%Y_%m_%d_%H_%M_%S.log", cur_time);
		strftime(filename, 100, ".log", cur_time);
		/* log file name, does not contain file path */
		std::string log_file_name = log_path+log_name+std::string(filename);

		_cc_log = spdlog::rotating_logger_mt<spdlog::async_factory >("--", log_file_name,1024*1024*2,50);
		if (NULL==_cc_log)
		{
			return -1;
		}

		//_cc_log->set_pattern("%Y-%m-%d %H:%M:%S.%f [%l] [%@] %v"); // with timestamp, thread_id, filename and line number

		// 大写级别名（%L 自定义标志），文件 logger 与控制台默认 logger 使用同一 pattern
		_cc_log->set_formatter(makeUpperLevelPattern());
		spdlog::set_formatter(makeUpperLevelPattern());

		_cc_log->flush_on(spdlog::level::info);

		return 0;
	}
	void SetLevel(spdlog::level::level_enum log_level)
	{
		_log_level=log_level;
		spdlog::set_level(log_level);
		_cc_log->set_level(log_level);
	}
	uint8_t GetLevel()
	{
		return _log_level;
	}

	template<typename... Args>
	void Trace(fmt::format_string<Args...> fmt, Args &&...args)
	{
		//if (_log_level<=spdlog::level::debug)
		{
			spdlog::trace(fmt,args...);
		}

		_cc_log->trace(fmt,args...);
	}

	template<typename... Args>
	void Debug(fmt::format_string<Args...> fmt, Args &&...args)
	{
		//if (_log_level<=spdlog::level::debug)
		{
			spdlog::debug(fmt,args...);
		}
		_cc_log->debug(fmt,args...);
	}

	template<typename... Args>
	void Info(fmt::format_string<Args...> fmt, Args &&...args)
	{
		//if (_log_level<=spdlog::level::debug)
		{
			spdlog::info(fmt,args...);
		}
		_cc_log->info(fmt,args...);
	}

	template<typename... Args>
	void Warn(fmt::format_string<Args...> fmt, Args &&...args)
	{
		//if (_log_level<=spdlog::level::debug)
		{
			spdlog::warn(fmt,args...);
		}
		_cc_log->warn(fmt,args...);
	}

	template<typename... Args>
	void Error(fmt::format_string<Args...> fmt, Args &&...args)
	{
		//if (_log_level<=spdlog::level::debug)
		{
			spdlog::error(fmt,args...);
		}
		_cc_log->error(fmt,args...);
	}

	template<typename... Args>
	void Critical(fmt::format_string<Args...> fmt, Args &&...args)
	{
		//if (_log_level<=spdlog::level::debug)
		{
			spdlog::critical(fmt,args...);
		}
		_cc_log->critical(fmt,args...);
	}

	static CCLog &instance()
	{
	    static CCLog s_instance;
	    return s_instance;
	}

private:

	std::shared_ptr<spdlog::logger> _cc_log;

	spdlog::level::level_enum _log_level;

};

namespace Log
{
inline int InitLog(std::string log_name,std::string log_path)
{
	return CCLog::instance().InitLog(log_name,log_path);
}
inline void SetLevel(spdlog::level::level_enum log_level)
{
	CCLog::instance().SetLevel(log_level);
}
inline uint8_t GetLevel()
{
	return CCLog::instance().GetLevel();
}
template<typename... Args>
inline void Trace(fmt::format_string<Args...> fmt, Args &&...args)
{
	CCLog::instance().Trace(fmt,args...);
}

template<typename... Args>
inline void Debug(fmt::format_string<Args...> fmt, Args &&...args)
{
	CCLog::instance().Debug(fmt,args...);
}

template<typename... Args>
inline void Info(fmt::format_string<Args...> fmt, Args &&...args)
{
	CCLog::instance().Info(fmt,args...);
}

template<typename... Args>
inline void Warn(fmt::format_string<Args...> fmt, Args &&...args)
{
	CCLog::instance().Warn(fmt,args...);
}

template<typename... Args>
inline void Error(fmt::format_string<Args...> fmt, Args &&...args)
{
	CCLog::instance().Error(fmt,args...);
}

template<typename... Args>
inline void Critical(fmt::format_string<Args...> fmt, Args &&...args)
{
	CCLog::instance().Critical(fmt,args...);
}
}


}


#endif /* INCLUDE_cc_log_H_ */
