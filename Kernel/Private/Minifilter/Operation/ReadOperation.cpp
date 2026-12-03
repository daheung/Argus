#include "Kernel/Private/Minifilter/Operation/ReadOperation.h"
#include "Kernel/Private/Minifilter/Minifilter.h"
#include "Kernel/Public/Misc/KernelMisc.h"

namespace
{
	constexpr uint32 ReadContextTag = 'dRFk';

	/**
	 * @brief Tests whether a pre-read callback may belong to a logical read initiated by a user-mode caller.
	 * @param CallbackData Filter Manager callback data for the current read.
	 * @pre Call on the pre-read callback thread so IoGetTopLevelIrp observes its I/O context.
	 * @return True for eligible user-mode fast I/O and non-paging read IRPs. Ordinary attempts
	 *         require a null TopLevelIrp; explicit reissues of eligible IRPs may retain a marker.
	 *
	 * @details A single user read can reach pre-read more than once and can trigger internal I/O.
	 *          Argus uses this predicate to keep attempts attributable to the user's logical read
	 *          eligible while excluding recognizable internal requests. A callback alone cannot
	 *          establish which API call initiated the read.
	 *
	 * - A user read can arrive as fast I/O or as a cached or noncached, non-paging IRP.
	 *   Post-read omits fast I/O completed with STATUS_FLT_DISALLOW_FAST_IO. The I/O manager's
	 *   IRP retry is independently eligible even when Argus never saw the preceding attempt.
	 *   Its callback does not distinguish ordinary fallback from a filter disallowing fast I/O.
	 * - A cache miss or read-ahead can cause a paging read. A mapped-file page fault can also
	 *   cause one without a preceding ReadFile call. Both are excluded, even with a null TopLevelIrp.
	 * - An upper minifilter can issue a non-paging scan read or explicitly reissue an IRP.
	 *   Exclude generated I/O even when reissued. Record an explicit reissue of an eligible
	 *   user request with bIsReissued set. Ordinary fast I/O fallback leaves this flag clear.
	 * - Skip IRP_MN_COMPLETE: MDL completion finishes an existing read.
	 * - A non-null TopLevelIrp indicates an existing thread I/O context. Only the FSP marker
	 *   explicitly denotes recursion. A worker handling derived work may have a null marker,
	 *   so this check alone cannot establish the originating caller or parent read.
	 * - Kernel-mode reads include direct driver requests and reads issued on behalf of an app.
	 *   Both are outside the current user-mode classification.
	 * - Repeated or concurrent reads on one file object can be independent. A duplicated handle
	 *   can share that object across processes. Handle counts, PID and TID cannot establish
	 *   parentage. Each request carries its own completion context.
	 */
	NODISCARD FORCEINLINE bool IsLogicalReadCandidate(PFLT_CALLBACK_DATA CallbackData) noexcept
	{
		if (CallbackData->RequestorMode == UserMode)
		{
			const bool bIsFastIo = FLT_IS_FASTIO_OPERATION(CallbackData);
			if (!bIsFastIo)
			{
				const bool bIsPagingIo = FLT_IS_IRP_OPERATION(CallbackData) && FlagOn(CallbackData->Iopb->IrpFlags, IRP_PAGING_IO);
				if (!FLT_IS_IRP_OPERATION(CallbackData) || bIsPagingIo)
				{
					return false;
				}

				const bool bIsMdlCompleteIo = FlagOn(CallbackData->Iopb->MinorFunction, IRP_MN_COMPLETE);
				if (bIsMdlCompleteIo)
				{
					return false;
				}

				const bool bIsGeneratedFromMinifilter = FlagOn(CallbackData->Flags, FLTFL_CALLBACK_DATA_GENERATED_IO);
				if (bIsGeneratedFromMinifilter)
				{
					return false;
				}

				// This flag denotes an explicit minifilter reissue. Ordinary fast I/O fallback
				// arrives as a new IRP and remains eligible under the user-read criteria.
				const bool bIsReissued = FlagOn(CallbackData->Flags, FLTFL_CALLBACK_DATA_REISSUED_IO);
				if (bIsReissued)
				{
					return true;
				}
			}

			// Argus assumes the initial read issued by a user-mode caller reaches pre-read
			// before a top-level I/O context is set on this thread. Apply that expectation
			// to both fast I/O and eligible IRPs, including an ordinary fast I/O fallback.
			// Break if a candidate still has a marker so its call path can be inspected.
			// A null marker alone cannot prove which caller initiated the logical read.
			const PIRP TopLevelIrp = IoGetTopLevelIrp();
			CORE_CHECK(TopLevelIrp == nullptr);

			return TopLevelIrp == nullptr;
		}
		else
		{
			// Skip kernel reads until kernel requestor criteria are defined.
			return false;
		}
	}

