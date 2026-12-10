#include "Core/Public/Security/ArgusIdentity.h"
#include "Kernel/Public/Misc/KernelDefines.h"
#if defined(DEBUG)
	#define ARGUS_DEFINE_KERNEL_TRACE_PROVIDER
	#include "Kernel/Public/Misc/KernelTrace.h"
#endif
#include "Kernel/Private/DriverContext.h"
#include "Kernel/Private/DeviceControl/DeviceControl.h"
#include "Kernel/Private/Logging.h"
#include "Kernel/Internal/Native/NtPlatform.h"

FDriverContext* GDriverContext = nullptr;

#if defined(DEBUG)

namespace
{
	constexpr ULONG SnapshotTag = 'nSgA';
	constexpr ACCESS_MASK ProcessQueryInformationAccess = 0x0400;

	struct FSnapshotEntry
	{
		HANDLE Value;
		SIZE_T HandleCount, PointerCount;
		ACCESS_MASK GrantedAccess;
		ULONG TypeIndex, Attributes, Reserved;
	};

	struct FHandleSnapshot
	{
		ULONG_PTR Count, Reserved;
		FSnapshotEntry Entries[1];
	};

	static_assert(sizeof(FSnapshotEntry) == 40 && FIELD_OFFSET(FHandleSnapshot, Entries) == 16);

	template <typename Query>
	NTSTATUS QuerySnapshotBuffer(ULONG Capacity, ULONG Limit, Query Read, void*& Buffer, ULONG& Used)
	{
		while (Capacity <= Limit)
		{
			void* data = ExAllocatePool2(POOL_FLAG_PAGED, Capacity, SnapshotTag);
			if (!data)
				return STATUS_INSUFFICIENT_RESOURCES;

			Used = 0;
			NTSTATUS status = Read(data, Capacity, &Used);
			if (NT_SUCCESS(status) && Used <= Capacity)
			{
				Buffer = data;
				return status;
			}
			ExFreePoolWithTag(data, SnapshotTag);
			if (NT_SUCCESS(status))
				return STATUS_DATA_ERROR;
			if (status != STATUS_INFO_LENGTH_MISMATCH && status != STATUS_BUFFER_TOO_SMALL &&
				status != STATUS_BUFFER_OVERFLOW)
				return status;
			Capacity = Used > Capacity * 2 ? Used : Capacity * 2;
		}
		return STATUS_INSUFFICIENT_RESOURCES;
	}

