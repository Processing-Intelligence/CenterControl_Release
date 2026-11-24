#ifndef CONTROL_INCLUDE_CC_LOG_UPPER_H
#define CONTROL_INCLUDE_CC_LOG_UPPER_H

#include <cctype>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "cc_log.h"
#include "spdlog/pattern_formatter.h"

namespace CC
{

// 自定义 pattern 标志 %L：输出大写级别名（TRACE/DEBUG/INFO/WARNING/ERROR/CRITICAL），
// 替代 spdlog 默认小写的 %l。定制代码放在业务层，thirdparty/cc_log.h 保持原样。
class UpperLevelFlagFormatter : public spdlog::custom_flag_formatter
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
		return spdlog::details::make_unique<UpperLevelFlagFormatter>();
	}
};

// 日志外观与 thirdparty 默认保持一致，仅级别字段改用大写标志 %L：
// [2026-11-24 10:00:00.000] [logger名] [INFO] 消息
inline std::unique_ptr<spdlog::pattern_formatter> makeUpperLevelPattern()
{
	auto formatter = spdlog::details::make_unique<spdlog::pattern_formatter>();
	formatter->add_flag<UpperLevelFlagFormatter>('L');
	formatter->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%n] [%L] %v");
	return formatter;
}

// 继承 thirdparty 的 CCLog：基类负责创建 rotating logger 与全部日志方法，
// 子类只隐藏 InitLog —— 待基类创建完成后，按注册名从 spdlog 全局 registry
// 取回文件 logger 加装大写 formatter，并同步设置控制台默认 logger。
// SetLevel/GetLevel/Trace/Debug/Info/Warn/Error/Critical 全部沿用基类实现。
class CCLogUpper : public CCLog
{
public:
	int InitLog(std::string log_name, std::string log_path)
	{
		const int rc = CCLog::InitLog(std::move(log_name), std::move(log_path));
		if (rc != 0)
		{
			return rc;
		}

		if (auto fileLogger = spdlog::get(kLoggerName))
		{
			fileLogger->set_formatter(makeUpperLevelPattern());
		}
		spdlog::set_formatter(makeUpperLevelPattern());
		return 0;
	}

	static CCLogUpper &instance()
	{
		static CCLogUpper s_instance;
		return s_instance;
	}

private:
	// 与 thirdparty/cc_log.h 中 rotating_logger_mt 使用的注册名保持一致
	static constexpr const char *kLoggerName = "--";
};

// 业务侧统一入口，签名与 thirdparty 的 CC::Log 对齐，仅替换底层单例类型
namespace LogUpper
{
inline int InitLog(std::string log_name, std::string log_path)
{
	return CCLogUpper::instance().InitLog(std::move(log_name), std::move(log_path));
}

inline void SetLevel(spdlog::level::level_enum log_level)
{
	CCLogUpper::instance().SetLevel(log_level);
}

inline uint8_t GetLevel()
{
	return CCLogUpper::instance().GetLevel();
}

template <typename... Args>
inline void Trace(fmt::format_string<Args...> fmt, Args &&...args)
{
	CCLogUpper::instance().Trace(fmt, std::forward<Args>(args)...);
}

template <typename... Args>
inline void Debug(fmt::format_string<Args...> fmt, Args &&...args)
{
	CCLogUpper::instance().Debug(fmt, std::forward<Args>(args)...);
}

template <typename... Args>
inline void Info(fmt::format_string<Args...> fmt, Args &&...args)
{
	CCLogUpper::instance().Info(fmt, std::forward<Args>(args)...);
}

template <typename... Args>
inline void Warn(fmt::format_string<Args...> fmt, Args &&...args)
{
	CCLogUpper::instance().Warn(fmt, std::forward<Args>(args)...);
}

template <typename... Args>
inline void Error(fmt::format_string<Args...> fmt, Args &&...args)
{
	CCLogUpper::instance().Error(fmt, std::forward<Args>(args)...);
}

template <typename... Args>
inline void Critical(fmt::format_string<Args...> fmt, Args &&...args)
{
	CCLogUpper::instance().Critical(fmt, std::forward<Args>(args)...);
}
} // namespace LogUpper

} // namespace CC

#endif // CONTROL_INCLUDE_CC_LOG_UPPER_H
