#if defined(_KERNEL_MODE) && !defined(NDEBUG)
#include <ntddk.h>
#include <intrin.h>
#endif

#include "Core/Public/Misc/Assertion.h"

#if defined(_KERNEL_MODE) && !defined(NDEBUG)
CORE_C_API void BreakIfKernelDebuggerAttached(void)
{
	if (KeGetCurrentIrql() > APC_LEVEL || !KD_DEBUGGER_ENABLED || KdRefreshDebuggerNotPresent())
	{
		return;
	}

	__try
	{
		__nop();
		__debugbreak();
	}
	__except (GetExceptionCode() == STATUS_BREAKPOINT ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
	{
		// The debugger may detach between the presence check and the breakpoint.
	}
}
#endif

CORE_C_API void ReportAssertionFailure(const char* Expression, const char* Message, const char* File, int32 Line)
{
	CORE_UNREFERENCED_PARAMETER(Expression);
	CORE_UNREFERENCED_PARAMETER(Message);
	CORE_UNREFERENCED_PARAMETER(File);
	CORE_UNREFERENCED_PARAMETER(Line);
}


CORE_C_API void ReportAssertionFailureFmt(const char* Expression, const char* Message, const char* File, int32 Line, ...)
{
	CORE_UNREFERENCED_PARAMETER(Expression);
	CORE_UNREFERENCED_PARAMETER(Message);
	CORE_UNREFERENCED_PARAMETER(File);
	CORE_UNREFERENCED_PARAMETER(Line);
}
