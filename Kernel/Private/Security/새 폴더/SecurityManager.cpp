#include "Kernel/Private/Security/새 폴더/SecurityManager.h"
#include "Kernel/Private/DriverContext.h"
#include "Kernel/Private/Logging.h"
#include "Kernel/Public/Containers/KrnlMemory.h"

namespace
{
	using Argus::WIntl::TargetProcessRemoveMask;
	using Argus::WIntl::ActorProcessRemoveMask;
	constexpr ACCESS_MASK ThreadRemoveMask =
		Argus::WIntl::ThreadTerminate				|	// Terminate the target thread.
		Argus::WIntl::ThreadSuspendResume			|	// Suspend or resume the target thread.
		Argus::WIntl::ThreadSetContext				|	// Change the target thread's execution context.
		Argus::WIntl::ThreadSetInformation			|	// Change the target thread's information.
		Argus::WIntl::ThreadSetThreadToken			|	// Set the target thread's impersonation token.
		Argus::WIntl::ThreadImpersonate				|	// Use the target thread's security context for impersonation.
		Argus::WIntl::ThreadDirectImpersonation		|	// Allow the target server thread to impersonate a client directly.
		Argus::WIntl::ThreadSetLimitedInformation;		// Change limited information about the target thread.


	FSecurityProcessInstanceKey GetProcessInstanceKey(PEPROCESS Process) noexcept
	{
		if (Process == nullptr)
		{
			return {};
		}
		return { HandleToULong(PsGetProcessId(Process)),
			PsGetProcessCreateTimeQuadPart(Process) };
	}

	/**
	 * @brief Takes a system process snapshot and appends referenced processes whose PID and creation time match.
	 * @pre Call at PASSIVE_LEVEL.
	 * @param[in,out] OwnerProcesses Receives one reference per appended entry. On every return path,
	 *        the caller must call ObDereferenceObject once for each entry added by this call.
	 * @details Skips PID 0 and continues if PsLookupProcessByProcessId fails for an individual PID.
	 *          If the creation time differs, releases the lookup reference and skips that entry.
	 *          A reference keeps the process object valid even if the process exits.
	 * @return STATUS_SUCCESS when traversal completes, including when all entries are skipped.
	 *         Returns STATUS_INVALID_DEVICE_STATE for the wrong IRQL, STATUS_INSUFFICIENT_RESOURCES
	 *         on allocation or append failure, STATUS_DATA_ERROR for invalid snapshot bounds,
	 *         or the status of a failed snapshot query. Entries already appended remain in the array.
	 */
	NODISCARD NTSTATUS CollectReferencedProcesses(TPageArray<PEPROCESS>& OwnerProcesses) noexcept
	{
		if (KeGetCurrentIrql() != PASSIVE_LEVEL)
		{
			return STATUS_INVALID_DEVICE_STATE;
		}

		const ULONG ProcessHeaderSize = FIELD_OFFSET(SYSTEM_PROCESS_INFORMATION, Threads);

		constexpr ULONG PoolTag = 'pSgA';
		ULONG BufferSize = PAGE_SIZE * 4;
		ULONG Used = 0;
		PUCHAR Buffer;
		for (;;)
		{
			Buffer = static_cast<PUCHAR>(ExAllocatePool2(POOL_FLAG_PAGED, BufferSize, PoolTag));
			if (!Buffer)
			{
				return STATUS_INSUFFICIENT_RESOURCES;
			}

			const NTSTATUS Status = ZwQuerySystemInformation(SystemProcessInformation, Buffer, BufferSize, &Used);
			if (NT_SUCCESS(Status))
			{
				break;
			}

			ExFreePoolWithTag(Buffer, PoolTag);
			if ((Status != STATUS_INFO_LENGTH_MISMATCH && Status != STATUS_BUFFER_TOO_SMALL) || Used <= BufferSize)
			{
				return Status;
			}
			BufferSize = Used;
		}

		NTSTATUS Status = STATUS_SUCCESS;
		ULONG Offset = 0;
		for (;;)
		{
			if (Used > BufferSize || Used - Offset < ProcessHeaderSize)
			{
				Status = STATUS_DATA_ERROR;
				break;
			}

			const auto* Entry = reinterpret_cast<PSYSTEM_PROCESS_INFORMATION>(Buffer + Offset);
			PEPROCESS Owner = nullptr;
			if (Entry->UniqueProcessId &&
				NT_SUCCESS(PsLookupProcessByProcessId(Entry->UniqueProcessId, &Owner)))
			{
				// A PID may have been reused since the snapshot was taken.
				if (PsGetProcessCreateTimeQuadPart(Owner) != Entry->CreateTime.QuadPart)
				{
					ObDereferenceObject(Owner);
				}
				else if (OwnerProcesses.Push(Owner) == INDEX_NONE)
				{
					ObDereferenceObject(Owner);
					Status = STATUS_INSUFFICIENT_RESOURCES;
					break;
				}
			}

			if (Entry->NextEntryOffset == 0)
			{
				break;
			}
			if (Entry->NextEntryOffset < ProcessHeaderSize || Entry->NextEntryOffset > Used - Offset)
			{
				Status = STATUS_DATA_ERROR;
				break;
			}
			Offset += Entry->NextEntryOffset;
		}
		ExFreePoolWithTag(Buffer, PoolTag);
		return Status;
	}
	

}

