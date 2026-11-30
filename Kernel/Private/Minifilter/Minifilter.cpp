#include "Kernel/Private/Minifilter/Minifilter.h"
#include "Kernel/Private/Minifilter/MinifilterTypes.h"
#include "Kernel/Private/Minifilter/Operation/CreateOperation.h"
#include "Kernel/Private/Minifilter/Operation/ReadOperation.h"
#include "Kernel/Private/Minifilter/Operation/CleanupOperation.h"
#include "Kernel/Private/Minifilter/Operation/CloseOperation.h"
#include "Kernel/Private/DriverContext.h"

#include <fltKernel.h>

namespace Driver
{
	NTSTATUS FLTAPI ArgusFilterUnload(FLT_FILTER_UNLOAD_FLAGS Flags);
}

namespace
{
	FLT_PREOP_CALLBACK_STATUS FLTAPI PrePassThrough(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		CORE_UNREFERENCED_PARAMETER(Data);
		CORE_UNREFERENCED_PARAMETER(FltObjects);
		*CompletionContext = nullptr;
		return FLT_PREOP_SUCCESS_NO_CALLBACK;
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreCreate(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return FCreateOperation::OnPreOperationCallback(
			GDriverContext->GetMinifilter(), Data, FltObjects, CompletionContext);
	}

	FLT_POSTOP_CALLBACK_STATUS FLTAPI PostCreate(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects,
		PVOID CompletionContext, FLT_POST_OPERATION_FLAGS Flags)
	{
		return FCreateOperation::OnPostOperationCallback(
			GDriverContext->GetMinifilter(), Data, FltObjects, CompletionContext, Flags);
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreRead(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return FReadOperation::OnPreOperationCallback(
			GDriverContext->GetMinifilter(), Data, FltObjects, CompletionContext);
	}

	FLT_POSTOP_CALLBACK_STATUS FLTAPI PostRead(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects,
		PVOID CompletionContext, FLT_POST_OPERATION_FLAGS Flags)
	{
		return FReadOperation::OnPostOperationCallback(
			GDriverContext->GetMinifilter(), Data, FltObjects, CompletionContext, Flags);
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreWrite(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return PrePassThrough(Data, FltObjects, CompletionContext);
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreQueryInformation(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return PrePassThrough(Data, FltObjects, CompletionContext);
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreSetInformation(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return PrePassThrough(Data, FltObjects, CompletionContext);
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreSetVolumeInformation(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		CORE_UNREFERENCED_PARAMETER(Data);
		CORE_UNREFERENCED_PARAMETER(FltObjects);
		*CompletionContext = nullptr;
		return FLT_PREOP_SYNCHRONIZE;
	}

	FLT_POSTOP_CALLBACK_STATUS FLTAPI PostSetVolumeInformation(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects,
		PVOID CompletionContext, FLT_POST_OPERATION_FLAGS Flags)
	{
		CORE_UNREFERENCED_PARAMETER(CompletionContext);
		if ((Flags & FLTFL_POST_OPERATION_DRAINING) == 0 && NT_SUCCESS(Data->IoStatus.Status))
		{
			GDriverContext->GetMinifilter().GetVolumeContext().RecordSetVolumeInformation(
				FltObjects, Data->Iopb->Parameters.SetVolumeInformation.FsInformationClass);
		}
		return FLT_POSTOP_FINISHED_PROCESSING;
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreDirectoryControl(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return PrePassThrough(Data, FltObjects, CompletionContext);
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreQuerySecurity(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return PrePassThrough(Data, FltObjects, CompletionContext);
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreSetSecurity(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return PrePassThrough(Data, FltObjects, CompletionContext);
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreQueryEa(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return PrePassThrough(Data, FltObjects, CompletionContext);
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreSetEa(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return PrePassThrough(Data, FltObjects, CompletionContext);
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreFileSystemControl(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return PrePassThrough(Data, FltObjects, CompletionContext);
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreCleanup(PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return FCleanupOperation::OnPreOperationCallback(GDriverContext->GetMinifilter(), Data, FltObjects, CompletionContext);
	}

	FLT_POSTOP_CALLBACK_STATUS FLTAPI PostCleanup(PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, void* CompletionContext, FLT_POST_OPERATION_FLAGS Flags)
	{
		return FCleanupOperation::OnPostOperationCallback(GDriverContext->GetMinifilter(), Data, FltObjects, CompletionContext, Flags);
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreClose(PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return FCloseOperation::OnPreOperationCallback(GDriverContext->GetMinifilter(), Data, FltObjects, CompletionContext);
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreFlushBuffers(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return PrePassThrough(Data, FltObjects, CompletionContext);
	}

	FLT_PREOP_CALLBACK_STATUS FLTAPI PreAcquireForSectionSynchronization(
		PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS FltObjects, PVOID* CompletionContext)
	{
		return PrePassThrough(Data, FltObjects, CompletionContext);
	}

	NTSTATUS InstanceSetup(
		PCFLT_RELATED_OBJECTS FltObjects, FLT_INSTANCE_SETUP_FLAGS Flags, 
		DEVICE_TYPE VolumeDeviceType, FLT_FILESYSTEM_TYPE VolumeFilesystemType
	) {
		CORE_UNREFERENCED_PARAMETER(Flags);

		if (VolumeFilesystemType != FLT_FSTYPE_NTFS)
		{
			return STATUS_FLT_DO_NOT_ATTACH;
		}

		return GDriverContext->GetMinifilter().GetVolumeContext().RegisterVolume(
			FltObjects->Instance, FltObjects->Volume,
			VolumeDeviceType, VolumeFilesystemType);
	}

	NTSTATUS InstanceQueryTeardown(PCFLT_RELATED_OBJECTS FltObjects, FLT_INSTANCE_QUERY_TEARDOWN_FLAGS Flags)
	{
		CORE_UNREFERENCED_PARAMETER(FltObjects);
		CORE_UNREFERENCED_PARAMETER(Flags);
		return STATUS_SUCCESS;
	}

	void InstanceTeardownStart(PCFLT_RELATED_OBJECTS FltObjects, FLT_INSTANCE_QUERY_TEARDOWN_FLAGS Flags)
	{
		CORE_UNREFERENCED_PARAMETER(FltObjects);
		CORE_UNREFERENCED_PARAMETER(Flags);
	}

	void InstanceTeardownComplete(PCFLT_RELATED_OBJECTS FltObjects, FLT_INSTANCE_QUERY_TEARDOWN_FLAGS Flags)
	{
		CORE_UNREFERENCED_PARAMETER(Flags);
		GDriverContext->GetMinifilter().GetVolumeContext().UnregisterVolume(FltObjects->Volume);
	}

	const FLT_OPERATION_REGISTRATION Operations[] =
	{
		{ IRP_MJ_CREATE				, 0, PreCreate, PostCreate },
		{ IRP_MJ_READ				, 0, PreRead, PostRead },
		{ IRP_MJ_WRITE				, 0, PreWrite, nullptr },
		{ IRP_MJ_QUERY_INFORMATION	, 0, PreQueryInformation, nullptr },
		{ IRP_MJ_SET_INFORMATION	, 0, PreSetInformation, nullptr },
		{ IRP_MJ_SET_VOLUME_INFORMATION, 0, PreSetVolumeInformation, PostSetVolumeInformation },
		{ IRP_MJ_DIRECTORY_CONTROL	, 0, PreDirectoryControl, nullptr },
		{ IRP_MJ_QUERY_SECURITY		, 0, PreQuerySecurity, nullptr },
		{ IRP_MJ_SET_SECURITY		, 0, PreSetSecurity, nullptr },
		{ IRP_MJ_QUERY_EA			, 0, PreQueryEa, nullptr },
		{ IRP_MJ_SET_EA				, 0, PreSetEa, nullptr },
		{ IRP_MJ_FILE_SYSTEM_CONTROL, 0, PreFileSystemControl, nullptr },
		{ IRP_MJ_CLEANUP			, 0, PreCleanup, PostCleanup },
		{ IRP_MJ_CLOSE				, 0, PreClose, nullptr },
		{ IRP_MJ_FLUSH_BUFFERS		, 0, PreFlushBuffers, nullptr },
		{ IRP_MJ_ACQUIRE_FOR_SECTION_SYNCHRONIZATION, 0, PreAcquireForSectionSynchronization, nullptr },
		{ IRP_MJ_OPERATION_END },
	};
	const FLT_CONTEXT_REGISTRATION Contexts[] =
	{
		{ FLT_STREAMHANDLE_CONTEXT, 0, nullptr, sizeof(Argus::Minifilter::FMinifilterContext), 'CtFk' },
		{ FLT_CONTEXT_END },
	};
	const FLT_REGISTRATION Registration =
	{
		sizeof(FLT_REGISTRATION),
		FLT_REGISTRATION_VERSION,
		FLTFL_REGISTRATION_SUPPORT_NPFS_MSFS,
		Contexts,
		Operations,
		Driver::ArgusFilterUnload,
		InstanceSetup,
		InstanceQueryTeardown,
		InstanceTeardownStart,
		InstanceTeardownComplete,		
	};
}

NTSTATUS FMinifilter::InitStart(PDRIVER_OBJECT DriverObject) noexcept
{
	if (bStartAttempted)
	{
		return STATUS_INVALID_DEVICE_STATE;
	}
	bStartAttempted = true;

	if (!FilterContainer.Initialize())
	{
		return STATUS_INSUFFICIENT_RESOURCES;
	}

	NTSTATUS Status = FltRegisterFilter(DriverObject, &Registration, &Filter);
	if (!NT_SUCCESS(Status))
	{
		return Status;
	}

	// FltRegisterFilter succeeded, so failure in FltStartFiltering must unregister Filter.
	FilterState.store(static_cast<uint32>(EFilterState::Registered), Atomic::EMemoryOrder::Release);
	FilterMode.store(static_cast<uint32>(EFilterMode::Pass), Atomic::EMemoryOrder::Release);

	Status = FltStartFiltering(Filter);
	if (!NT_SUCCESS(Status))
	{
		this->UnregisterFilter();
		return Status;
	}
	
	return Status;
}

void FMinifilter::UnregisterFilter() noexcept
{
	CORE_CHECK(KeGetCurrentIrql() <= APC_LEVEL);

	uint32 ExpectedState = static_cast<uint32>(EFilterState::Registered);
	if (!FilterState.compare_exchange_strong(ExpectedState, static_cast<uint32>(EFilterState::Unregistering), Atomic::EMemoryOrder::AcqRel))
	{
		if (ExpectedState == static_cast<uint32>(EFilterState::Unregistering))
		{
			KeWaitForSingleObject(&UnregisterComplete, Executive, KernelMode, FALSE, nullptr);
		}
		return;
	}

	CORE_CHECK(Filter != nullptr);
	FltUnregisterFilter(Filter);
	Filter = nullptr;

	FilterMode.store(static_cast<uint32>(EFilterMode::None), Atomic::EMemoryOrder::Release);
	FilterState.store(static_cast<uint32>(EFilterState::Unregistered), Atomic::EMemoryOrder::Release);
	KeSetEvent(&UnregisterComplete, IO_NO_INCREMENT, FALSE);
}

NTSTATUS FMinifilter::SetFilterMode(EFilterMode NewMode) noexcept
{
	if (NewMode == EFilterMode::None)
	{
		this->UnregisterFilter();
		return STATUS_SUCCESS;
	}
	if (GetFilterState() != EFilterState::Registered)
	{
		return STATUS_DEVICE_NOT_READY;
	}
	if (NewMode != EFilterMode::Pass &&
		NewMode != EFilterMode::Passive)
	{
		// File event collection and an enforcement policy are not wired yet.
		return STATUS_NOT_SUPPORTED;
	}

	FilterMode.store(static_cast<uint32>(NewMode), Atomic::EMemoryOrder::Release);
	if (GetFilterState() != EFilterState::Registered)
	{
		FilterMode.store(static_cast<uint32>(EFilterMode::None), Atomic::EMemoryOrder::Release);
		return STATUS_DEVICE_NOT_READY;
	}
	return STATUS_SUCCESS;
}

uint64 FMinifilter::AttachStreamHandleContext(PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS Objects, const Argus::Minifilter::FCreateOperationDescriptor& Descriptor) noexcept
{
	if (Objects == nullptr || Objects->FileObject == nullptr)
	{
		return 0;
	}
	if (!FltSupportsStreamHandleContexts(Objects->FileObject))
	{
		return 0;
	}

	PFLT_CONTEXT RawContext = nullptr;
	const NTSTATUS AllocateStatus = FltAllocateContext(Objects->Filter, FLT_STREAMHANDLE_CONTEXT, sizeof(Argus::Minifilter::FMinifilterContext), NonPagedPoolNx, &RawContext);
	if (!NT_SUCCESS(AllocateStatus))
	{
		return 0;
	}

	auto* Context = static_cast<Argus::Minifilter::FMinifilterContext*>(RawContext);
	RtlZeroMemory(Context, sizeof(*Context));

	Context->ContextId = static_cast<uint64>(NextOperationId.fetch_add(1, Atomic::EMemoryOrder::Acquire));
	Context->ContextProcessId = Descriptor.RequestorPid;
	Context->ContextCreatedAt = Descriptor.ObservedAt.QuadPart;

	PEPROCESS Process = FltGetRequestorProcess(Data);
	if (Process != nullptr)
	{
		Context->ContextProcessCreatedAt = PsGetProcessCreateTimeQuadPart(Process);
	}

	const NTSTATUS SetStatus = FltSetStreamHandleContext(Objects->Instance, Objects->FileObject, FLT_SET_CONTEXT_KEEP_IF_EXISTS, RawContext, nullptr);
	uint64 OperationId = NT_SUCCESS(SetStatus) ? Context->ContextId : 0;

	if (SetStatus == STATUS_FLT_CONTEXT_ALREADY_DEFINED)
	{
		PFLT_CONTEXT Existing = nullptr;
		const bool bGetContextSucceed = NT_SUCCESS(FltGetStreamHandleContext(Objects->Instance, Objects->FileObject, &Existing));
		if (bGetContextSucceed)
		{
			OperationId = static_cast<Argus::Minifilter::FMinifilterContext*>(Existing)->ContextId;
			FltReleaseContext(Existing);
		}
	}

	FltReleaseContext(RawContext);
	return OperationId;
}

NTSTATUS FMinifilter::ReadStreamHandleContext(PCFLT_RELATED_OBJECTS Objects, Argus::Minifilter::FMinifilterContext& OutContext) noexcept
{
	OutContext = {};

	if (Objects == nullptr || Objects->Instance == nullptr || Objects->FileObject == nullptr)
	{
		return STATUS_INVALID_PARAMETER;
	}

	PFLT_CONTEXT RawContext = nullptr;
	const NTSTATUS Status = FltGetStreamHandleContext(Objects->Instance, Objects->FileObject, &RawContext);
	if (!NT_SUCCESS(Status))
	{
		return Status;
	}

	OutContext = *static_cast<Argus::Minifilter::FMinifilterContext*>(RawContext);
	FltReleaseContext(RawContext);
	return STATUS_SUCCESS;
}

NTSTATUS FMinifilter::WriteStreamHandleContext(PCFLT_RELATED_OBJECTS Objects, const Argus::Minifilter::FMinifilterContext& InContext) noexcept
{
	if (Objects == nullptr || Objects->Filter == nullptr || Objects->Instance == nullptr || Objects->FileObject == nullptr)
	{
		return STATUS_INVALID_PARAMETER;
	}

	PFLT_CONTEXT RawContext = nullptr;
	const NTSTATUS AllocateStatus = FltAllocateContext(Objects->Filter, FLT_STREAMHANDLE_CONTEXT, sizeof(Argus::Minifilter::FMinifilterContext), NonPagedPoolNx, &RawContext);
	if (!NT_SUCCESS(AllocateStatus))
	{
		return AllocateStatus;
	}

	*static_cast<Argus::Minifilter::FMinifilterContext*>(RawContext) = InContext;

	const NTSTATUS SetStatus = FltSetStreamHandleContext(Objects->Instance, Objects->FileObject, FLT_SET_CONTEXT_REPLACE_IF_EXISTS, RawContext, nullptr);
	FltReleaseContext(RawContext);
	return SetStatus;
}
