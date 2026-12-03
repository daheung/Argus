#pragma once

#include "Kernel/Private/Minifilter/Container/OperationContainer.h"
#include "Kernel/Private/Minifilter/MinifilterTypes.h"

namespace Argus::Minifilter
{
	struct FWriteOperationDescriptor
	{
	public:
		/* Queue name used in diagnostics for WRITE records. */
		static constexpr const char* OperationName = "write";

	public:
		/* Stream-handle context ID shared with CREATE, or 0 if unavailable. Multiple writes can share this ID. */
		uint64 OperationId;

		/* Process ID returned by FltGetRequestorProcessId at pre-write, or 0 if unavailable. */
		uint32 RequestorPid;

		/* ID of the thread associated with the request at pre-write, or 0 if absent. */
		uint32 RequestorTid;

		/* Number of bytes requested in Parameters.Write.Length at pre-write. */
		uint32 RequestedBytes;

		/* Signed starting offset supplied in Parameters.Write.ByteOffset. */
		int64 ByteOffset;

		/* Pre-write observation time in UTC 100-nanosecond intervals since 1601-01-01. */
		LARGE_INTEGER ObservedAt;

		/* Post-write observation time on the same clock as ObservedAt. Valid when bIsCompletionWrite is set. */
		LARGE_INTEGER CompletionObservedAt;

		/* Post-write IoStatus.Status and IoStatus.Information. Valid when bIsCompletionWrite is set. On success, Information gives the bytes written. */
		FOperationIoStatus CompletionStatus;

		/* Requestor mode at pre-write. The current filter collects user-mode writes. */
		EProcessorMode ProcessorMode;

		/* Set when Filter Manager delivers the write through the fast I/O path. */
		bool bIsFastIo;

		/* Indicates IRP_PAGING_IO. The current filter skips paging writes, so collected records have this clear. */
		bool bIsPagingIo;

		/* Indicates FLTFL_CALLBACK_DATA_GENERATED_IO. The current filter skips generated requests, so collected records have this clear. */
		bool bIsMinifilterGeneratedIo;

		/* Set for an IRP explicitly reissued by a minifilter. An ordinary fast I/O fallback leaves this clear. */
		bool bIsReissued;

		/* Set when the write request carries SL_WRITE_THROUGH. */
		bool bIsWriteThrough;

		/* Set when PostWrite captures the completion time and result. A pre-write-only record leaves this clear. */
		bool bIsCompletionWrite;
	};
}

using FWriteOperationContainer = TConfiguredOperationContainer<
	Argus::Minifilter::FWriteOperationDescriptor,
	EPoolType::NonPaged, 
	EContainerLockType::Spinlock>;