bool FSecurityManager::RegisterProcessRule(PEPROCESS Actor, PEPROCESS Target, Argus::Policy::EProcessPolicyFlags Flags, bool& AlreadyRegistered) noexcept
{
	if (!ProcessRules.Register(Actor, Target, Flags, AlreadyRegistered))
	{
		return false;
	}

	using EFlags = Argus::Policy::EProcessPolicyFlags;
	const uint32 RuleFlags = static_cast<uint32>(Flags);
	ACCESS_MASK RemoveMask = 0;
	if (Target && (RuleFlags & static_cast<uint32>(EFlags::TargetReduceProcessHandleRights)))
	{
		RemoveMask |= Argus::WIntl::TargetProcessRemoveMask;
	}
	if (Actor && (RuleFlags & static_cast<uint32>(EFlags::ActorReduceProcessHandleRights)))
	{
		RemoveMask |= Argus::WIntl::ActorProcessRemoveMask;
	}

	if (RemoveMask != 0)
	{

		NTSTATUS RemoveSuccess = WIntlReduceTargetProcessMasksImpl(Actor, Target, RemoveMask);
		if (!NT_SUCCESS(RemoveSuccess))
		{
			const ULONG ActorPid  = Actor  ? HandleToULong(PsGetProcessId(Actor))  : 0;
			const ULONG TargetPid = Target ? HandleToULong(PsGetProcessId(Target)) : 0;
			Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "process_rule.reduction_failed",
				"actor_pid=%lu target_pid=%lu flags=0x%08lX rights_to_remove=0x%08lX status=0x%08lX\n",
				ActorPid, TargetPid, static_cast<ULONG>(Flags), RemoveMask, static_cast<ULONG>(RemoveSuccess));
		}
	}

	return true;
}

ESecurityProcessRegisterResult FSecurityManager::RegisterSelectedProcess(
	const FSecurityProcessCreateView& Request) noexcept
{
	if (Request.Child.Object == nullptr)
	{
		return ESecurityProcessRegisterResult::Unavailable;
	}
	const FSecurityProcessInstanceKey Creator{
		Request.Actor.ProcessId, Request.Actor.CreatedAt
	};
	return ProcessRegistry.Register(GetProcessInstanceKey(Request.Child.Object), Creator);
}

ESecurityProcessRegisterResult FSecurityManager::RegisterSelectedProcessById(
	const FSecurityProcessInstanceKey& ExpectedKey) noexcept
{
	if (ExpectedKey.ProcessId == 0 || ExpectedKey.CreatedAt == 0)
	{
		return ESecurityProcessRegisterResult::Unavailable;
	}
	if (KeGetCurrentIrql() > APC_LEVEL)
	{
		return ESecurityProcessRegisterResult::Unavailable;
	}

	PEPROCESS Process = nullptr;
	const NTSTATUS LookupStatus = PsLookupProcessByProcessId(ULongToHandle(ExpectedKey.ProcessId), &Process);
	if (!NT_SUCCESS(LookupStatus))
	{
		return LookupStatus == STATUS_INVALID_CID
			? ESecurityProcessRegisterResult::NotFound
			: ESecurityProcessRegisterResult::Unavailable;
	}

	if (PsGetProcessCreateTimeQuadPart(Process) != ExpectedKey.CreatedAt)
	{
		ObDereferenceObject(Process);
		return ESecurityProcessRegisterResult::IdentityMismatch;
	}
	if (PsGetProcessExitStatus(Process) != STATUS_PENDING)
	{
		ObDereferenceObject(Process);
		return ESecurityProcessRegisterResult::Exited;
	}

	const ESecurityProcessRegisterResult Result = ProcessRegistry.Register(ExpectedKey, {});
	if ((Result == ESecurityProcessRegisterResult::Registered ||
		Result == ESecurityProcessRegisterResult::AlreadyRegistered) &&
		PsGetProcessExitStatus(Process) != STATUS_PENDING)
	{
		ProcessRegistry.Remove(ExpectedKey);
		ObDereferenceObject(Process);
		return ESecurityProcessRegisterResult::Exited;
	}

	ObDereferenceObject(Process);
	return Result;
}

ESecurityExecutionStatus FSecurityManager::Execute(const FSecurityProcessCreateView& View, NTSTATUS& CreationStatus, Argus::Notify::FProcessNotifyPolicy& OutPolicy) const noexcept
{
	if (!View.Child.Object)
	{
		return ESecurityExecutionStatus::FailedInvalidParameter;
	}

	using EFlags = Argus::Policy::EProcessPolicyFlags;
	const uint32 Index = FindFirstMatchingDetectionRule<Argus::Policy::EEventType::ProcessCreate>(View.bExactImagePathAvailable ? View.ImagePath : nullptr, View.CommandLine);
	if (Index != static_cast<uint32>(INDEX_NONE))
	{
		Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "info", "detection_rule_match",
			"pid=%u rule_index=%u\n", View.Child.ProcessId, Index);

		OutPolicy.PolicyRole   = Argus::Policy::EPolicyRole::None;
		OutPolicy.PolicyStatus = Argus::Policy::EPolicyStatus::AccessBlocked;
		return ESecurityExecutionStatus::Completed;
	}

	if (!View.Actor.Object)
	{
		return ESecurityExecutionStatus::FailedInvalidParameter;
	}

	const bool bBlockCreation = ProcessRules.ForEach([&](const FSecurityProcessRule& Rule)
	{
		return Rule.ActorType == EActorType::Process && Rule.Matches(View.Actor.Object, View.Child.Object) &&
			(static_cast<uint32>(Rule.Flags) & static_cast<uint32>(EFlags::ActorBlockChildProcessCreation)) != 0;
	});
	if (bBlockCreation)
	{
		Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "AUDIT", "process.create_detect",
			"role=isolation creator_image=\"%.15s\" creator_pid=%lu child_pid=%lu\n",
			reinterpret_cast<const char*>(PsGetProcessImageFileName(View.Actor.Object)),
			View.Actor.ProcessId,
			View.Child.ProcessId
		);

		OutPolicy.PolicyRole = Argus::Policy::EPolicyRole::IsolatedProcess;
		OutPolicy.PolicyStatus = Argus::Policy::EPolicyStatus::AccessBlocked;
		CreationStatus = STATUS_ACCESS_DENIED;
		return ESecurityExecutionStatus::Blocked;
	}

	return ESecurityExecutionStatus::Completed;
}

