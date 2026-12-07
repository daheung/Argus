#include "ObjectCallback.h"
#include "Kernel/Private/DriverContext.h"
#include "Kernel/Private/Logging.h"
#include "Kernel/Internal/Native/NtPlatform.h"

namespace
{
	FSecurityExecutionResult ExecuteHandleOperation(FSecurityManager& Manager, const OB_PRE_OPERATION_INFORMATION& Info,
		PEPROCESS Recipient, PEPROCESS TargetProcess, PETHREAD TargetThread) noexcept
	{
		FSecurityHandleView Common{};
		Common.TargetKind = TargetThread ? ESecurityTargetKind::Thread : ESecurityTargetKind::Process;
		Common.TargetProcess = FSecurityProcessView::FromObject(TargetProcess);
		Common.TargetThread = TargetThread;
		Common.Recipient = FSecurityProcessView::FromObject(Recipient);
		Common.Initiator = FSecurityProcessView::FromObject(PsGetThreadProcess(PsGetCurrentThread()));
		Common.bKernelHandle = Info.KernelHandle != 0;

		switch (Info.Operation)
		{
		case OB_OPERATION_HANDLE_CREATE:
		{
			const auto& Parameters = Info.Parameters->CreateHandleInformation;
			FSecurityHandleCreateView View{Common};
			View.OriginalDesiredAccess = Parameters.OriginalDesiredAccess;
			View.DesiredAccess = Parameters.DesiredAccess;
			return Manager.Execute(View);
		}
		case OB_OPERATION_HANDLE_DUPLICATE:
		{
			const auto& Parameters = Info.Parameters->DuplicateHandleInformation;
			FSecurityHandleDuplicateView View{Common};
			View.SourceOwner = FSecurityProcessView::FromObject(static_cast<PEPROCESS>(Parameters.SourceProcess));
			View.OriginalDesiredAccess = Parameters.OriginalDesiredAccess;
			View.DesiredAccess = Parameters.DesiredAccess;
			return Manager.Execute(View);
		}
		default:
			return {};
		}
	}

	/**
	 * @brief Gets the requested-access field that a pre-callback can reduce.
	 * @param Information The pending handle create or duplicate operation.
	 * @return The requested-access field, or nullptr for an unsupported operation.
	 */
	ACCESS_MASK* GetDesiredAccess(OB_PRE_OPERATION_INFORMATION& Information) noexcept
	{
		switch (Information.Operation)
		{
		case OB_OPERATION_HANDLE_CREATE:
			return &Information.Parameters->CreateHandleInformation.DesiredAccess;
		case OB_OPERATION_HANDLE_DUPLICATE:
			return &Information.Parameters->DuplicateHandleInformation.DesiredAccess;
		default:
			return nullptr;
		}
	}

	using Argus::WIntl::TargetProcessRemoveMask;
	using Argus::WIntl::ActorProcessRemoveMask;
	constexpr ACCESS_MASK TargetThreadRemoveMask =
		Argus::WIntl::ThreadTerminate				|	// Terminate the target thread.
		Argus::WIntl::ThreadSuspendResume			|	// Suspend or resume the target thread.
		Argus::WIntl::ThreadSetContext				|	// Change the target thread's execution context.
		Argus::WIntl::ThreadSetInformation			|	// Change the target thread's information.
		Argus::WIntl::ThreadSetThreadToken			|	// Set the target thread's impersonation token.
		Argus::WIntl::ThreadImpersonate				|	// Use the target thread's security context for impersonation.
		Argus::WIntl::ThreadDirectImpersonation		|	// Allow the target server thread to impersonate a client directly.
		Argus::WIntl::ThreadSetLimitedInformation;		// Change limited information about the target thread.

