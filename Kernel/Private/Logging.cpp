#include "Kernel/Public/Logging/KernelLog.h"
#include <ntstrsafe.h>
#include <stdarg.h>

ARGUS_DEFINE_LOG_CATEGORY(LogDriver);
ARGUS_DEFINE_LOG_CATEGORY(LogWIntl);
ARGUS_DEFINE_LOG_CATEGORY(LogMinifilter);
ARGUS_DEFINE_LOG_CATEGORY(LogVolume);
ARGUS_DEFINE_LOG_CATEGORY(LogProcess);
ARGUS_DEFINE_LOG_CATEGORY(LogObject);
ARGUS_DEFINE_LOG_CATEGORY(LogImage);
ARGUS_DEFINE_LOG_CATEGORY(LogFile);
ARGUS_DEFINE_LOG_CATEGORY(LogSecurity);
ARGUS_DEFINE_LOG_CATEGORY(LogQueue);
ARGUS_DEFINE_LOG_CATEGORY(LogPerformance);
ARGUS_DEFINE_LOG_CATEGORY(LogDeviceControl);

namespace Argus::KernelLogging
{
	// One UTC sequence across all kernel categories, including concurrent workers.
	alignas(8) static volatile LONG64 Sequence = -1;

	void Write(const char* Category, ELogVerbosity Level, const char* Format, ...) noexcept
	{
		ULONG DebugLevel = DPFLTR_INFO_LEVEL;
		const char* Label = "";
		switch (Level)
		{
		case ELogVerbosity::Fatal:       DebugLevel = DPFLTR_ERROR_LEVEL; Label = "Fatal: "; break;
		case ELogVerbosity::Error:       DebugLevel = DPFLTR_ERROR_LEVEL; Label = "Error: "; break;
		case ELogVerbosity::Warning:     DebugLevel = DPFLTR_WARNING_LEVEL; Label = "Warning: "; break;
		case ELogVerbosity::Display:     Label = "Display: "; break;
		case ELogVerbosity::Log:         break;
		case ELogVerbosity::Verbose:     DebugLevel = DPFLTR_TRACE_LEVEL; Label = "Verbose: "; break;
		case ELogVerbosity::VeryVerbose: DebugLevel = DPFLTR_TRACE_LEVEL; Label = "VeryVerbose: "; break;
		}

		LARGE_INTEGER UtcTime{};
		KeQuerySystemTimePrecise(&UtcTime);
		TIME_FIELDS Fields{};
		RtlTimeToTimeFields(&UtcTime, &Fields);

		char Prefix[128]{};
		const NTSTATUS Status = RtlStringCchPrintfA(Prefix, RTL_NUMBER_OF(Prefix),
			"[%04d.%02d.%02d-%02d.%02d.%02d:%03d][%3I64u]%s: %s",
			Fields.Year, Fields.Month, Fields.Day, Fields.Hour, Fields.Minute, Fields.Second,
			Fields.Milliseconds, static_cast<ULONG64>(InterlockedIncrement64(&Sequence)), Category, Label);
		if (!NT_SUCCESS(Status))
		{
			return;
		}

		va_list Args;
		va_start(Args, Format);
		vDbgPrintExWithPrefix(Prefix, DPFLTR_IHVDRIVER_ID, DebugLevel, Format, Args);
		va_end(Args);
	}
}