ESecurityExecutionStatus FSecurityManager::Execute(const FSecurityImageCreateView& View) noexcept
{
	const FStringView ImagePath(View.ImagePath);
	if (!View.Actor.Object || !View.ImageInfo)
	{
		return ESecurityExecutionStatus::FailedInvalidParameter;
	}

	FSecurityImageRulesExecutionState::FStatePtr State;
	const bool bShouldUnmap = ImageRules.ForEach([&](const FSecurityImageRule& Rule, uint32)
	{
		const bool bRuleMatched = Rule.Match(View.Actor.Object, ImagePath);
		const bool bShouldTrustImage = Argus::Security::VerifyImageTrustSet(*View.ImageInfo, Rule);
		if (!bRuleMatched || bShouldTrustImage)
		{
			return false;
		}
		State = ImageRulesExecutionState.Borrow(Rule.RuleId, Rule.Generation);
		return true;
	});

	if (!bShouldUnmap)
	{
		return ESecurityExecutionStatus::Completed;
	}

	return ApplyImageProtections(View.Actor.Object, View.ImageInfo->ImageBase, State);
}

ESecurityExecutionStatus FSecurityManager::Execute(const FSecurityProcessExitView& View) noexcept
{
	if (View.Exiting.Object)
	{
		ProcessRules.Remove(View.Exiting.Object);
		ImageRules.RemoveForProcess(View.Exiting.Object);
		ProcessRegistry.Remove({ View.Exiting.ProcessId, View.Exiting.CreatedAt });
		return ESecurityExecutionStatus::Completed;
	}
	return ESecurityExecutionStatus::FailedInvalidParameter;
}

ESecurityExecutionStatus FSecurityManager::Execute(const FSecurityHandleView& View) const noexcept
{
	using EFlags = Argus::Policy::EProcessPolicyFlags;
	const OB_PRE_OPERATION_INFORMATION& Information = View.Info;

	const bool bIsInvalidParameter = Information.Parameters == nullptr || Information.Object == nullptr;
	if (bIsInvalidParameter)
	{
		return ESecurityExecutionStatus::FailedInvalidParameter;
	}

	PEPROCESS TargetProcess = nullptr;
	if (Information.ObjectType == *PsProcessType)
	{
		TargetProcess = static_cast<PEPROCESS>(Information.Object);
	}
	else if (Information.ObjectType == *PsThreadType)
	{
		TargetProcess = IoThreadToProcess(static_cast<PETHREAD>(Information.Object));
	}

	PEPROCESS HandleOwnerProcess = nullptr;
	PACCESS_MASK DesiredAccess = nullptr;
	const char* OperationName = nullptr; // logging only
	switch (Information.Operation)
	{
	case OB_OPERATION_HANDLE_CREATE:
		HandleOwnerProcess = PsGetCurrentProcess();
		DesiredAccess = &Information.Parameters->CreateHandleInformation.DesiredAccess;
		OperationName = "CREATE";
		break;
	case OB_OPERATION_HANDLE_DUPLICATE:
		HandleOwnerProcess = static_cast<PEPROCESS>(Information.Parameters->DuplicateHandleInformation.TargetProcess);
		DesiredAccess = &Information.Parameters->DuplicateHandleInformation.DesiredAccess;
		OperationName = "DUPLICATE";
		break;
	default:
		return ESecurityExecutionStatus::FailedInvalidParameter;
	}

	if (HandleOwnerProcess == nullptr || TargetProcess == nullptr)
	{
		return ESecurityExecutionStatus::FailedInvalidParameter;
	}

	const bool bIsAgentTarget = AgentState.IsAgentProcess(TargetProcess);
	if (bIsAgentTarget)
	{
		Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "AUDIT", "handle.detect",
			"operation=%s owner_image=\"%.15s\" owner_pid=%lu target_image=\"%.15s\" target_pid=%lu agent_target=1\n",
			OperationName, reinterpret_cast<const char*>(PsGetProcessImageFileName(HandleOwnerProcess)), HandleToULong(PsGetProcessId(HandleOwnerProcess)),
			reinterpret_cast<const char*>(PsGetProcessImageFileName(TargetProcess)), HandleToULong(PsGetProcessId(TargetProcess)));

		const bool bIsProcess = Information.ObjectType == *PsProcessType;
		if (bIsProcess && (*DesiredAccess & Argus::WIntl::ProcessTerminate) != 0)
		{
			*DesiredAccess &= ~Argus::WIntl::ProcessTerminate;
			return ESecurityExecutionStatus::AccessReduced;
		}

		return ESecurityExecutionStatus::Completed;
	}

	ACCESS_MASK ActorMask  = 0;
	ACCESS_MASK TargetMask = 0;
	ProcessRules.ForEach([&](const FSecurityProcessRule& Rule)
	{
		if (!Rule.Matches(HandleOwnerProcess, TargetProcess))
		{
			// Rule mismatch; keep iteration.
			return false;
		}

		if (Information.ObjectType == *PsProcessType)
		{
			if ((Rule.Flags & EFlags::ActorReduceProcessHandleRights) != EFlags::None)
			{
				ActorMask |= ActorProcessRemoveMask;
			}
			if ((Rule.Flags & EFlags::TargetReduceProcessHandleRights) != EFlags::None)
			{
				TargetMask = TargetProcessRemoveMask;
			}
		}
		else if (Information.ObjectType == *PsThreadType)
		{
			if ((Rule.Flags & EFlags::ActorReduceThreadHandleRights) != EFlags::None)
			{
				ActorMask |= ThreadRemoveMask;
			}
			if ((Rule.Flags & EFlags::TargetReduceThreadHandleRights) != EFlags::None)
			{
				TargetMask = ThreadRemoveMask;
			}
		}
		
		// Keep iteration.
		return false;
	});

	if (ActorMask == 0 && TargetMask == 0)
	{
		return ESecurityExecutionStatus::Completed;
	}

	const ACCESS_MASK Before = *DesiredAccess;
	if (NT_SUCCESS(ShouldAllowProcessAccess(HandleOwnerProcess, TargetProcess)))
	{
		if (HandleOwnerProcess != TargetProcess && (Before & (TargetMask | ActorMask)))
		{
			Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "INFO", "handle.reduction_skipped",
				"owner_image=\"%.15s\" owner_pid=%lu target_image=\"%.15s\" target_pid=%lu\n",
				reinterpret_cast<const char*>(PsGetProcessImageFileName(HandleOwnerProcess)), HandleToULong(PsGetProcessId(HandleOwnerProcess)),
				reinterpret_cast<const char*>(PsGetProcessImageFileName(TargetProcess)), HandleToULong(PsGetProcessId(TargetProcess)));
		}

		return ESecurityExecutionStatus::Completed;
	}

	auto Reduce = [&](ACCESS_MASK Mask, const char* Role)
	{
		const ACCESS_MASK Previous = *DesiredAccess;
		const ACCESS_MASK Removed = Previous & Mask;
		if (!Removed)
		{
			return;
		}

		*DesiredAccess = Previous & ~Mask;
		Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "handle.rights_reduced",
			"role=%s operation=%s owner_image=\"%.15s\" owner_pid=%lu target_image=\"%.15s\" target_pid=%lu removed=0x%X access_before=0x%X access_after=0x%X\n",
			Role, OperationName, reinterpret_cast<const char*>(PsGetProcessImageFileName(HandleOwnerProcess)), HandleToULong(PsGetProcessId(HandleOwnerProcess)),
			reinterpret_cast<const char*>(PsGetProcessImageFileName(TargetProcess)), HandleToULong(PsGetProcessId(TargetProcess)),
			Removed, Previous, *DesiredAccess);
	};

	Reduce(TargetMask, "protected");
	Reduce(ActorMask, "isolation");

	return Before != *DesiredAccess ? ESecurityExecutionStatus::AccessReduced : ESecurityExecutionStatus::Completed;
}