	bool ShouldSkipReduction(PEPROCESS HandleOwner, PEPROCESS TargetProcess,
		OB_PRE_OPERATION_INFORMATION& Information, ACCESS_MASK RemoveMask) noexcept
	{
		if (!NT_SUCCESS(FSecurityManager::ShouldAllowProcessAccess(HandleOwner, TargetProcess)))
			return false;

		const ACCESS_MASK* DesiredAccess = GetDesiredAccess(Information);
		if (HandleOwner != TargetProcess && DesiredAccess && (*DesiredAccess & RemoveMask) != 0)
		{
			Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "INFO", "handle.reduction_skipped",
				"owner_image=\"%.15s\" owner_pid=%lu target_image=\"%.15s\" target_pid=%lu\n",
				reinterpret_cast<const char*>(PsGetProcessImageFileName(HandleOwner)), HandleToULong(PsGetProcessId(HandleOwner)),
				reinterpret_cast<const char*>(PsGetProcessImageFileName(TargetProcess)), HandleToULong(PsGetProcessId(TargetProcess)));
		}
		return true;
	}

	UCHAR TerminateAccessRemovedContext = 0;
}

PVOID FObjectCallback::GetTerminateAccessRemovedContext() noexcept
{
	return &TerminateAccessRemovedContext;
}

PEPROCESS FObjectCallback::GetHandleOwnerProcess(POB_PRE_OPERATION_INFORMATION Information) noexcept
{
	if (Information == nullptr || Information->Parameters == nullptr)
	{
		return nullptr;
	}

	switch (Information->Operation)
	{
	case OB_OPERATION_HANDLE_CREATE:
		return PsGetCurrentProcess();
	case OB_OPERATION_HANDLE_DUPLICATE:
		return static_cast<PEPROCESS>(Information->Parameters->DuplicateHandleInformation.TargetProcess);
	default:
		return nullptr;
	}
}

OB_PREOP_CALLBACK_STATUS FObjectCallback::OnPreOperationCallback(void* RegistrationContext, POB_PRE_OPERATION_INFORMATION Information) noexcept
{
	auto* Context = static_cast<FDriverContext*>(RegistrationContext);
	CORE_CHECK(Context != nullptr);

	if (Information == nullptr || Information->KernelHandle || Information->Parameters == nullptr)
	{
		return OB_PREOP_SUCCESS;
	}
	if (Information->Operation != OB_OPERATION_HANDLE_CREATE &&
		Information->Operation != OB_OPERATION_HANDLE_DUPLICATE)
	{
		return OB_PREOP_SUCCESS;
	}

	this->ApplyPreOperationRules(*Context, Information);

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
		Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "handle.rights_not_removed",
			"operation=%s target_image=\"%.15s\" target_pid=%lu granted=0x%X\n",
			OperationName,
			reinterpret_cast<const char*>(PsGetProcessImageFileName(TargetProcess)),
			HandleToULong(PsGetProcessId(TargetProcess)),
			GrantedAccess
		);
	}
}

void FObjectCallback::ApplyPreOperationRules(FDriverContext& Context, POB_PRE_OPERATION_INFORMATION Information) noexcept
{
	PEPROCESS HandleOwnerProcess = GetHandleOwnerProcess(Information);
	if (HandleOwnerProcess == nullptr)
	{
		return;
	}
	
	if (Information->ObjectType == *PsProcessType)
	{
		PEPROCESS TargetProcess = static_cast<PEPROCESS>(Information->Object);
		FPreOperationProcessRules::ApplyRule(Context, HandleOwnerProcess, TargetProcess, *Information);
	}
	else if (Information->ObjectType == *PsThreadType)
	{
		PETHREAD TargetThread = static_cast<PETHREAD>(Information->Object);
		FPreOperationThreadRules::ApplyRule(Context, HandleOwnerProcess, TargetThread, *Information);
	}
}