	void PrintSnapshotEntry(HANDLE ProcessHandle, ULONG Pid, const FSnapshotEntry& Entry)
	{
		HANDLE handle = nullptr;
		NTSTATUS status = ZwDuplicateObject(ProcessHandle, Entry.Value, NtCurrentProcess(),
			&handle, 0, OBJ_KERNEL_HANDLE, 0);
		const UNICODE_STRING unavailable = RTL_CONSTANT_STRING(L"<unavailable>");
		const UNICODE_STRING unnamed = RTL_CONSTANT_STRING(L"<unnamed>");
		const UNICODE_STRING fileType = RTL_CONSTANT_STRING(L"File");
		const UNICODE_STRING* type = &unavailable;
		const UNICODE_STRING* name = &unavailable;
		void* typeBuffer = nullptr;
		void* nameBuffer = nullptr;
		PFLT_FILE_NAME_INFORMATION fileName = nullptr;
		ULONG used = 0;
		if (NT_SUCCESS(status))
		{
			status = QuerySnapshotBuffer(512, 128 * 1024, [&](void* data, ULONG size, PULONG length)
			{
				return ZwQueryObject(handle, ObjectTypeInformation, data, size, length);
			}, typeBuffer, used);
		}
		if (NT_SUCCESS(status))
		{
			type = &static_cast<PPUBLIC_OBJECT_TYPE_INFORMATION>(typeBuffer)->TypeName;
			if (RtlEqualUnicodeString(type, &fileType, FALSE))
			{
				// Keep the synchronous registration path from issuing file name I/O.
				PVOID file = nullptr;
				status = ObReferenceObjectByHandle(handle, 0, *IoFileObjectType, KernelMode, &file, nullptr);
				if (NT_SUCCESS(status))
				{
					status = FltGetFileNameInformationUnsafe(static_cast<PFILE_OBJECT>(file), nullptr,
						FLT_FILE_NAME_OPENED | FLT_FILE_NAME_QUERY_CACHE_ONLY, &fileName);
					if (NT_SUCCESS(status))
						name = &fileName->Name;
					ObDereferenceObject(file);
				}
			}
			else
			{
				constexpr auto ObjectNameClass = static_cast<OBJECT_INFORMATION_CLASS>(1);
				status = QuerySnapshotBuffer(512, 128 * 1024, [&](void* data, ULONG size, PULONG length)
				{
					return ZwQueryObject(handle, ObjectNameClass, data, size, length);
				}, nameBuffer, used);
				if (NT_SUCCESS(status))
					name = &static_cast<POBJECT_NAME_INFORMATION>(nameBuffer)->Name;
			}
		}
		DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
			"[Argus] pid=%lu handle=0x%Ix typeIndex=%lu access=0x%08lX status=0x%08X type=%wZ name=%wZ\n",
			Pid, reinterpret_cast<ULONG_PTR>(Entry.Value), Entry.TypeIndex, Entry.GrantedAccess,
			static_cast<ULONG>(status), type, name->Length ? name : &unnamed);
		if (fileName) FltReleaseFileNameInformation(fileName);
		if (nameBuffer) ExFreePoolWithTag(nameBuffer, SnapshotTag);
		if (typeBuffer) ExFreePoolWithTag(typeBuffer, SnapshotTag);
		if (handle) ZwClose(handle);
	}

}

namespace Driver
{
	_IRQL_requires_(PASSIVE_LEVEL)
	NTSTATUS PrintDebugAgentSnapshot(PEPROCESS process)
	{
		const ULONG Pid = HandleToULong(PsGetProcessId(process));

		PUNICODE_STRING image = nullptr;
		const NTSTATUS imageStatus = SeLocateProcessImageName(process, &image);
		if (NT_SUCCESS(imageStatus))
		{
			DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, "[Argus] pid=%lu image=%wZ\n", Pid, image);
			ExFreePool(image);
		}
		else
			DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL, "[Argus] pid=%lu imageStatus=0x%08X\n",
				Pid, static_cast<ULONG>(imageStatus));

		HANDLE handle = nullptr;
		NTSTATUS status = ObOpenObjectByPointer(process, OBJ_KERNEL_HANDLE | OBJ_FORCE_ACCESS_CHECK, nullptr,
			ProcessQueryInformationAccess | PROCESS_DUP_HANDLE, *PsProcessType, KernelMode, &handle);
		if (!NT_SUCCESS(status))
			return status;

		void* buffer = nullptr;
		ULONG used = 0;
		status = QuerySnapshotBuffer(32 * 1024, 16 * 1024 * 1024, [&](void* data, ULONG size, PULONG length)
		{
			return ZwQueryInformationProcess(handle, ProcessHandleInformation, data, size, length);
		}, buffer, used);
		if (NT_SUCCESS(status))
		{
			const auto* snapshot = static_cast<const FHandleSnapshot*>(buffer);
			const ULONG header = FIELD_OFFSET(FHandleSnapshot, Entries);
			if (used < header || snapshot->Count > (used - header) / sizeof(FSnapshotEntry))
				status = STATUS_DATA_ERROR;
			else
			{
				DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, "[Argus] pid=%lu handles=%Iu\n", Pid, snapshot->Count);
				for (SIZE_T i = 0; i < snapshot->Count; ++i)
					PrintSnapshotEntry(handle, Pid, snapshot->Entries[i]);
			}
			ExFreePoolWithTag(buffer, SnapshotTag);
		}
		ZwClose(handle);
		return status;
	}
}