NODISCARD NTSTATUS FSecurityManager::WIntlReduceTargetProcessMasksImpl(PEPROCESS HandleOwner, PEPROCESS InOptTargetProcess, ACCESS_MASK RightsToRemove)
{
	const bool bIsInvalidParamenter = HandleOwner == nullptr && InOptTargetProcess == nullptr;
	if (bIsInvalidParamenter)
	{
		return STATUS_INVALID_PARAMETER;
	}

	struct FAccessReducer
	{
		static FORCEINLINE PVOID GetObjectHeader(const FWIntlDynamic& WInltDynamic, PHANDLE_TABLE_ENTRY HandleTableEntry)
		{
#if defined(_M_X64) || defined(_M_ARM64)
			const auto& Descriptor = WInltDynamic.GetDynamicDataDescriptor();
			if (Descriptor.ObDecodeShift != FWIntlDynamicDataDescriptor::UnsupportedField)
			{
				LONG_PTR object = (LONG_PTR)(HandleTableEntry->Object);
				object >>= Descriptor.ObDecodeShift;
				object <<= 4;

				return (PVOID)object;
			}
			else
			{
				return nullptr;
			}
#else
			return static_cast<void*>(((ULONG_PTR)(HandleTableEntry->Object) & ~OBJ_HANDLE_ATTRIBUTES));
#endif
		}

		static FORCEINLINE bool InvokeReduce(PHANDLE_TABLE_ENTRY LocalHandleTableEntry, PHANDLE_TABLE, HANDLE LocalHandle, const FWIntlDynamic& WIntlDynamic, PEPROCESS LocalOwner, PEPROCESS LocalTargetProcess, ACCESS_MASK LocalRightsToRemove, NTSTATUS& UpdateStatus)
		{
			const bool bIsKernelHandle = reinterpret_cast<LONG_PTR>(LocalHandle) < 0;
			if (bIsKernelHandle)
			{
				// Is kernel handle. Keep iteration.
				return false;
			}

			POBJECT_HEADER ObjectHeader = static_cast<POBJECT_HEADER>(FAccessReducer::GetObjectHeader(WIntlDynamic, LocalHandleTableEntry));
			if (ObjectHeader == nullptr)
			{
				UpdateStatus = STATUS_NOT_SUPPORTED;
				Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "handle.reduction_unavailable",
					"reason=object_header_unavailable rights_to_remove=0x%lX\n", LocalRightsToRemove);
				return true;
			}

			PVOID Object = static_cast<PVOID>(&ObjectHeader->Body);
			POBJECT_TYPE ObjectType = ObGetObjectType(Object);

			if (ObjectType == *PsProcessType)
			{
				const bool bIsTargetItself = Object == LocalOwner;
				const bool bIsSpecifiedTargetMismatch = LocalTargetProcess != nullptr && Object != LocalTargetProcess;
				if (bIsTargetItself || bIsSpecifiedTargetMismatch)
				{
					// Keep iteration.
					return false;
				}

				const bool bShouldAllow = NT_SUCCESS(FSecurityManager::ShouldAllowProcessAccess(LocalOwner, static_cast<PEPROCESS>(Object)));
				if (bShouldAllow)
				{
					// Keep iteration.
					return false;
				}

				const ACCESS_MASK GrantedRights = LocalHandleTableEntry->GrantedAccess & Argus::WIntl::ObjectGrantedAccessMask;
				const ACCESS_MASK RemovedRights = GrantedRights & LocalRightsToRemove;
				if (RemovedRights != 0)
				{
					LocalHandleTableEntry->GrantedAccess &= ~RemovedRights;
				}
			}

			// Keep iteration.
			return false;
		}
	};

	FWIntlDynamic& WIntlDynamic = GDriverContext->GetWIntlDynamic();
	NTSTATUS UpdateStatus = STATUS_INSUFFICIENT_RESOURCES;
	
	TPageArray<PEPROCESS> OwnerProcesses;
	EContainerStatus OwnerProcessInitStatus = EContainerStatus::AllocationFailed;
	if (HandleOwner == nullptr)
	{
		UpdateStatus = CollectReferencedProcesses(OwnerProcesses);
		if (NT_SUCCESS(UpdateStatus))
		{
			OwnerProcessInitStatus = EContainerStatus::Success;
		}
	}
	else
	{
		OwnerProcessInitStatus = OwnerProcesses.InitializeFromCopy(&HandleOwner, 1);
		if (OwnerProcessInitStatus == EContainerStatus::Success)
		{
			UpdateStatus = STATUS_SUCCESS;
			ObReferenceObject(HandleOwner);
		}
	}

	if (OwnerProcessInitStatus != EContainerStatus::Success)
	{
		Argus::KernelLogging::Write(DPFLTR_ERROR_LEVEL, "ERROR", "handle.reduction_failed",
			"reason=owner_list_init_failed owner_pid=%lu target_pid=%lu collected_owners=%ld status=0x%08lX\n",
			HandleOwner ? HandleToULong(PsGetProcessId(HandleOwner)) : 0UL,
			InOptTargetProcess ? HandleToULong(PsGetProcessId(InOptTargetProcess)) : 0UL,
			static_cast<LONG>(OwnerProcesses.Num()), static_cast<ULONG>(UpdateStatus));
		for (int32 Index = 0; Index < OwnerProcesses.Num(); ++Index)
		{
			ObDereferenceObject(OwnerProcesses[Index]);
		}

		return UpdateStatus;
	}

	for (auto Iter = OwnerProcesses.Begin(); Iter != OwnerProcesses.End(); ++Iter)
	{
		// The system handle table contains kernel handles, enumerated as table-relative values.
		if (*Iter == PsInitialSystemProcess)
		{
			continue;
		}

		NTSTATUS OwnerStatus = STATUS_SUCCESS;
		const NTSTATUS EnumStatus = WIntlDynamic.EnumerateProcessHandles(*Iter, FAccessReducer::InvokeReduce, WIntlDynamic, *Iter, InOptTargetProcess, RightsToRemove, OwnerStatus);
		if (!NT_SUCCESS(EnumStatus))
		{
			OwnerStatus = EnumStatus;
			Argus::KernelLogging::Write(DPFLTR_ERROR_LEVEL, "ERROR", "handle.reduction_failed",
				"reason=enumeration_failed owner_pid=%lu status=0x%08lX rights_to_remove=0x%lX\n",
				HandleToULong(PsGetProcessId(*Iter)), static_cast<ULONG>(EnumStatus), RightsToRemove);
		}
		if (NT_SUCCESS(UpdateStatus) && !NT_SUCCESS(OwnerStatus))
		{
			UpdateStatus = OwnerStatus;
		}
	}

	if (NT_SUCCESS(UpdateStatus))
	{
		Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "INFO", "handle.enumeration_succeeded",
			"status=0x%08lX rights_to_remove=0x%lX\n", static_cast<ULONG>(UpdateStatus), RightsToRemove);
	}

	for (int32 Index = 0; Index < OwnerProcesses.Num(); ++Index)
	{
		ObDereferenceObject(OwnerProcesses[Index]);
	}

	return UpdateStatus;
}