void FObjectCallback::FPreOperationProcessRules::ApplyRule(
	FDriverContext& Context, 
	PEPROCESS HandleOwnerProcess, 
	PEPROCESS TargetProcess, 
	OB_PRE_OPERATION_INFORMATION& Information
) noexcept 
{
	auto& AgentState = Context.GetAgentState();
	const bool bIsAgentProcess = AgentState.IsAgentProcess(TargetProcess);

	const auto Decision = ExecuteHandleOperation(Context.GetSecurityManager(), Information,
		HandleOwnerProcess, TargetProcess, nullptr);
	const bool bHasTargetRule = Decision.ReduceTargetRights;
	const bool bHasActorRule = Decision.HasActorRule;
	ACCESS_MASK RemoveMask = bIsAgentProcess ? Argus::WIntl::ProcessTerminate : 0;
	if (bHasTargetRule)
		RemoveMask |= TargetProcessRemoveMask;
	if (Decision.ReduceActorRights)
		RemoveMask |= ActorProcessRemoveMask;
	if (ShouldSkipReduction(HandleOwnerProcess, TargetProcess, Information, RemoveMask))
		return;

	// Agent and protected status describe the target process; isolation status describes the handle owner.
	// For a duplicated handle, the owner is the process receiving that handle.
	// Skip requests with no matching policy and handles owned by their target process.
	const bool bIsTargetProcess = bIsAgentProcess || bHasTargetRule || bHasActorRule;
	if (bIsTargetProcess)
	{
		const char* OperationName = Information.Operation == OB_OPERATION_HANDLE_CREATE ? "CREATE" : "DUPLICATE";
		Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "AUDIT", "handle.detect",
			"operation=%s owner_image=\"%.15s\" owner_pid=%lu target_image=\"%.15s\" target_pid=%lu "
			"agent_target=%u protected_target=%u isolated_owner=%u\n",
			OperationName,
			reinterpret_cast<const char*>(PsGetProcessImageFileName(HandleOwnerProcess)),
			HandleToULong(PsGetProcessId(HandleOwnerProcess)),
			reinterpret_cast<const char*>(PsGetProcessImageFileName(TargetProcess)),
			HandleToULong(PsGetProcessId(TargetProcess)),
			bIsAgentProcess ? 1u : 0u,
			bHasTargetRule ? 1u : 0u,
			bHasActorRule ? 1u : 0u
		);
	}
	const bool bIsTargetItself = HandleOwnerProcess == TargetProcess;
	if (!bIsTargetProcess || bIsTargetItself)
	{
		return;
	}

	ACCESS_MASK* DesiredAccess = GetDesiredAccess(Information);
	if (DesiredAccess == nullptr)
	{
		return;
	}

	const ACCESS_MASK BeforeMask = *DesiredAccess;

	if (bIsAgentProcess)
	{
		ApplyAgentProcessRule(Context, HandleOwnerProcess, TargetProcess, Information);
	}
	if (bHasTargetRule)
	{
		ApplyTargetProcessRule(Context, HandleOwnerProcess, TargetProcess, Information);
	}
	if (Decision.ReduceActorRights)
	{
		ApplyActorProcessRule(Context, HandleOwnerProcess, TargetProcess, Information);
	}

	constexpr ACCESS_MASK ProcessTerminate = Argus::WIntl::ProcessTerminate;
	if ((BeforeMask & ProcessTerminate) != 0 &&
		(*DesiredAccess & ProcessTerminate) == 0)
	{
		Information.CallContext = &TerminateAccessRemovedContext;
	}
}

void FObjectCallback::FPreOperationProcessRules::ApplyAgentProcessRule(
	FDriverContext& Context,
	//[[maybe_unused]] FDriverContext& Context,
	PEPROCESS HandleOwnerProcess, 
	PEPROCESS TargetProcess, 
	OB_PRE_OPERATION_INFORMATION& Information
) noexcept
{
	CORE_UNREFERENCED_PARAMETER(Context);
	if (HandleOwnerProcess == TargetProcess)
	{
		return;
	}

	ACCESS_MASK* DesiredAccess = GetDesiredAccess(Information);
	if (DesiredAccess != nullptr)
	{
		const ACCESS_MASK BeforeMask = *DesiredAccess;
		*DesiredAccess &= ~Argus::WIntl::ProcessTerminate;
		const ACCESS_MASK RemovedMask = BeforeMask & ~*DesiredAccess;
		if (RemovedMask != 0)
		{
			const char* OperationName = Information.Operation == OB_OPERATION_HANDLE_CREATE ? "CREATE" : "DUPLICATE";
			Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "handle.rights_reduced",
				"role=agent operation=%s owner_image=\"%.15s\" owner_pid=%lu target_image=\"%.15s\" target_pid=%lu "
				"removed=0x%X access_before=0x%X access_after=0x%X\n",
				OperationName,
				reinterpret_cast<const char*>(PsGetProcessImageFileName(HandleOwnerProcess)),
				HandleToULong(PsGetProcessId(HandleOwnerProcess)),
				reinterpret_cast<const char*>(PsGetProcessImageFileName(TargetProcess)),
				HandleToULong(PsGetProcessId(TargetProcess)),
				RemovedMask,
				BeforeMask,
				*DesiredAccess
			);
		}
	}
}