void NTAPI FDriverContext::SampleOperationQueues(void* Context) noexcept
{
	auto& Driver = *static_cast<FDriverContext*>(Context);
	auto& Queues = Driver.GetMinifilter().GetOperationContainer();
	using Argus::Minifilter::EOperation;
	LARGE_INTEGER Interval;
	Interval.QuadPart = -10'000'000; // One second in relative 100 ns units.
	while (KeWaitForSingleObject(&Driver.QueueSamplerStop, Executive, KernelMode, FALSE, &Interval) == STATUS_TIMEOUT)
	{
		if (TraceLoggingProviderEnabled(GArgusKernelTrace, 4, 0x1))
		{
			Queues.Get<EOperation::Create>().WriteQueueSnapshot();
			Queues.Get<EOperation::Cleanup>().WriteQueueSnapshot();
			Queues.Get<EOperation::Close>().WriteQueueSnapshot();
			Queues.Get<EOperation::Read>().WriteQueueSnapshot();
			Queues.Get<EOperation::Write>().WriteQueueSnapshot();
		}
	}
	PsTerminateSystemThread(STATUS_SUCCESS);
}
#endif

static void HandleProcessNotifyRoutineFunc(PEPROCESS Process, HANDLE ProcessId, PPS_CREATE_NOTIFY_INFO CreateInfo)
{
	const bool bIsCreateNotify = CreateInfo != nullptr;
	if (bIsCreateNotify)
	{
		Argus::Notify::FProcessNotifyPolicy ProcessPolicy;

		// Inspect the creation request and apply policy changes first.
		// FProcessCallback can reject creation through CreateInfo->CreationStatus.
		GDriverContext->GetProcessCallback().OnProcessCreateNotify(Process, ProcessId, CreateInfo, ProcessPolicy);
	
		// Forward the request to the Agent even if creation was rejected.
		GDriverContext->GetProcessNotifyQueue().OnProcessCreateNotify(Process, ProcessId, CreateInfo, ProcessPolicy);
	}
	else
	{
		// Process exit cannot be rejected; use this callback for policy cleanup.
		GDriverContext->GetProcessCallback().OnProcessExitNotify(Process, ProcessId);


		// Clear the Agent registration if the exiting process is the Agent.
		GDriverContext->GetAgentState().OnProcessExit(Process);

		// Forward the exit notification to the user-mode Agent.
		GDriverContext->GetProcessNotifyQueue().OnProcessExitNotify(Process, ProcessId);
	}
}

static void HandleThreadNotifyRoutineFunc(HANDLE ProcessId, HANDLE ThreadId, BOOLEAN bCreate)
{
	const bool bIsCreateNotify = bCreate;
	if (bIsCreateNotify)
	{
		GDriverContext->GetThreadNotifyQueue().OnThreadCreateNotify(ProcessId, ThreadId);
	}
	else
	{
		GDriverContext->GetThreadNotifyQueue().OnThreadExitNotify(ProcessId, ThreadId);
	}
}

static void HandleImageNotifyRoutineFunc(PUNICODE_STRING FullImageName, HANDLE ProcessId, PIMAGE_INFO ImageInfo)
{
	PEPROCESS Process = nullptr;
	if (ProcessId && !ImageInfo->SystemModeImage && NT_SUCCESS(PsLookupProcessByProcessId(ProcessId, &Process)))
	{
		FSecurityImageCreateView View{};
		View.Actor = FSecurityProcessView::FromObject(Process);
		View.ImagePath = FullImageName;
		View.ImageInfo = ImageInfo;
		if (ImageInfo->ExtendedInfoPresent)
		{
			View.FileObject = CONTAINING_RECORD(ImageInfo, IMAGE_INFO_EX, ImageInfo)->FileObject;
		}

		GDriverContext->GetSecurityManager().Execute(View);
		ObDereferenceObject(Process);
	}

	GDriverContext->GetImageNotifyQueue().OnImageNotify(FullImageName, ProcessId, ImageInfo);
}