NODISCARD ESecurityExecutionStatus FSecurityManager::ApplyImageProtections(PEPROCESS Process, PVOID ImageBase, const FSecurityImageRulesExecutionState::FStatePtr& State) noexcept
{
	if (!Process || !ImageBase || !State)
	{
		Argus::KernelLogging::Write(DPFLTR_ERROR_LEVEL, "ERROR", "image.invalid_parameter",
			"pid=%lu has_process=%u image_base=%p has_state=%u status=0x%08lX\n",
			Process ? HandleToULong(PsGetProcessId(Process)) : 0UL, Process ? 1U : 0U,
			ImageBase, State ? 1U : 0U, static_cast<ULONG>(STATUS_INVALID_PARAMETER));
		return ESecurityExecutionStatus::FailedInvalidParameter;
	}

	struct FImageProtectionToDeferApcContext
	{
		KAPC Apc;
		PEPROCESS Process;
		PVOID ImageBase;
		FSecurityImageRulesExecutionState::FStatePtr State;

		FORCEINLINE FImageProtectionToDeferApcContext(PEPROCESS InProcess, PVOID InBase, const FSecurityImageRulesExecutionState::FStatePtr& InState) noexcept
			: Apc()
			, Process(InProcess)
			, ImageBase(InBase)
			, State(InState)
		{
			ObReferenceObject(Process);
		}

		void Release() noexcept
		{
			ObDereferenceObject(Process);
			DestructItem(this);
			FKrnlMemory::Free(this);
		}
	};

	using EFailureStage = FSecurityImageRuleExecutionState::EFailureStage;
	{
		TNonPageArrayLock::FGuard Guard(State->StateLock);
		++State->EnforcementRequests;
	}

	auto* NormalContext = static_cast<FImageProtectionToDeferApcContext*>(FKrnlMemory::Malloc(POOL_FLAG_NON_PAGED, sizeof(FImageProtectionToDeferApcContext), 'cpAK'));
	if (NormalContext == nullptr)
	{
		Argus::KernelLogging::Write(DPFLTR_ERROR_LEVEL, "ERROR", "image.apc_schedule_failed",
			"apc=first stage=allocation pid=%lu image_base=%p status=0x%08lX\n",
			HandleToULong(PsGetProcessId(Process)), ImageBase, static_cast<ULONG>(STATUS_INSUFFICIENT_RESOURCES));
		TNonPageArrayLock::FGuard Guard(State->StateLock);
		++State->FirstApc.SchedulingFailures;
		State->FirstApc.LastFailureStage = EFailureStage::ApcAllocation;
		State->FirstApc.LastFailureStatus = STATUS_INSUFFICIENT_RESOURCES;
		return ESecurityExecutionStatus::FailedInsufficientResources;
	}

	ConstructItem(NormalContext, Process, ImageBase, State);

	auto ApcKernelRoutine = [](PRKAPC Apc, PKNORMAL_ROUTINE* NormalRoutine, PVOID* NormalContext, PVOID* SystemArgument1, PVOID* SystemArgument2) -> void
	{
		// User APC delivery is the trigger. Suppress the user callback before deferring the work.
		*NormalRoutine = nullptr;

		CORE_UNREFERENCED_PARAMETER(NormalContext);
		CORE_UNREFERENCED_PARAMETER(SystemArgument2);

		auto* Context = CONTAINING_RECORD(Apc, FImageProtectionToDeferApcContext, Apc);
		auto* Manager = static_cast<FSecurityManager*>(*SystemArgument1);
		const NTSTATUS Status = Manager->DeferApplyImageProtections(Context->Process, Context->ImageBase, Context->State);
		if (!NT_SUCCESS(Status))
		{
			Argus::KernelLogging::Write(DPFLTR_ERROR_LEVEL, "ERROR", "image.defer_failed",
				"apc=second pid=%lu image_base=%p status=0x%08lX\n",
				HandleToULong(PsGetProcessId(Context->Process)), Context->ImageBase, static_cast<ULONG>(Status));
		}
		Context->Release();
	};

	auto ApcNormalRoutine = [](PVOID NormalContext, PVOID SystemArgument1, PVOID SystemArgument2) -> void
	{
		CORE_UNREFERENCED_PARAMETER(NormalContext);
		CORE_UNREFERENCED_PARAMETER(SystemArgument1);
		CORE_UNREFERENCED_PARAMETER(SystemArgument2);
	};

	auto ApcRundownRoutineFunc = [](PKAPC Apc) -> void
	{
		static_assert(FIELD_OFFSET(FImageProtectionToDeferApcContext, Apc) == 0, "Apc must be the first member of FImageProtectionToDeferApcContext to ensure safe memory deallocation.");
		auto* Context = CONTAINING_RECORD(Apc, FImageProtectionToDeferApcContext, Apc);
		{
			TNonPageArrayLock::FGuard Guard(Context->State->StateLock);
			++Context->State->FirstApc.ApcRundowns;
		}

		Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "image.apc_rundown",
			"apc=first pid=%lu image_base=%p\n", HandleToULong(PsGetProcessId(Context->Process)), Context->ImageBase);
		Context->Release();
	};

	KeInitializeApc(&NormalContext->Apc, KeGetCurrentThread(), OriginalApcEnvironment, ApcKernelRoutine, ApcRundownRoutineFunc, ApcNormalRoutine, UserMode, nullptr);

	bool bInsertSucceed = KeInsertQueueApc(&NormalContext->Apc, this, nullptr, IO_NO_INCREMENT);
	if (!bInsertSucceed)
	{
		{
			TNonPageArrayLock::FGuard Guard(State->StateLock);
			++State->FirstApc.SchedulingFailures;
			State->FirstApc.LastFailureStage = EFailureStage::ApcInsertion;
			State->FirstApc.LastFailureStatus = STATUS_INTERNAL_ERROR;
		}

		Argus::KernelLogging::Write(DPFLTR_ERROR_LEVEL, "ERROR", "image.apc_schedule_failed",
			"apc=first stage=insertion pid=%lu image_base=%p status=0x%08lX\n",
			HandleToULong(PsGetProcessId(Process)), ImageBase, static_cast<ULONG>(STATUS_INTERNAL_ERROR));
		NormalContext->Release();
		return ESecurityExecutionStatus::FailedUnknown;
	}

	KeTestAlertThread(UserMode);

	return ESecurityExecutionStatus::Deferred;
}