void FObjectCallback::FPreOperationProcessRules::ApplyTargetProcessRule(
	FDriverContext& Context, 
	PEPROCESS HandleOwnerProcess, 
	PEPROCESS TargetProcess, 
	OB_PRE_OPERATION_INFORMATION& Information
) noexcept 
{
	CORE_UNREFERENCED_PARAMETER(Context);
	if (HandleOwnerProcess == TargetProcess)
	{
		return;
	}

	ACCESS_MASK* DesiredAccess = GetDesiredAccess(Information);
	if (DesiredAccess != nullptr)
	{
		const ACCESS_MASK BeforeMask = *DesiredAccess;
		*DesiredAccess &= ~TargetProcessRemoveMask;
		const ACCESS_MASK RemovedMask = BeforeMask & ~*DesiredAccess;
		if (RemovedMask != 0)
		{
			const char* OperationName = Information.Operation == OB_OPERATION_HANDLE_CREATE ? "CREATE" : "DUPLICATE";
			Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "handle.rights_reduced",
				"role=protected operation=%s owner_image=\"%.15s\" owner_pid=%lu target_image=\"%.15s\" target_pid=%lu "
				"removed=0x%X access_before=0x%X access_after=0x%X\n",
				OperationName,
				reinterpret_cast<const char*>(PsGetProcessImageFileName(HandleOwnerProcess)),
				HandleToULong(PsGetProcessId(HandleOwnerProcess)),
				reinterpret_cast<const char*>(PsGetProcessImageFileName(TargetProcess)),
				HandleToULong(PsGetProcessId(TargetProcess)),
				RemovedMask,
				BeforeMask,
				*DesiredAccess
			);
		}
	}
}

void FObjectCallback::FPreOperationProcessRules::ApplyActorProcessRule(
	FDriverContext& Context, 
	PEPROCESS HandleOwnerProcess, 
	PEPROCESS TargetProcess, 
	OB_PRE_OPERATION_INFORMATION& Information
) noexcept
{
	if (HandleOwnerProcess == TargetProcess)
	{
		return;
	}

	ACCESS_MASK* DesiredAccess = GetDesiredAccess(Information);
	if (DesiredAccess != nullptr)
	{
		CORE_UNREFERENCED_PARAMETER(Context);
		const ACCESS_MASK BeforeMask = *DesiredAccess;
		*DesiredAccess &= ~ActorProcessRemoveMask;
		const ACCESS_MASK RemovedMask = BeforeMask & ~*DesiredAccess;
		if (RemovedMask != 0)
		{
			const char* OperationName = Information.Operation == OB_OPERATION_HANDLE_CREATE ? "CREATE" : "DUPLICATE";
			Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "handle.rights_reduced",
				"role=isolation operation=%s owner_image=\"%.15s\" owner_pid=%lu target_image=\"%.15s\" target_pid=%lu "
				"removed=0x%X access_before=0x%X access_after=0x%X\n",
				OperationName,
				reinterpret_cast<const char*>(PsGetProcessImageFileName(HandleOwnerProcess)),
				HandleToULong(PsGetProcessId(HandleOwnerProcess)),
				reinterpret_cast<const char*>(PsGetProcessImageFileName(TargetProcess)),
				HandleToULong(PsGetProcessId(TargetProcess)),
				RemovedMask,
				BeforeMask,
				*DesiredAccess
			);
		}
	}
}

