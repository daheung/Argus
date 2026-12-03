#include "Kernel/Private/Minifilter/Operation/WriteOperation.h"
#include "Kernel/Private/DriverContext.h"

namespace
{
	constexpr ULONG WriteContextTag = 'tWFk';
	using FWriteDescriptor = Argus::Minifilter::FWriteOperationDescriptor;

	// Evaluate on the pre-write thread so IoGetTopLevelIrp observes the request's I/O context.
	NODISCARD FORCEINLINE bool IsLogicalWriteCandidate(PFLT_CALLBACK_DATA CallbackData) noexcept
	{
		// Recording the agent's own audit writes would feed its log queue again.
		const bool bIsAgentIrp = GDriverContext->GetAgentState().IsAgentProcess(FltGetRequestorProcess(CallbackData));
		if (bIsAgentIrp)
		{
			return false;
		}

		if (CallbackData->RequestorMode == UserMode)
		{
			// User mode
			const bool bIsFastIo = FLT_IS_FASTIO_OPERATION(CallbackData) && !FLT_IS_IRP_OPERATION(CallbackData);
			if (!bIsFastIo)
			{
				const bool bIsPagingIo = FlagOn(CallbackData->Iopb->IrpFlags, IRP_PAGING_IO);
				if (bIsPagingIo)
				{
					return false;
				}

				const bool bIsGeneratedFromMinifilter = FlagOn(CallbackData->Flags, FLTFL_CALLBACK_DATA_GENERATED_IO);
				if (bIsGeneratedFromMinifilter)
				{
					return false;
				}

				const bool bIsMdlCompleteIo = FlagOn(CallbackData->Iopb->MinorFunction, IRP_MN_COMPLETE);
				if (bIsMdlCompleteIo)
				{
					return false;
				}

				const bool bIsReissued = FlagOn(CallbackData->Flags, FLTFL_CALLBACK_DATA_REISSUED_IO);
				if (bIsReissued)
				{
					return true;
				}
			}

			const PIRP TopLevelIrp = IoGetTopLevelIrp();
			CORE_CHECK(TopLevelIrp == nullptr);

			return TopLevelIrp == nullptr;
		}
		else
		{
			// Kernel mode
			return false;
		}
	}
}

FLT_PREOP_CALLBACK_STATUS FLTAPI FWriteOperation::OnPreOperationCallback(PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS Objects, PVOID* CompletionContext)
{
	*CompletionContext = nullptr;
	auto& Filter = GDriverContext->GetMinifilter();
	if (Filter.GetFilterMode() != EFilterMode::Passive || !IsLogicalWriteCandidate(Data))
	{
		return FLT_PREOP_SUCCESS_NO_CALLBACK;
	}

	FWriteDescriptor Record{};
	KeQuerySystemTimePrecise(&Record.ObservedAt);
	Record.RequestorPid	   = FltGetRequestorProcessId(Data);
	Record.RequestorTid	   = Data->Thread ? HandleToULong(PsGetThreadId(Data->Thread)) : 0;
	Record.ProcessorMode   = EProcessorMode::UserMode;
	Record.RequestedBytes  = Data->Iopb->Parameters.Write.Length;
	Record.ByteOffset	   = Data->Iopb->Parameters.Write.ByteOffset.QuadPart;
	Record.bIsFastIo	   = FLT_IS_FASTIO_OPERATION(Data);
	Record.bIsReissued	   = FLT_IS_IRP_OPERATION(Data) && FlagOn(Data->Flags, FLTFL_CALLBACK_DATA_REISSUED_IO);
	Record.bIsWriteThrough = BooleanFlagOn(Data->Iopb->OperationFlags, SL_WRITE_THROUGH);

	Argus::Minifilter::FMinifilterContext Context{};
	Filter.ReadStreamHandleContext(Objects, Context);
	Record.OperationId = Context.ContextId;

	auto* Pending = static_cast<FWriteDescriptor*>(ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(Record), WriteContextTag));
	if (Pending == nullptr)
	{
		if (!Record.bIsFastIo)
		{
			Filter.GetOperationContainer().PushAgentRecord<Argus::Minifilter::EOperation::Write>(MoveTemp(Record));
		}
		return FLT_PREOP_SUCCESS_NO_CALLBACK;
	}

	ConstructItem(Pending, MoveTemp(Record));
	*CompletionContext = Pending;
	return FLT_PREOP_SUCCESS_WITH_CALLBACK;
}

FLT_POSTOP_CALLBACK_STATUS FLTAPI FWriteOperation::OnPostOperationCallback(PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS, PVOID CompletionContext, FLT_POST_OPERATION_FLAGS Flags)
{
	auto* Record = static_cast<FWriteDescriptor*>(CompletionContext);
	if (!FlagOn(Flags, FLTFL_POST_OPERATION_DRAINING) &&
		!(Record->bIsFastIo && Data->IoStatus.Status == STATUS_FLT_DISALLOW_FAST_IO))
	{
		KeQuerySystemTimePrecise(&Record->CompletionObservedAt);
		Record->CompletionStatus.Status = Data->IoStatus.Status;
		Record->CompletionStatus.Information = Data->IoStatus.Information;
		Record->bIsCompletionWrite = true;
		GDriverContext->GetMinifilter().GetOperationContainer().PushAgentRecord<Argus::Minifilter::EOperation::Write>(MoveTemp(*Record));
	}

	DestructItem(Record);
	ExFreePoolWithTag(Record, WriteContextTag);
	return FLT_POSTOP_FINISHED_PROCESSING;
}