static OB_PREOP_CALLBACK_STATUS HandlePreObjectOperationFunc(void* RegistrationContext, POB_PRE_OPERATION_INFORMATION Info)
{
	auto* Context = static_cast<FDriverContext*>(RegistrationContext);
	ACCESS_MASK* DesiredAccess = nullptr;
	if (Info != nullptr && !Info->KernelHandle && Info->Parameters != nullptr)
	{
		switch (Info->Operation)
		{
		case OB_OPERATION_HANDLE_CREATE:
			DesiredAccess = &Info->Parameters->CreateHandleInformation.DesiredAccess;
			break;
		case OB_OPERATION_HANDLE_DUPLICATE:
			DesiredAccess = &Info->Parameters->DuplicateHandleInformation.DesiredAccess;
			break;
		default:
			break;
		}
	}
	const ACCESS_MASK DesiredAccessBeforePolicy = DesiredAccess != nullptr ? *DesiredAccess : 0;

	OB_PREOP_CALLBACK_STATUS Status = Context->GetObjectCallback().OnPreOperationCallback(RegistrationContext, Info);

	if (DesiredAccess != nullptr)
	{
		Context->GetObjectOperationNotifyQueue().OnPreOperation(Info, DesiredAccessBeforePolicy);
	}

	return Status;
}

static void HandlePostObjectOperationFunc(void* RegistrationContext, POB_POST_OPERATION_INFORMATION Info)
{
	auto* Context = static_cast<FDriverContext*>(RegistrationContext);

	Context->GetObjectCallback().OnPostOperationCallback(RegistrationContext, Info);

	Context->GetObjectOperationNotifyQueue().OnPostOperation(Info);
}


static NTSTATUS HandleRegistryCallbackFunc(void* Context, void* ArgumentA, void* ArgumentB)
{
	auto* DriverContext = static_cast<FDriverContext*>(Context);
	if (DriverContext == nullptr)
	{
		return STATUS_SUCCESS;
	}

	const NTSTATUS CallbackStatus = DriverContext->GetRegistryCallback().HandleRegistryCallback(*DriverContext, ArgumentA, ArgumentB);

	DriverContext->GetRegistryNotifyQueue().OnRegistryNotify(CallbackStatus, Context, ArgumentA, ArgumentB);
	
	return CallbackStatus;
}

NTSTATUS FDriverContext::InitializeContext(PDRIVER_OBJECT InDriverObject, PUNICODE_STRING RegistryPath) noexcept
{
	CORE_UNREFERENCED_PARAMETER(RegistryPath);
	this->DriverObject = InDriverObject;
	WIntlDynamic.Init();
	return STATUS_SUCCESS;
}

