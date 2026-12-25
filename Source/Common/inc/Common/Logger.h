#pragma once
namespace YAPT
{
	enum class LogSeverity
	{
		LOG_INFO,
		LOG_WARNING,
		LOG_ERROR,
		LOG_CRITICAL_ERROR
	};

	void Log(LogSeverity severity, const char* formatStr, ...);
	
#define YAPT_LOG_DEBUG(message,...) YAPT::Log(YAPT::LogSeverity::LOG_INFO, message, ##__VA_ARGS__);
#define YAPT_LOG_WARNING(message,...) YAPT::Log(YAPT::LogSeverity::LOG_WARNING, message, ##__VA_ARGS__);
#define YAPT_LOG_ERROR(message,...) YAPT::Log(YAPT::LogSeverity::LOG_ERROR, message, ##__VA_ARGS__);
#define YAPT_LOG_FATAL_ERROR(message,...) YAPT::Log(YAPT::LogSeverity::LOG_CRITICAL_ERROR, message, ##__VA_ARGS__);

}

