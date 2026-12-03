#pragma once

#include <wdm.h>
#include <TraceLoggingProvider.h>

// Define ARGUS_DEFINE_KERNEL_TRACE_PROVIDER in one .cpp before including this header.
// Register the provider during driver initialization and unregister after writers stop.
#ifdef ARGUS_DEFINE_KERNEL_TRACE_PROVIDER
	TRACELOGGING_DEFINE_PROVIDER(GArgusKernelTrace, "Argus.Kernel",
		(0xc3becc1a, 0x9b32, 0x4cd9, 0x98, 0xf1, 0x7a, 0x5c, 0x8d, 0x36, 0x42, 0x11));
#else
	TRACELOGGING_DECLARE_PROVIDER(GArgusKernelTrace);
#endif

namespace Argus::Trace
{
	// Capture Num and totals under the queue lock, then emit after releasing it.
	inline void WriteQueueSnapshot(PCSTR QueueName, ULONG Num, ULONGLONG AcceptedTotal,
		ULONGLONG PoppedTotal, ULONGLONG DroppedTotal) noexcept
	{
		TraceLoggingWrite(GArgusKernelTrace, "QueueSnapshot",
			TraceLoggingLevel(4), // ETW informational level
			TraceLoggingKeyword(0x1),
			TraceLoggingString(QueueName, "Queue"),
			TraceLoggingUInt32(Num, "Num"),
			TraceLoggingUInt64(AcceptedTotal, "AcceptedTotal"),
			TraceLoggingUInt64(PoppedTotal, "PoppedTotal"),
			TraceLoggingUInt64(DroppedTotal, "DroppedTotal"));
	}
}