NODISCARD NTSTATUS FSecurityManager::DeferApplyImageProtections(PEPROCESS Process, PVOID ImageBase, const FSecurityImageRulesExecutionState::FStatePtr& State)
{
	CORE_CHECK(KeGetCurrentIrql() <= APC_LEVEL);

	struct FImageProtectionImplApcContext
	{
		KAPC Apc;
		PEPROCESS Process;
		PVOID ImageBase;
		FSecurityImageRulesExecutionState::FStatePtr State;

		FORCEINLINE FImageProtectionImplApcContext(PEPROCESS InProcess, PVOID InBase, const FSecurityImageRulesExecutionState::FStatePtr& InState) noexcept
			: Apc()
			, Process(InProcess)
			, ImageBase(InBase)
			, State(InState)
		{
			ObReferenceObject(Process);
		}

		void Release() noexcept
		{
			ObDereferenceObject(Process);
			DestructItem(this);
			FKrnlMemory::Free(this);
		}
	};

	using EFailureStage = FSecurityImageRuleExecutionState::EFailureStage;

	auto* NormalContext = static_cast<FImageProtectionImplApcContext*>(FKrnlMemory::Malloc(POOL_FLAG_NON_PAGED, sizeof(FImageProtectionImplApcContext), 'cpAK'));
	if (NormalContext == nullptr)
	{
		TNonPageArrayLock::FGuard Guard(State->StateLock);
		++State->SecondApc.SchedulingFailures;
		State->SecondApc.LastFailureStage = EFailureStage::ApcAllocation;
		State->SecondApc.LastFailureStatus = STATUS_INSUFFICIENT_RESOURCES;
		return STATUS_INSUFFICIENT_RESOURCES;
	}

	// Q. Why does the APC take its own process reference after an image rule matches?
	//
	// A. The image-load callback releases its reference after Execute returns.
	// A process-specific rule can be removed while the APC is queued, and a
	// path-only rule can match without holding a process reference at all.
	// The APC releases its reference after execution, on rundown, or if queueing fails.
	ConstructItem(NormalContext, Process, ImageBase, State);

	auto ApcKernelRoutine = [](PRKAPC Apc, PKNORMAL_ROUTINE* NormalRoutine, PVOID* NormalContext, PVOID* SystemArgument1, PVOID* SystemArgument2) -> void
	{
		CORE_UNREFERENCED_PARAMETER(Apc);
		CORE_UNREFERENCED_PARAMETER(NormalRoutine);
		CORE_UNREFERENCED_PARAMETER(NormalContext);
		CORE_UNREFERENCED_PARAMETER(SystemArgument1);
		CORE_UNREFERENCED_PARAMETER(SystemArgument2);
	};

	auto ApcNormalRoutine = [](PVOID NormalContext, PVOID SystemArgument1, PVOID SystemArgument2) -> void
	{
		auto* Manager = static_cast<FSecurityManager*>(SystemArgument1);
		CORE_UNREFERENCED_PARAMETER(SystemArgument2);

		CORE_CHECK(NormalContext  != nullptr);

		FImageProtectionImplApcContext* Context = static_cast<FImageProtectionImplApcContext*>(NormalContext);

		auto& Execution = *Context->State.Get();
		bool bAttempt;
		{
			TNonPageArrayLock::FGuard Guard(Execution.StateLock);
			bAttempt = Execution.bActive;
			if (bAttempt)
			{
				++Execution.UnmapAttempts;
			}
			else
			{
				++Execution.PolicyCancellations;
			}
		}
		if (bAttempt)
		{
			const NTSTATUS Status = Manager->ApplyImageProtectionsImpl(Context->Process, Context->ImageBase);
			TNonPageArrayLock::FGuard Guard(Execution.StateLock);
			if (NT_SUCCESS(Status))
			{
				++Execution.UnmapSuccesses;
			}
			else
			{
				++Execution.UnmapFailures;
				Execution.SecondApc.LastFailureStage = EFailureStage::Unmap;
				Execution.SecondApc.LastFailureStatus = Status;
			}
		}
		else
		{
			Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "INFO", "image.policy_cancelled",
				"apc=second pid=%lu image_base=%p\n", HandleToULong(PsGetProcessId(Context->Process)), Context->ImageBase);
		}

		Context->Release();
	};

	auto ApcRundownRoutineFunc = [](PKAPC Apc) -> void
	{
		static_assert(FIELD_OFFSET(FImageProtectionImplApcContext, Apc) == 0, "Apc must be the first member of FImageProtectionImplApcContext to ensure safe memory deallocation.");
		auto* Context = CONTAINING_RECORD(Apc, FImageProtectionImplApcContext, Apc);
		{
			TNonPageArrayLock::FGuard Guard(Context->State->StateLock);
			++Context->State->SecondApc.ApcRundowns;
		}

		Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "image.apc_rundown",
			"apc=second pid=%lu image_base=%p\n", HandleToULong(PsGetProcessId(Context->Process)), Context->ImageBase);
		Context->Release();
	};

	KeInitializeApc(&NormalContext->Apc, KeGetCurrentThread(), OriginalApcEnvironment, ApcKernelRoutine, ApcRundownRoutineFunc, ApcNormalRoutine, KernelMode, NormalContext);

	bool bInsertSucceed = KeInsertQueueApc(&NormalContext->Apc, this, nullptr, IO_NO_INCREMENT);
	if (!bInsertSucceed)
	{
		{
			TNonPageArrayLock::FGuard Guard(State->StateLock);
			++State->SecondApc.SchedulingFailures;
			State->SecondApc.LastFailureStage = EFailureStage::ApcInsertion;
			State->SecondApc.LastFailureStatus = STATUS_INTERNAL_ERROR;
		}

		NormalContext->Release();
		return STATUS_INTERNAL_ERROR;
	}

	return STATUS_PENDING;
}

