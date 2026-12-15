#include <PyBindingsCommon.h>

#include <windows.h>
#include <crtdbg.h>
#include <csignal>
#include <cstring>

namespace YAPT
{
	namespace
	{
		int s_failFastExitCode = 3;

		void writeToStderrAndDebugger(const char* message)
		{
			DWORD written = 0;
			WriteFile(GetStdHandle(STD_ERROR_HANDLE), message, (DWORD)strlen(message), &written, nullptr);
			OutputDebugStringA(message);
		}

		//TerminateProcess skips DLL detach and the atexit handlers, which deadlock when the failure is on a thread other than
		//the Python main thread
		[[noreturn]] void terminateNow()
		{
			TerminateProcess(GetCurrentProcess(), (UINT)s_failFastExitCode);
			for (;;)
			{
			}
		}

		void onAbort(int)
		{
			writeToStderrAndDebugger("YAPT: abort, terminating the process\n");
			terminateNow();
		}

		int __cdecl onCrtReport(int reportType, char* message, int*)
		{
			if (reportType == _CRT_WARN)
			{
				return FALSE;
			}
			writeToStderrAndDebugger(message != nullptr ? message : "YAPT: CRT error\n");
			terminateNow();
		}
	}

	class PyDebugModule
	{
	public:
		DECLARE_BINDING_CLASS(PyDebugModule);
	};

	DEFINE_BINDING_CLASS(PyDebugModule)

	BINDING_FUNC(PyDebugModule, m)
	{
		//for unattended runs: a failed assert, CRT error or abort on any thread ends the process right away with exitCode
		m.def("enableFailFastOnAssert", [](int exitCode)
			{
				s_failFastExitCode = exitCode;
				signal(SIGABRT, onAbort);
#ifdef _DEBUG
				_CrtSetReportHook2(_CRT_RPTHOOK_INSTALL, onCrtReport);
#endif
			}, pybind11::arg("exitCode") = 3);
	}
}
