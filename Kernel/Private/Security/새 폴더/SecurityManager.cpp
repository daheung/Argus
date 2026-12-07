#include "Kernel/Private/Security/새 폴더/SecurityManager.h"
#include "Kernel/Private/DriverContext.h"
#include "Kernel/Private/Logging.h"

namespace
{
	FSecurityProcessInstanceKey GetProcessInstanceKey(PEPROCESS Process) noexcept
	{
		if (Process == nullptr)
		{
			return {};
		}
		return { HandleToULong(PsGetProcessId(Process)),
			PsGetProcessCreateTimeQuadPart(Process) };
	}
}

bool FSecurityManager::RegisterProcessRule(PEPROCESS Actor, PEPROCESS Target, Argus::Policy::EProcessPolicyFlags Flags, bool& AlreadyRegistered) noexcept
{
	// TODO: After publishing the rule, revoke disallowed rights on existing handles that match its actor and target.
	using EFlags = Argus::Policy::EProcessPolicyFlags;
	if ((static_cast<uint32>(Flags) & static_cast<uint32>(EFlags::ActorReduceProcessHandleRights)) != 0)
	{
		constexpr ACCESS_MASK RemoveMask = 
			Argus::WIntl::ProcessTerminate		|	// Terminate the target process.
			Argus::WIntl::ProcessCreateThread	|	// Create a thread in the target process.
			Argus::WIntl::ProcessVMOperation	|	// Change the target process's address space.
			Argus::WIntl::ProcessVMWrite		|	// Write to the target process's memory.
			Argus::WIntl::ProcessDupHandle		|	// Duplicate handles to or from the target process.
			Argus::WIntl::ProcessCreateProcess	|	// Use the target process as a new process's parent.
			Argus::WIntl::ProcessSuspendResume;		// Suspend or resume the target process.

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

	return ProcessRules.Register(Actor, Target, Flags, AlreadyRegistered);
}

ESecurityProcessRegisterResult FSecurityManager::RegisterSelectedProcess(
	const FSecurityProcessCreateView& Request) noexcept
{
	if (Request.Child.Object == nullptr)
	{
		return ESecurityProcessRegisterResult::Unavailable;
	}
	const FSecurityProcessInstanceKey Creator{
		Request.Initiator.ProcessId, Request.Initiator.CreatedAt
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

FSecurityExecutionResult FSecurityManager::Execute(const FSecurityProcessCreateView& View) const noexcept
{
	using EFlags = Argus::Policy::EProcessPolicyFlags;
	const uint32 Index = FindFirstMatchingDetectionRule<Argus::Policy::EEventType::ProcessCreate>(
		View.bExactImagePathAvailable ? View.ImagePath : nullptr, View.CommandLine);
	if (Index != static_cast<uint32>(INDEX_NONE))
	{
		FSecurityExecutionResult Result{};
		Result.DetectionRuleIndex = Index;
		return Result;
	}
	return EvaluateProcessRules(View.Initiator.Object, View.Child.Object, EFlags::ActorBlockChildProcessCreation, EFlags::None);
}

void FSecurityManager::Execute(const FSecurityProcessExitView& View) noexcept
{
	if (View.Exiting.Object)
	{
		ProcessRules.Remove(View.Exiting.Object);
		ProcessRegistry.Remove({View.Exiting.ProcessId, View.Exiting.CreatedAt});
	}
}

FSecurityExecutionResult FSecurityManager::Execute(const FSecurityHandleCreateView& View) const noexcept
{
	return EvaluateHandle(View);
}

FSecurityExecutionResult FSecurityManager::Execute(const FSecurityHandleDuplicateView& View) const noexcept
{
	return EvaluateHandle(View);
}

FSecurityExecutionResult FSecurityManager::EvaluateHandle(const FSecurityHandleView& View) const noexcept
{
	using EFlags = Argus::Policy::EProcessPolicyFlags;
	if (View.TargetKind == ESecurityTargetKind::Process)
	{
		return EvaluateProcessRules(View.Recipient.Object, View.TargetProcess.Object, EFlags::ActorReduceProcessHandleRights, EFlags::TargetReduceProcessHandleRights);
	}
	if (View.TargetKind == ESecurityTargetKind::Thread)
	{
		return EvaluateProcessRules(View.Recipient.Object, View.TargetProcess.Object, EFlags::None, EFlags::TargetReduceThreadHandleRights);
	}

	return {};
}

FSecurityExecutionResult FSecurityManager::EvaluateProcessRules(PEPROCESS Actor, PEPROCESS Target, Argus::Policy::EProcessPolicyFlags ActorAction, Argus::Policy::EProcessPolicyFlags TargetAction) const noexcept
{
	using EFlags = Argus::Policy::EProcessPolicyFlags;
	FSecurityExecutionResult Result{};
	if (!Actor || !Target)
	{
		return Result;
	}

	bool ApplyActorAction = false;
	ProcessRules.ForEach([&](const FSecurityProcessRule& Rule)
	{
		if (Rule.Matches(Actor, Target))
		{
			const uint32 Flags = static_cast<uint32>(Rule.Flags);
			Result.HasActorRule		  |= Rule.AppliesToActor();
			Result.ReduceTargetRights |= Rule.TargetType == ETargetType::Process && (Flags & static_cast<uint32>(TargetAction)) != 0;
			ApplyActorAction |= Rule.ActorType == EActorType::Process && (Flags & static_cast<uint32>(ActorAction)) != 0;
		}

		// Keep iteration.
		return false;
	});

	Result.BlockCreation	 = ApplyActorAction && ActorAction == EFlags::ActorBlockChildProcessCreation;
	Result.ReduceActorRights = ApplyActorAction && ActorAction == EFlags::ActorReduceProcessHandleRights;
	return Result;
}

NODISCARD NTSTATUS FSecurityManager::WIntlReduceTargetProcessMasksImpl(PEPROCESS HandleOwner, PEPROCESS InOptTargetProcess, ACCESS_MASK RightsToRemove)
{
	if (!HandleOwner)
	{
		return STATUS_INVALID_PARAMETER;
	}

	struct FReducer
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

			POBJECT_HEADER ObjectHeader = static_cast<POBJECT_HEADER>(FReducer::GetObjectHeader(WIntlDynamic, LocalHandleTableEntry));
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
				if (bIsTargetItself || bIsSpecifiedTargetMismatch ||
					NT_SUCCESS(FSecurityManager::ShouldAllowProcessAccess(LocalOwner, static_cast<PEPROCESS>(Object))))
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
	NTSTATUS UpdateStatus = STATUS_SUCCESS;
	NTSTATUS ReduceSuccess = WIntlDynamic.EnumerateProcessHandles(HandleOwner, FReducer::InvokeReduce, WIntlDynamic, HandleOwner, InOptTargetProcess, RightsToRemove, UpdateStatus);
	if (!NT_SUCCESS(ReduceSuccess))
	{
		Argus::KernelLogging::Write(DPFLTR_ERROR_LEVEL, "ERROR", "handle.reduction_failed",
			"reason=enumeration_failed status=0x%08lX rights_to_remove=0x%lX\n",
			static_cast<ULONG>(ReduceSuccess), RightsToRemove);
		return ReduceSuccess;
	}

	Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "INFO", "handle.enumeration_succeeded",
		"status=0x%08lX update_status=0x%08lX rights_to_remove=0x%lX\n",
		static_cast<ULONG>(ReduceSuccess), static_cast<ULONG>(UpdateStatus), RightsToRemove);

	return UpdateStatus;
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

	Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "INFO", "handle.reduction_skipped",
		"owner_image=\"%.15s\" owner_pid=%lu target_image=\"%.15s\" target_pid=%lu\n",
		reinterpret_cast<const char*>(PsGetProcessImageFileName(HandleOwner)), HandleToULong(PsGetProcessId(HandleOwner)),
		reinterpret_cast<const char*>(PsGetProcessImageFileName(TargetProcess)), HandleToULong(PsGetProcessId(TargetProcess)));
	return STATUS_SUCCESS;
}

bool FSecurityManager::TryGetProcess(
	PEPROCESS Process, FSecurityProcess& OutProcess) const noexcept
{
	return ProcessRegistry.TryGet(GetProcessInstanceKey(Process), OutProcess);
}