void FObjectCallback::FPreOperationThreadRules::ApplyRule(
	FDriverContext& Context, 
	PEPROCESS HandleOwnerProcess, 
	PETHREAD TargetThread, 
	OB_PRE_OPERATION_INFORMATION& Information
) noexcept
{
	PEPROCESS TargetProcess = IoThreadToProcess(TargetThread);
	if (TargetProcess == nullptr)
	{
		return;
	}

	auto& AgentState = Context.GetAgentState();
	const bool bIsAgentProcess = AgentState.IsAgentProcess(TargetProcess);

	const auto Decision = ExecuteHandleOperation(Context.GetSecurityManager(), Information,
		HandleOwnerProcess, TargetProcess, TargetThread);
	const bool bHasTargetRule = Decision.ReduceTargetRights;
	const bool bHasActorRule = Decision.HasActorRule;
	if (ShouldSkipReduction(HandleOwnerProcess, TargetProcess, Information, bHasTargetRule ? TargetThreadRemoveMask : 0))
		return;

	// Agent and protected status describe the target process; isolation status describes the handle owner.
	// For a duplicated handle, the owner is the process receiving that handle.
	// Skip requests with no matching policy and handles owned by their target process.
	const bool bIsTargetProcess = bIsAgentProcess || bHasTargetRule || bHasActorRule;
	if (bIsTargetProcess)
	{
		const char* OperationName = Information.Operation == OB_OPERATION_HANDLE_CREATE ? "CREATE" : "DUPLICATE";
		Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "AUDIT", "handle.detect",
			"operation=%s owner_image=\"%.15s\" owner_pid=%lu target_image=\"%.15s\" target_pid=%lu "
			"agent_target=%u protected_target=%u isolated_owner=%u\n",
			OperationName,
			reinterpret_cast<const char*>(PsGetProcessImageFileName(HandleOwnerProcess)),
			HandleToULong(PsGetProcessId(HandleOwnerProcess)),
			reinterpret_cast<const char*>(PsGetProcessImageFileName(TargetProcess)),
			HandleToULong(PsGetProcessId(TargetProcess)),
			bIsAgentProcess ? 1u : 0u,
			bHasTargetRule ? 1u : 0u,
			bHasActorRule ? 1u : 0u
		);
	}
	const bool bIsTargetItself = HandleOwnerProcess == TargetProcess;
	if (!bIsTargetProcess || bIsTargetItself)
	{
		return;
	}

	ACCESS_MASK* DesiredAccess = GetDesiredAccess(Information);
	if (DesiredAccess == nullptr)
	{
		return;
	}

	const ACCESS_MASK BeforeMask = *DesiredAccess;

	if (bIsAgentProcess)
	{
		// Is Agent's thread
	}
	if (bHasTargetRule)
	{
		ApplyTargetThreadRule(Context, HandleOwnerProcess, TargetProcess, TargetThread, Information);
	}
	if (bHasActorRule)
	{
	}

	constexpr ACCESS_MASK ProcessTerminate = Argus::WIntl::ProcessTerminate;
	if ((BeforeMask & ProcessTerminate) != 0 &&
		(*DesiredAccess & ProcessTerminate) == 0)
	{
		Information.CallContext = &TerminateAccessRemovedContext;
	}
}

void FObjectCallback::FPreOperationThreadRules::ApplyTargetThreadRule(
	FDriverContext& Context, 
	PEPROCESS HandleOwnerProcess, 
	PEPROCESS TargetProcess,
	PETHREAD TargetThread, 
	OB_PRE_OPERATION_INFORMATION& Information
) noexcept
{
	CORE_UNREFERENCED_PARAMETER(Context);
	CORE_UNREFERENCED_PARAMETER(TargetThread);

	if (HandleOwnerProcess == TargetProcess)
	{
		return;
	}

	ACCESS_MASK* DesiredAccess = GetDesiredAccess(Information);
	if (DesiredAccess != nullptr)
	{
		const ACCESS_MASK BeforeMask = *DesiredAccess;
		*DesiredAccess &= ~TargetThreadRemoveMask;
		const ACCESS_MASK RemovedMask = BeforeMask & ~*DesiredAccess;
		if (RemovedMask != 0)
		{
			const char* OperationName = Information.Operation == OB_OPERATION_HANDLE_CREATE ? "CREATE" : "DUPLICATE";
			Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "handle.rights_reduced",
				"role=protected operation=%s owner_image=\"%.15s\" owner_pid=%lu target_image=\"%.15s\" target_pid=%lu "
				"removed=0x%X access_before=0x%X access_after=0x%X\n",
				OperationName,
				reinterpret_cast<const char*>(PsGetProcessImageFileName(HandleOwnerProcess)),
				HandleToULong(PsGetProcessId(HandleOwnerProcess)),
				reinterpret_cast<const char*>(PsGetProcessImageFileName(TargetProcess)),
				HandleToULong(PsGetProcessId(TargetProcess)),
				RemovedMask,
				BeforeMask,
				*DesiredAccess
			);
		}
	}
}
