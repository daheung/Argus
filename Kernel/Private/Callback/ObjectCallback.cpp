#include "ObjectCallback.h"
#include "Kernel/Private/DriverContext.h"
#include "Kernel/Public/Logging/KernelLog.h"
#include "Kernel/Internal/Native/NtPlatform.h"

namespace
{
	UCHAR TerminateAccessRemovedContext = 0;
}

PVOID FObjectCallback::GetTerminateAccessRemovedContext() noexcept
{
	return &TerminateAccessRemovedContext;
}

OB_PREOP_CALLBACK_STATUS FObjectCallback::OnPreOperationCallback(void* RegistrationContext, POB_PRE_OPERATION_INFORMATION Information) noexcept
{
	auto* Context = static_cast<FDriverContext*>(RegistrationContext);
	CORE_CHECK(Context != nullptr);

	if (Information == nullptr || Information->KernelHandle || Information->Parameters == nullptr)
	{
		return OB_PREOP_SUCCESS;
	}
	PACCESS_MASK DesiredAccess = nullptr;
	switch (Information->Operation)
	{
	case OB_OPERATION_HANDLE_CREATE:
		DesiredAccess = &Information->Parameters->CreateHandleInformation.DesiredAccess;
		break;
	case OB_OPERATION_HANDLE_DUPLICATE:
		DesiredAccess = &Information->Parameters->DuplicateHandleInformation.DesiredAccess;
		break;
	default:
		return OB_PREOP_SUCCESS;
	}

	const ACCESS_MASK Before = *DesiredAccess;
	Context->GetSecurityManager().Execute(FSecurityHandleView{*Information});
	if (Information->ObjectType == *PsProcessType &&
		(Before & ~*DesiredAccess & Argus::WIntl::ProcessTerminate) != 0)
	{
		Information->CallContext = GetTerminateAccessRemovedContext();
	}

	return OB_PREOP_SUCCESS;
}

void FObjectCallback::OnPostOperationCallback(void* RegistrationContext, POB_POST_OPERATION_INFORMATION Information) noexcept
{
	auto* Context = static_cast<FDriverContext*>(RegistrationContext);
	CORE_CHECK(Context != nullptr);

	if (Information == nullptr || Information->KernelHandle ||
		Information->ObjectType != *PsProcessType || Information->Parameters == nullptr ||
		(Information->CallContext != &TerminateAccessRemovedContext &&
			!Context->GetObjectOperationNotifyQueue().HasPreviousCallContext(
				Information->CallContext, &TerminateAccessRemovedContext)) ||
		!NT_SUCCESS(Information->ReturnStatus))
	{
		return;
	}

	ACCESS_MASK GrantedAccess = 0;
	const char* OperationName = nullptr;
	switch (Information->Operation)
	{
	case OB_OPERATION_HANDLE_CREATE:
		GrantedAccess = Information->Parameters->CreateHandleInformation.GrantedAccess;
		OperationName = "CREATE";
		break;
	case OB_OPERATION_HANDLE_DUPLICATE:
		GrantedAccess = Information->Parameters->DuplicateHandleInformation.GrantedAccess;
		OperationName = "DUPLICATE";
		break;
	default:
		return;
	}

	if ((GrantedAccess & Argus::WIntl::ProcessTerminate) != 0)
	{
		PEPROCESS TargetProcess = static_cast<PEPROCESS>(Information->Object);
		ARGUS_LOG(LogObject, Warning,
			"Handle rights not removed Operation=%s TargetImage=\"%.15s\" TargetPID=%lu Granted=0x%08X",
			OperationName,
			reinterpret_cast<const char*>(PsGetProcessImageFileName(TargetProcess)),
			HandleToULong(PsGetProcessId(TargetProcess)),
			GrantedAccess
		);
	}
}