NTSTATUS FDriverContext::InitializeCallbacks(PDRIVER_OBJECT InDriverObject, PUNICODE_STRING RegistryPath) noexcept
{
	CORE_UNREFERENCED_PARAMETER(RegistryPath);

	NTSTATUS Status = STATUS_SUCCESS;
	
	Status = PsSetCreateProcessNotifyRoutineEx(HandleProcessNotifyRoutineFunc, false);
	if (!NT_SUCCESS(Status))
	{
		return Status;
	}
	this->bProcessNotifyRegistered = true;

	Status = PsSetCreateThreadNotifyRoutine(HandleThreadNotifyRoutineFunc);
	if (!NT_SUCCESS(Status))
	{
		return Status;
	}
	this->bThreadNotifyRegistered = true;

	Status = PsSetLoadImageNotifyRoutine(HandleImageNotifyRoutineFunc);
	if (!NT_SUCCESS(Status))
	{
		return Status;
	}
	this->bImageNotifyRegistered = true;

	OB_OPERATION_REGISTRATION Operations[] = {
		{
			PsProcessType,
			OB_OPERATION_HANDLE_CREATE | OB_OPERATION_HANDLE_DUPLICATE,
			HandlePreObjectOperationFunc, HandlePostObjectOperationFunc
		},
		{
			PsThreadType,
			OB_OPERATION_HANDLE_CREATE | OB_OPERATION_HANDLE_DUPLICATE,
			HandlePreObjectOperationFunc, HandlePostObjectOperationFunc
		}
	};
	OB_CALLBACK_REGISTRATION Registration = {
		OB_FLT_REGISTRATION_VERSION,
		static_cast<USHORT>(RTL_NUMBER_OF(Operations)),
		RTL_CONSTANT_STRING(L"12345.12345"),
		this,
		Operations
	};
	PVOID RegistrationHandle = nullptr;
	Status = ObRegisterCallbacks(&Registration, &RegistrationHandle);
	if (!NT_SUCCESS(Status))
	{
		return Status;
	}
	this->ObCallbackRegistrationHandle = RegistrationHandle;

	LARGE_INTEGER RegistryCookie{};
	UNICODE_STRING RegistryAltitude = RTL_CONSTANT_STRING(L"7657.124");
	Status = CmRegisterCallbackEx(HandleRegistryCallbackFunc, &RegistryAltitude, InDriverObject, this, &RegistryCookie, nullptr);
	if (!NT_SUCCESS(Status))
	{
		return Status;
	}
	this->CmCallbackRegistryCookie = RegistryCookie;
	this->bRegistryCallbackRegistered = true;

#if defined(DEBUG)
	TLG_STATUS LoggingStatus = TraceLoggingRegister(GArgusKernelTrace);
	if (NT_SUCCESS(LoggingStatus))
	{
		this->bEventTraceLoggingRegistered = true;
		KeInitializeEvent(&QueueSamplerStop, NotificationEvent, FALSE);
		OBJECT_ATTRIBUTES Attributes;
		InitializeObjectAttributes(&Attributes, nullptr, OBJ_KERNEL_HANDLE, nullptr, nullptr);
		LoggingStatus = PsCreateSystemThread(&QueueSamplerThread, SYNCHRONIZE, &Attributes, nullptr, nullptr, SampleOperationQueues, this);
	}
	if (!NT_SUCCESS(LoggingStatus))
	{
		Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "queue.sampler_start_failed",
			"status=0x%08X\n", static_cast<ULONG>(LoggingStatus));
	}
#endif

	return STATUS_SUCCESS;
}

void FDriverContext::ShutdownCallbacks() noexcept
{
#if defined(DEBUG)
	if (QueueSamplerThread != nullptr)
	{
		KeSetEvent(&QueueSamplerStop, IO_NO_INCREMENT, FALSE);
		ZwWaitForSingleObject(QueueSamplerThread, FALSE, nullptr);
		ZwClose(QueueSamplerThread);
		QueueSamplerThread = nullptr;
	}
	if (this->bEventTraceLoggingRegistered)
	{
		TraceLoggingUnregister(GArgusKernelTrace);
		this->bEventTraceLoggingRegistered = false;
	}
#endif

	if (this->bRegistryCallbackRegistered)
	{
		CmUnRegisterCallback(this->CmCallbackRegistryCookie);
		this->CmCallbackRegistryCookie = {};
		this->bRegistryCallbackRegistered = false;
	}

	if (this->ObCallbackRegistrationHandle != nullptr)
	{
		ObUnRegisterCallbacks(this->ObCallbackRegistrationHandle);
		this->ObCallbackRegistrationHandle = nullptr;
	}

	if (this->bImageNotifyRegistered)
	{
		NTSTATUS Status = PsRemoveLoadImageNotifyRoutine(HandleImageNotifyRoutineFunc);
		CORE_CHECK(NT_SUCCESS(Status));
		this->bImageNotifyRegistered = false;
	}

	if (this->bThreadNotifyRegistered)
	{
		NTSTATUS Status = PsRemoveCreateThreadNotifyRoutine(HandleThreadNotifyRoutineFunc);
		CORE_CHECK(NT_SUCCESS(Status));
		this->bThreadNotifyRegistered = false;
	}

	if (this->bProcessNotifyRegistered)
	{
		NTSTATUS Status = PsSetCreateProcessNotifyRoutineEx(HandleProcessNotifyRoutineFunc, true);
		CORE_CHECK(NT_SUCCESS(Status));
		this->bProcessNotifyRegistered = false;
	}
}

