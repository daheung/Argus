#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/Launch/AgentService.h"
#include "Agent/Private/Launch/AgentRuntime.h"
#include "Agent/Private/Logging/AgentLog.h"

namespace Argus::Agent
{
	constexpr WCHAR AgentServiceName[] = L"ArgusAgent";
	static std::atomic<HANDLE> GStopEvent{nullptr};
	static SERVICE_STATUS_HANDLE GServiceStatusHandle = nullptr;

	static void ReportServiceStatus(DWORD State, DWORD Error = NO_ERROR) noexcept
	{
		SERVICE_STATUS Status{};
		Status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
		Status.dwCurrentState = State;
		Status.dwControlsAccepted = State == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
		Status.dwWin32ExitCode = Error;
		Status.dwServiceSpecificExitCode = Error == ERROR_SERVICE_SPECIFIC_ERROR ? 1 : 0;
		Status.dwWaitHint = State == SERVICE_START_PENDING || State == SERVICE_STOP_PENDING ? 10000 : 0;
		SetServiceStatus(GServiceStatusHandle, &Status);
	}

	void ReportServiceRunning()
	{
		if (GServiceStatusHandle != nullptr)
		{
			ReportServiceStatus(SERVICE_RUNNING);
		}
	}

	static DWORD WINAPI HandleServiceControl(DWORD Control, DWORD, void*, void*)
	{
		if (Control == SERVICE_CONTROL_STOP || Control == SERVICE_CONTROL_SHUTDOWN)
		{
			const HANDLE StopEvent = GStopEvent.load();
			if (StopEvent != nullptr)
			{
				SetEvent(StopEvent);
			}
			return NO_ERROR;
		}
		return Control == SERVICE_CONTROL_INTERROGATE ? NO_ERROR : ERROR_CALL_NOT_IMPLEMENTED;
	}

	static void WINAPI ServiceMain(DWORD Argc, LPWSTR*)
	{
		GServiceStatusHandle = RegisterServiceCtrlHandlerExW(AgentServiceName, HandleServiceControl, nullptr);
		if (GServiceStatusHandle == nullptr)
		{
			return;
		}
		ReportServiceStatus(SERVICE_START_PENDING);
		if (!OpenServiceLog())
		{
			OutputDebugStringW(L"ArgusAgent: cannot open Agent.log or Agent.bin\n");
			ReportServiceStatus(SERVICE_STOPPED, ERROR_OPEN_FAILED);
			return;
		}
		const HANDLE StopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
		if (StopEvent == nullptr)
		{
			Log(stderr, 0, "ERROR", "service.start_failed", "reason=stop_event win32=%lu", GetLastError());
			ReportServiceStatus(SERVICE_STOPPED, ERROR_NOT_ENOUGH_MEMORY);
			CloseServiceLog();
			return;
		}
		GStopEvent.store(StopEvent);

		int Result = 1;
		if (Argc <= 1)
		{
			Result = RunAgent(StopEvent);
		}
		else
		{
			Log(stderr, 0, "ERROR", "service.invalid_arguments", "unexpected service start arguments");
		}
		if (Result == 0)
		{
			ReportServiceStatus(SERVICE_STOP_PENDING);
		}
		CloseServiceLog();
		ReportServiceStatus(SERVICE_STOPPED, Result == 0 && !HasServiceLogFailed() ? NO_ERROR : ERROR_SERVICE_SPECIFIC_ERROR);
		GStopEvent.store(nullptr);
		CloseHandle(StopEvent);
	}

	int RunService()
	{
		SERVICE_TABLE_ENTRYW Services[] = {{const_cast<LPWSTR>(AgentServiceName), ServiceMain}, {nullptr, nullptr}};
		return StartServiceCtrlDispatcherW(Services) ? 0 : 1;
	}
}
