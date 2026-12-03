#pragma once

#include "Core/Public/Policy/FilePolicyTypes.h"
#include "Kernel/Private/Minifilter/Container/OperationContainer.h"
#include "Kernel/Private/Minifilter/MinifilterTypes.h"
#include "Kernel/Public/Containers/KrnlSpscCircularQueue.h"
#include "Kernel/Public/Containers/KrnlString.h"
#include "Kernel/Public/Misc/KernelTypes.h"

namespace Argus::Minifilter
{
	struct FReadOperationDescriptor
	{
	public:
		static constexpr const char* OperationName = "read";

	public:
		/* Stream-handle context ID shared with the matching CREATE, CLEANUP, and CLOSE operations. */
		uint64 OperationId;

		/* Identifier for this individual READ operation. */
		uint64 OperationReadId;

		/* Pre-read observation time in UTC 100-ns intervals since 1601-01-01. */
		LARGE_INTEGER ObservedAt;

		/* Post-read observation time; valid when bIsCompletionRead is true. */
		LARGE_INTEGER CompletionObservedAt;

		/* Process ID of the READ requestor. */
		uint32 RequestorPid;

		/* Thread ID of the READ requestor, or 0 when unavailable. */
		uint32 RequestorTid;

		/* Requestor mode reported for READ. */
		EProcessorMode ProcessorMode;

		/* Independent callback attributes. None identifies the originating API. */
		bool bIsFastIo;
		bool bIsPagingIo;
		bool bIsMinifilterGeneratedIo;
		bool bIsReissued; // Explicit minifilter IRP reissue; ordinary fast I/O fallback is unmarked.

		/* Path of the file targeted by READ, when available. */
		FString<EPoolType::NonPaged> FilePathName;

		/* Number of bytes requested by READ. */
		uint32 RequestedBytes;

		/* Starting byte offset supplied by the read request. */
		int64 ByteOffset;

		/* Minifilter decision recorded for pre-read. */
		FPreOperationDecision PreOperationDecision;

		/* Minifilter decision recorded for post-read. */
		FPostOperationDecision PostOperationDecision;

		/* Identity of the volume containing the target file; ValidFields identifies available values. */
		Argus::Policy::FVolumeDescriptor VolumeDescriptor;

		/* Whether the READ post-operation callback completed and supplied completion data. */
		bool bIsCompletionRead;

		/* READ completion NTSTATUS and IoStatus.Information; valid when bIsCompletionRead is true. */
		FOperationIoStatus CompletionStatus;

		/* Counts this observed read. TODO: Count derived reads only when their parent read is known.
		   Concurrent logical reads can share a stream-handle ContextId. */
		uint32 InternalObservedReadCount;

	public:
		FReadOperationDescriptor() noexcept
			: OperationId(0)
			, OperationReadId(0)
			, ObservedAt{}
			, CompletionObservedAt{}
			, RequestorPid(0)
			, RequestorTid(0)
			, ProcessorMode(EProcessorMode::Unknown)
			, bIsFastIo(false)
			, bIsPagingIo(false)
			, bIsMinifilterGeneratedIo(false)
			, bIsReissued(false)
			, FilePathName{}
			, RequestedBytes(0)
			, ByteOffset(0)
			, PreOperationDecision{}
			, PostOperationDecision{}
			, VolumeDescriptor{}
			, bIsCompletionRead(false)
			, CompletionStatus{}
			, InternalObservedReadCount(0)
		{
		}
	};
}

using FReadOperationContainer = TConfiguredOperationContainer<
	Argus::Minifilter::FReadOperationDescriptor,
	EPoolType::NonPaged,
	EContainerLockType::Spinlock>;
