#include <Common/Logger.h>
#include <iostream>
#include <string>
#include <cstdarg>
#include <cstdio>

#ifdef YAPT_WINDOWS
#include <windows.h>
#endif

namespace YAPT
{

	const char* logSeverityToString(LogSeverity severity)
	{
		switch (severity)
		{
		case LogSeverity::LOG_INFO:
			return "[INFO]: ";
		case LogSeverity::LOG_WARNING:
			return "[WARNING]: ";
		case LogSeverity::LOG_ERROR:
			return "[ERROR]: ";
		case LogSeverity::LOG_CRITICAL_ERROR:
			return "[CRITICAL ERROR]: ";
		default:
			return "";
		}
	}


	void Log(LogSeverity severity, const char* formatStr, ...)
	{
		std::string debugStr = logSeverityToString(severity);
		const size_t prefixLength = debugStr.size();

		va_list argumentList;
		va_start(argumentList, formatStr);

		va_list measureArgumentList;
		va_copy(measureArgumentList, argumentList);
		const int messageLength = vsnprintf(nullptr, 0, formatStr, measureArgumentList);
		va_end(measureArgumentList);

		if (messageLength >= 0)
		{
			debugStr.resize(prefixLength + messageLength);
			vsnprintf(&debugStr[prefixLength], size_t(messageLength) + 1, formatStr, argumentList);
		}
		else
		{
			//formatting failed, the format string is better than nothing
			debugStr += formatStr;
		}
		va_end(argumentList);

#ifdef YAPT_WINDOWS
		OutputDebugStringA(debugStr.c_str());
		OutputDebugStringA("\n");
		if (severity == LogSeverity::LOG_CRITICAL_ERROR)
		{
			__debugbreak();
		}
#else
		std::cout << debugStr.c_str() << std::endl;
#endif
	}
	
}
 