static void CleanupDriver() noexcept
{
	if (GDriverContext == nullptr)
	{
		return;
	}

	// Unregister file I/O callbacks before freeing their owning context.
	GDriverContext->GetMinifilter().UnregisterFilter();

	if (GDriverContext->IsSymbolicLinkCreated())
	{
		UNICODE_STRING SymlinkName = RTL_CONSTANT_STRING(L"\\??\\Argus");
		IoDeleteSymbolicLink(&SymlinkName);
		GDriverContext->SetSymbolicLinkCreated(false);
	}

	GDriverContext->ShutdownCallbacks();

	if (GDriverContext->GetDeviceObject() != nullptr)
	{
		IoDeleteDevice(GDriverContext->GetDeviceObject());
		GDriverContext->SetDeviceObject(nullptr);
	}

	DestructItems(GDriverContext, 1);
	ExFreePool(GDriverContext);
	GDriverContext = nullptr;
}

namespace Driver
{
	namespace Private
	{
		NTSTATUS CompleteRequest(PIRP Irp, NTSTATUS Status = STATUS_SUCCESS, uint32 Information = 0)
		{
			Irp->IoStatus.Status = Status;
			Irp->IoStatus.Information = Information;
			IoCompleteRequest(Irp, IO_NO_INCREMENT);
			return Status;
		}
	}
	
	NTSTATUS FLTAPI ArgusFilterUnload(FLT_FILTER_UNLOAD_FLAGS Flags)
	{
		CORE_UNREFERENCED_PARAMETER(Flags);
		CleanupDriver();
		return STATUS_SUCCESS;
	}

	NTSTATUS ArgusCreateClose(PDEVICE_OBJECT DeviceObject, PIRP Irp)
	{
		CORE_UNREFERENCED_PARAMETER(DeviceObject);
		return Driver::Private::CompleteRequest(Irp, STATUS_SUCCESS, 0);
	}

	NTSTATUS ArgusRead(PDEVICE_OBJECT DeviceObject, PIRP Irp)
	{
		CORE_UNREFERENCED_PARAMETER(DeviceObject);
		return Driver::Private::CompleteRequest(Irp, STATUS_SUCCESS, 0);
	}

	NTSTATUS ArgusWrite(PDEVICE_OBJECT DeviceObject, PIRP Irp)
	{
		CORE_UNREFERENCED_PARAMETER(DeviceObject);
		return Driver::Private::CompleteRequest(Irp, STATUS_SUCCESS, 0);
	}

	void ArgusUnload(PDRIVER_OBJECT DriverObject)
	{
		CORE_UNREFERENCED_PARAMETER(DriverObject);
		CleanupDriver();
	}
}

