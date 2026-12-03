#pragma once

#include "Core/Public/DeviceControl/DeviceControlTypes.h"
#include "Kernel/Private/Minifilter/Container/OperationContainer.h"
#include "Kernel/Private/Minifilter/MinifilterTypes.h"
#include "Kernel/Public/Containers/KrnlSpscCircularQueue.h"
#include "Kernel/Public/Containers/KrnlString.h"
#include "Kernel/Public/Misc/KernelTypes.h"

namespace Argus::Minifilter
{
	struct FCreateOperationDescriptor
	{
	public:
		/* Text label for the Create operation. */
		static constexpr const char* OperationName = "create";

	public:
		/* Stream-handle context ID used to correlate subsequent I/O with this Create, or zero if unavailable. */
		uint64 OperationId;

		/* Process ID of the Create requestor. */
		uint32 RequestorPid;
		
		/* Thread ID of the Create requestor, or zero when no thread is available. */
		uint32 RequestorTid;
		
		/* Processor mode of the requestor when it issued the Create. */
		EProcessorMode ProcessorMode;

		/* Pre-create observation time in 100-nanosecond intervals since 1601-01-01 UTC. */
		LARGE_INTEGER ObservedAt;

		/* Raw SL_* flags from the Create I/O parameter block. */
		uint8 OperationFlags;
		
		/* Requested FILE_SHARE_* flags for read, write, and delete access. */
		uint16 SharedAccess;
		
		/* File attributes supplied by the requestor. */
		uint16 Attribute;

		/* Requested action when the target exists or is missing, from the high byte of Create.Options. */
		uint32 Disposition;

		/* Requested access mask, or zero when the security context is absent. */
		ACCESS_MASK DesiredAccess;
		
		/* Minifilter decision for the pre-create callback. */
		FPreOperationDecision PreOperationDecision;

		/* Minifilter decision for the post-create callback. */
		FPostOperationDecision PostOperationDecision;

		/* Capture status of the pre-create volume name. */
		Argus::DeviceControl::EStringStatus VolumeNameStatus;

		/* Capture status of the pre-create opened path. */
		Argus::DeviceControl::EStringStatus FilePathNameStatus;

		/* Volume name captured before the Create completes. */
		FString<> VolumeName;

		/* Opened file path captured during pre-create. */
		FString<> FilePathName;

		/* Capture status of the post-create volume name. */
		Argus::DeviceControl::EStringStatus CompletionVolumeNameStatus;

		/* Capture status of the post-create normalized path. */
		Argus::DeviceControl::EStringStatus CompletionFilePathNameStatus;

		/* Volume name captured during post-create. */
		FString<> CompletionVolumeName;

		/* Normalized file path captured during post-create. */
		FString<> CompletionFilePathName;

		/* Reserved for counting internal Create attempts. */
		uint32 InternalAttemptedCount;

		/* Raw IoStatus.Information reported at Create completion. */
		uint64 CompletionInformation;

		/* NTSTATUS reported at Create completion. */
		NTSTATUS CompletionStatus;

		/* Whether the requestor selected alertable or nonalertable synchronous I/O. */
		bool bSynchronous;

		/* Whether the target must be a directory. */
		bool bDirectoryRequired;
		
		/* Whether the target must be a non-directory file. */
		bool bNonDirectoryRequired;
		
		/* Whether the requestor specified FILE_NO_INTERMEDIATE_BUFFERING. */
		bool bNonCached;
		
		/* Whether the requestor specified sequential-only access. */
		bool bSequential;
		
		/* Whether the requestor indicated random access. */
		bool bRandomAccess;
		
		/* Whether the requestor specified write-through I/O. */
		bool bWriteThrough;
		
		/* Whether the requestor specified deletion on close. */
		bool bDeleteOnClose;
		
		/* Whether the request identifies the target by file ID. */
		bool bOpenByFileId;
		
		/* Whether the request opens the reparse point itself. */
		bool bOpenReparsePoint;

	public:
		FCreateOperationDescriptor() noexcept
			: OperationId()
			, RequestorPid()
			, RequestorTid()
			, ProcessorMode{ EProcessorMode::Unknown }
			, ObservedAt()
			, OperationFlags()
			, SharedAccess()
			, Attribute()
			, Disposition()
			, DesiredAccess()
			, PreOperationDecision{}
			, PostOperationDecision{}
			, VolumeNameStatus{ DeviceControl::EStringStatus::NotApplicable }
			, FilePathNameStatus{ DeviceControl::EStringStatus::NotApplicable }
			, VolumeName{}
			, FilePathName{}
			, CompletionVolumeNameStatus{ DeviceControl::EStringStatus::NotApplicable }
			, CompletionFilePathNameStatus{ DeviceControl::EStringStatus::NotApplicable }
			, CompletionVolumeName{}
			, CompletionFilePathName{}
			, InternalAttemptedCount()
			, CompletionInformation()
			, CompletionStatus{ STATUS_UNSUCCESSFUL }
			, bSynchronous()
			, bDirectoryRequired()
			, bNonDirectoryRequired()
			, bNonCached()
			, bSequential()
			, bRandomAccess()
			, bWriteThrough()
			, bDeleteOnClose()
			, bOpenByFileId()
			, bOpenReparsePoint()
		{
		}
	};
}

using FCreateOperationContainer = TConfiguredOperationContainer<
	Argus::Minifilter::FCreateOperationDescriptor,
	EPoolType::Paged,
	EContainerLockType::Wait>;