NODISCARD NTSTATUS FSecurityManager::ApplyImageProtectionsImpl(PEPROCESS Process, PVOID ImageBase)
{
	KAPC_STATE ApcState{};
	
	bool bAttachToTarget = (Process != PsGetCurrentProcess());
	if (bAttachToTarget)
	{
		KeStackAttachProcess(Process, &ApcState);
	}

	NTSTATUS Status = ZwUnmapViewOfSection(ZwCurrentProcess(), ImageBase);

	if (bAttachToTarget)
	{
		KeUnstackDetachProcess(&ApcState);
	}

	if (NT_SUCCESS(Status))
	{
		Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "INFO", "image.unmap_succeeded",
			"pid=%lu image_base=%p\n", HandleToULong(PsGetProcessId(Process)), ImageBase);
		// TODO: Minifilter에서 추가 차단 정책 등록
	}
	else 
	{
		Argus::KernelLogging::Write(DPFLTR_ERROR_LEVEL, "ERROR", "image.unmap_failed",
			"pid=%lu image_base=%p status=0x%08lX\n",
			HandleToULong(PsGetProcessId(Process)), ImageBase, static_cast<ULONG>(Status));
		return Status;
	}

	return STATUS_SUCCESS;
}

//NODISCARD NTSTATUS FSecurityManager::ApplyImageProtectionsImplWhenApcsDisabled(PEPROCESS Process, PVOID ImageBase, PFILE_OBJECT FileObject)
//{
//	CORE_ASSERT(GDriverContext != nullptr);
//
//	struct FImageProtectionApcContext
//	{
//		KAPC Apc;
//		PEPROCESS Process;
//		PVOID ImageBase;
//		PFILE_OBJECT FileObject;
//	} *NormalContext;
//
//	NormalContext = static_cast<FImageProtectionApcContext*>(FKrnlMemory::Malloc(POOL_FLAG_NON_PAGED, sizeof(FImageProtectionApcContext), 'cpAK'));
//	if (NormalContext == nullptr)
//	{
//		return STATUS_INSUFFICIENT_RESOURCES;
//	}
//	
//	NormalContext->Process	  = Process;
//	NormalContext->ImageBase  = ImageBase;
//	NormalContext->FileObject = FileObject;
//
//	auto ApcKernelRoutine = [](PRKAPC Apc, PKNORMAL_ROUTINE* NormalRoutine, PVOID* NormalContext, PVOID* SystemArgument1, PVOID* SystemArgument2) -> void
//	{
//		CORE_UNREFERENCED_PARAMETER(Apc);
//		CORE_UNREFERENCED_PARAMETER(NormalRoutine);
//		CORE_UNREFERENCED_PARAMETER(NormalContext);
//		CORE_UNREFERENCED_PARAMETER(SystemArgument1);
//		CORE_UNREFERENCED_PARAMETER(SystemArgument2);
//	};
//
//	auto ApcNormalRoutine = [](PVOID NormalContext, PVOID SystemArgument1, PVOID SystemArgument2) -> void
//	{
//		CORE_UNREFERENCED_PARAMETER(SystemArgument1);
//		CORE_UNREFERENCED_PARAMETER(SystemArgument2);
//
//		CORE_CHECK(GDriverContext != nullptr);
//		CORE_CHECK(NormalContext != nullptr);
//
//		FImageProtectionApcContext* Context = static_cast<FImageProtectionApcContext*>(NormalContext);
//		
//		auto& This = GDriverContext->GetSecurityManager();
//		NTSTATUS Status = This.ApplyImageProtectionsImpl(Context->Process, Context->ImageBase, Context->FileObject);
//		if (!NT_SUCCESS(Status))
//		{
//			// Failed Log
//		}
//
//		FKrnlMemory::Free(Context);
//	};
//
//	auto ApcRundownRoutineFunc = [](PKAPC Apc) -> void
//	{
//		static_assert(FIELD_OFFSET(FImageProtectionApcContext, Apc) == 0, "Apc must be the first member of FImageProtectionApcContext to ensure safe memory deallocation.");
//		FKrnlMemory::Free(Apc);
//	};
//
//	KeInitializeApc(&NormalContext->Apc, KeGetCurrentThread(), OriginalApcEnvironment, ApcKernelRoutine, ApcRundownRoutineFunc, ApcNormalRoutine, KernelMode, NormalContext);
//
//	bool bInsertSucceed = KeInsertQueueApc(&NormalContext->Apc, nullptr, nullptr, IO_NO_INCREMENT);
//	if (!bInsertSucceed)
//	{
//		// TODO: Failed Log
//		FKrnlMemory::Free(NormalContext);
//		return STATUS_INTERNAL_ERROR;
//	}
//
//	return STATUS_PENDING;
//}