	Argus::Minifilter::FReadOperationDescriptor CreateDescriptor(PFLT_CALLBACK_DATA CallbackData) noexcept
	{
		Argus::Minifilter::FReadOperationDescriptor Descriptor{};
		KeQuerySystemTimePrecise(&Descriptor.ObservedAt);
		Descriptor.RequestorPid = FltGetRequestorProcessId(CallbackData);
		if (CallbackData->Thread != nullptr)
		{
			Descriptor.RequestorTid = HandleToULong(PsGetThreadId(CallbackData->Thread));
		}

		Descriptor.ProcessorMode = ProcessorModeFrom(CallbackData->RequestorMode);
		Descriptor.bIsFastIo = FLT_IS_FASTIO_OPERATION(CallbackData);
		Descriptor.bIsPagingIo = FLT_IS_IRP_OPERATION(CallbackData) && FlagOn(CallbackData->Iopb->IrpFlags, IRP_PAGING_IO);
		Descriptor.bIsMinifilterGeneratedIo = FLT_IS_IRP_OPERATION(CallbackData) && FlagOn(CallbackData->Flags, FLTFL_CALLBACK_DATA_GENERATED_IO);
		Descriptor.bIsReissued = FLT_IS_IRP_OPERATION(CallbackData) && FlagOn(CallbackData->Flags, FLTFL_CALLBACK_DATA_REISSUED_IO);
		const auto& Read = CallbackData->Iopb->Parameters.Read;
		Descriptor.RequestedBytes = Read.Length;
		Descriptor.ByteOffset = Read.ByteOffset.QuadPart;
		return Descriptor;
	}
}

FLT_PREOP_CALLBACK_STATUS FReadOperation::OnPreOperationCallback(FMinifilter& Filter, PFLT_CALLBACK_DATA CallbackData, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext) noexcept
{
	*CompletionContext = nullptr;

	const EFilterMode FilterMode = Filter.GetFilterMode();
	switch (FilterMode)
	{
	case EFilterMode::None:
	case EFilterMode::Pass:
		return FLT_PREOP_SUCCESS_NO_CALLBACK;
	case EFilterMode::Passive:
		return OnPreOperationFilterPassiveCallback(Filter, CallbackData, FltObjects, CompletionContext);
	case EFilterMode::Active:
		return OnPreOperationFilterActiveCallback(Filter, CallbackData, FltObjects, CompletionContext);
	default:
		return FLT_PREOP_SUCCESS_NO_CALLBACK;
	}
}

FLT_POSTOP_CALLBACK_STATUS FReadOperation::OnPostOperationCallback(FMinifilter& Filter, PFLT_CALLBACK_DATA CallbackData, PCFLT_RELATED_OBJECTS FltObjects, void* CompletionContext, FLT_POST_OPERATION_FLAGS Flags) noexcept
{
	CORE_UNREFERENCED_PARAMETER(FltObjects);
	
	auto* Descriptor = static_cast<Argus::Minifilter::FReadOperationDescriptor*>(CompletionContext);
	if (!FlagOn(Flags, FLTFL_POST_OPERATION_DRAINING) &&
		!(Descriptor->bIsFastIo && CallbackData->IoStatus.Status == STATUS_FLT_DISALLOW_FAST_IO))
	{
		KeQuerySystemTimePrecise(&Descriptor->CompletionObservedAt);
		Descriptor->CompletionStatus.Status = CallbackData->IoStatus.Status;
		Descriptor->CompletionStatus.Information = CallbackData->IoStatus.Information;
		Descriptor->bIsCompletionRead = true;
		Filter.GetOperationContainer().PushAgentRecord<Argus::Minifilter::EOperation::Read>(MoveTemp(*Descriptor));
	}

	DestructItem(Descriptor);
	ExFreePoolWithTag(Descriptor, ReadContextTag);
	return FLT_POSTOP_FINISHED_PROCESSING;
}

FLT_PREOP_CALLBACK_STATUS FReadOperation::OnPreOperationFilterPassiveCallback(FMinifilter& Filter, PFLT_CALLBACK_DATA CallbackData, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext) noexcept
{
	if (!IsLogicalReadCandidate(CallbackData))
	{
		return FLT_PREOP_SUCCESS_NO_CALLBACK;
	}

	Argus::Minifilter::FMinifilterContext Context{};
	Filter.ReadStreamHandleContext(FltObjects, Context);

	auto Descriptor = CreateDescriptor(CallbackData);
	Descriptor.OperationId = Context.ContextId;
	Descriptor.InternalObservedReadCount = 1;

	auto* Pending = static_cast<Argus::Minifilter::FReadOperationDescriptor*>(ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(Descriptor), ReadContextTag));
	if (Pending == nullptr)
	{
		// Fast I/O requires a completion status before it can be recorded.
		if (!Descriptor.bIsFastIo)
		{
			Filter.GetOperationContainer().PushAgentRecord<Argus::Minifilter::EOperation::Read>(MoveTemp(Descriptor));
		}
		return FLT_PREOP_SUCCESS_NO_CALLBACK;
	}

	ConstructItem(Pending, MoveTemp(Descriptor));
	*CompletionContext = Pending;
	return FLT_PREOP_SUCCESS_WITH_CALLBACK;
}

FLT_PREOP_CALLBACK_STATUS FReadOperation::OnPreOperationFilterActiveCallback(FMinifilter& Filter, PFLT_CALLBACK_DATA CallbackData, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext) noexcept
{
	CORE_UNREFERENCED_PARAMETER(Filter);
	CORE_UNREFERENCED_PARAMETER(CallbackData);
	CORE_UNREFERENCED_PARAMETER(FltObjects);
	CORE_UNREFERENCED_PARAMETER(CompletionContext);
	return FLT_PREOP_SUCCESS_NO_CALLBACK;
}