static NTSTATUS InitializeDriver(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
	CORE_UNREFERENCED_PARAMETER(RegistryPath);

	Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "INFO", "driver.start",
		"version=%d.%d.%d\n", MAJOR_VERSION, MINOR_VERSION, PATCH_VERSION);

	GDriverContext = static_cast<FDriverContext*>(ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(FDriverContext), 'erCk'));
	if (GDriverContext == nullptr)
	{
		return STATUS_INSUFFICIENT_RESOURCES;
	}
	ConstructItem(GDriverContext, 'erCk');

	NTSTATUS SecureBootInfo = ZwQuerySystemInformation(SystemSecureBootInformation, &GDriverContext->SystemSecureBootInformation, sizeof(SYSTEM_SECUREBOOT_INFORMATION), NULL);
	if (!NT_SUCCESS(SecureBootInfo))
	{
		Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "driver.secure_boot_query_failed",
			"status=0x%08X\n", static_cast<ULONG>(SecureBootInfo));
	}

	GDriverContext->SystemCodeIntegrityInfo.Length = sizeof(SYSTEM_CODEINTEGRITY_INFORMATION);
	NTSTATUS CodeIntegrityInfo = ZwQuerySystemInformation(SystemCodeIntegrityInformation, &GDriverContext->SystemCodeIntegrityInfo, sizeof(SYSTEM_CODEINTEGRITY_INFORMATION), NULL);
	if (!NT_SUCCESS(CodeIntegrityInfo))
	{
		Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "driver.code_integrity_query_failed",
			"status=0x%08X\n", static_cast<ULONG>(CodeIntegrityInfo));
	}

	if (!GDriverContext->GetSecurityManager().InitializeStorage())
	{
		CleanupDriver();
		return STATUS_INSUFFICIENT_RESOURCES;
	}

	PDEVICE_OBJECT DeviceObject = nullptr;
	UNICODE_STRING DeviceName = RTL_CONSTANT_STRING(L"\\Device\\Argus");
	//NTSTATUS Status = IoCreateDevice(DriverObject, 0, &DeviceName, FILE_DEVICE_UNKNOWN, 0, true, &DeviceObject);
	NTSTATUS Status = IoCreateDeviceSecure(DriverObject, 0, &DeviceName,
		FILE_DEVICE_UNKNOWN, FILE_DEVICE_SECURE_OPEN, true,
		&SDDL_DEVOBJ_SYS_ALL, &Argus::Identity::ControlDeviceClassGuid, &DeviceObject);

	if (!NT_SUCCESS(Status))
	{
		CleanupDriver();
		return Status;
	}
	GDriverContext->SetDeviceObject(DeviceObject);

	DriverObject->MajorFunction[IRP_MJ_READ ] = Driver::ArgusRead;
	DriverObject->MajorFunction[IRP_MJ_WRITE] = Driver::ArgusWrite;
	DriverObject->MajorFunction[IRP_MJ_CREATE] = Driver::ArgusCreateClose;
	DriverObject->MajorFunction[IRP_MJ_CLOSE ] = Driver::ArgusCreateClose;
	DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = Driver::ArgusDeviceControl;

	Status = GDriverContext->InitializeContext(DriverObject, RegistryPath);
	if (!NT_SUCCESS(Status))
	{
		CleanupDriver();
		return Status;
	}

	Status = GDriverContext->InitializeCallbacks(DriverObject, RegistryPath);
	if (!NT_SUCCESS(Status))
	{
		CleanupDriver();
		return Status;
	}

	UNICODE_STRING SymlinkName = RTL_CONSTANT_STRING(L"\\??\\Argus");
	Status = IoCreateSymbolicLink(&SymlinkName, &DeviceName);
	if (!NT_SUCCESS(Status))
	{
		CleanupDriver();
		return Status;
	}
	GDriverContext->SetSymbolicLinkCreated(true);

	DriverObject->DriverUnload = Driver::ArgusUnload;
	DeviceObject->Flags &= ~DO_DEVICE_INITIALIZING;

	// File filtering is optional: a registration failure leaves the other
	// Argus callbacks and the control device available with mode None.
	Status = GDriverContext->GetMinifilter().InitStart(DriverObject);
	if (!NT_SUCCESS(Status))
	{
		Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "minifilter.start_failed",
			"status=0x%08X mode=none\n", static_cast<ULONG>(Status));
	}

	GDriverContext->GetMinifilter().SetFilterMode(EFilterMode::Passive);
	return STATUS_SUCCESS;
}

extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
	return InitializeDriver(DriverObject, RegistryPath);
}