NODISCARD NTSTATUS FSecurityManager::ShouldAllowProcess(PEPROCESS Process)
{
	if (Process == nullptr)
	{
		return STATUS_INVALID_PARAMETER;
	}

	auto CallerProtection = PsGetProcessProtection(Process);
	
	const bool bIsCallerProtected = CallerProtection.Type == PsProtectedTypeProtected;
	if (!bIsCallerProtected)
	{
		return STATUS_ACCESS_DENIED;
	}

	return STATUS_SUCCESS;
}

NODISCARD NTSTATUS FSecurityManager::ShouldAllowProcessAccess(PEPROCESS HandleOwner, PEPROCESS TargetProcess)
{
	if (HandleOwner == nullptr)
	{
		return STATUS_INVALID_PARAMETER;
	}
	if (TargetProcess == nullptr)
	{
		return STATUS_INVALID_PARAMETER;
	}

	auto CallerProtection = PsGetProcessProtection(HandleOwner);
	auto TargetProtection = PsGetProcessProtection(TargetProcess);

	const bool bIsCallerProtected = CallerProtection.Type == PsProtectedTypeProtected;
	const bool bShouldAllow = bIsCallerProtected || CallerProtection.Type > TargetProtection.Type;
	if (!bShouldAllow)
	{
		return STATUS_ACCESS_DENIED;
	}

	return STATUS_SUCCESS;
}

bool FSecurityManager::TryGetProcess(
	PEPROCESS Process, FSecurityProcess& OutProcess) const noexcept
{
	return ProcessRegistry.TryGet(GetProcessInstanceKey(Process), OutProcess);
}
