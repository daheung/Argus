#include "Kernel/Private/Security/새 폴더/SecurityManager.h"
#include "Kernel/Private/DriverContext.h"
#include "Kernel/Private/Logging.h"
#include "Kernel/Public/Containers/KrnlMemory.h"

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

FSecurityExecutionResult FSecurityManager::Execute(const FSecurityImageCreateView& View) noexcept
{
	const FStringView ImagePath(View.ImagePath);
	FSecurityExecutionResult Result{};

	ImageRules.ForEach([&](const FSecurityImageRule& Rule, uint32 Index)
	{
		if (Rule.Match(View.Actor.Object, ImagePath))
		{
			Result.HasImageRule = true;
			Result.HasActorRule |= Rule.Actor != nullptr;
			if (View.ImageInfo && !Argus::Security::VerifyImageTrustSet(*View.ImageInfo, Rule))
			{
				Result.DetectionRuleIndex = Index;
				Result.NeedsImageContentVerification |= Rule.bVerifyContentsIfUntrusted;
			}
		}
		return false;
	});

	// WARNING: ForEach has released the read lock. A concurrent removal can make the
	// saved index refer to a different rule or put it outside the array (TOCTOU).
	if (Result.DetectionRuleIndex != INDEX_NONE)
	{
		const FSecurityImageRule& Rule = this->ImageRules[Result.DetectionRuleIndex];
		// WARNING: A concurrent removal or reallocation can invalidate Rule during this call.
		// Deferred APC work can also outlive the callback's Process and FileObject references;
		// the saved ImageBase may identify a different mapping by then.
		NTSTATUS Status = this->ApplyImageProtections(View.Actor.Object, View, Rule);
		if (!NT_SUCCESS(Status))
		{
			// Failed Log
			Result.BlockCreation = false;
		}
	}

	return Result;
}

void FSecurityManager::Execute(const FSecurityProcessExitView& View) noexcept
{
	if (View.Exiting.Object)
	{
		ProcessRules.Remove(View.Exiting.Object);
		ImageRules.RemoveForProcess(View.Exiting.Object);
		ProcessRegistry.Remove({ View.Exiting.ProcessId, View.Exiting.CreatedAt });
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

NODISCARD NTSTATUS FSecurityManager::ApplyImageProtections(PEPROCESS Process, const FSecurityImageCreateView& ImageView, const FSecurityImageRule& Rule) noexcept
{
	const bool bIsInvalidRule = Rule.Actor == nullptr && Rule.Image.IsEmpty();
	const bool bIsInvalidParameter = !Process || Process != ImageView.Actor.Object || !ImageView.ImageInfo;
	if (bIsInvalidParameter || bIsInvalidRule)
	{
		return STATUS_INVALID_PARAMETER;
	}

	if (!Rule.Match(Process, FStringView{ ImageView.ImagePath }))
	{
		return STATUS_FAIL_CHECK;
	}

	// Check image verifiy
	bool bIsTrustImage = false;
	if (ImageView.ImageInfo != nullptr)
	{
		bIsTrustImage = Argus::Security::VerifyImageTrustSet(*ImageView.ImageInfo, Rule);
	}
	
	if (!bIsTrustImage)
	{
		NTSTATUS ProtStatus = STATUS_FAIL_CHECK;
		if (KeAreAllApcsDisabled())
		{
			// WARNING: The queued APC borrows Process and FileObject and may outlive the callback.
			// Even if both objects remain alive, ImageBase can refer to a different view by delivery.
			ProtStatus = ApplyImageProtectionsImplWhenApcsDisabled(Process, ImageView.ImageInfo->ImageBase, ImageView.FileObject, Rule.bVerifyContentsIfUntrusted);
		}
		else
		{
			ProtStatus = ApplyImageProtectionsImpl(Process, ImageView.ImageInfo->ImageBase, ImageView.FileObject, Rule.bVerifyContentsIfUntrusted);
		}

		if (!NT_SUCCESS(ProtStatus))
		{
			// Log
			return ProtStatus;
		}
	}
	
	return STATUS_SUCCESS;
}

NODISCARD NTSTATUS FSecurityManager::ApplyImageProtectionsImpl(PEPROCESS Process, PVOID ImageBase, PFILE_OBJECT FileObject, bool bVerifyContentsIfUntrusted)
{
	CORE_UNREFERENCED_PARAMETER(bVerifyContentsIfUntrusted);
	CORE_UNREFERENCED_PARAMETER(FileObject);

	//bool bShouldUnmapImage = false;

	//const bool bCanWrite = FileObject->WriteAccess;
	//if (bCanWrite)
	//{
	//	bShouldUnmapImage = true;
	//}

	//const bool bCanWriteFromTransaction = IoGetTransactionParameterBlock(FileObject);
	//if (bCanWriteFromTransaction)
	//{
	//	bShouldUnmapImage = true;
	//}

	//const bool bCanWriteFromOtherSection = !FileObject->SectionObjectPointer || MmDoesFileHaveUserWritableReferences(FileObject->SectionObjectPointer);
	//if (bCanWriteFromOtherSection)
	//{
	//	bShouldUnmapImage = true;
	//}

	//if (!bShouldUnmapImage)
	//{

	//}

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
		// TODO: Minifilter에서 추가 차단 정책 등록
	}
	else 
	{
		// Failed Log
		return Status;
	}

	return STATUS_SUCCESS;
}

NODISCARD NTSTATUS FSecurityManager::ApplyImageProtectionsImplWhenApcsDisabled(PEPROCESS Process, PVOID ImageBase, PFILE_OBJECT FileObject, bool bVerifyContentsIfUntrusted)
{
	CORE_UNREFERENCED_PARAMETER(bVerifyContentsIfUntrusted);
	CORE_ASSERT(GDriverContext != nullptr);

	struct FImageProtectionApcContext
	{
		KAPC Apc;
		PEPROCESS Process;
		PVOID ImageBase;
		PFILE_OBJECT FileObject;
		bool bVerifyContentsIfUntrusted;
	} *NormalContext;

	NormalContext = static_cast<FImageProtectionApcContext*>(FKrnlMemory::Malloc(POOL_FLAG_NON_PAGED, sizeof(FImageProtectionApcContext), 'cpAK'));
	if (NormalContext == nullptr)
	{
		return STATUS_INSUFFICIENT_RESOURCES;
	}
	
	NormalContext->Process	  = Process;
	NormalContext->ImageBase  = ImageBase;
	NormalContext->FileObject = FileObject;
	NormalContext->bVerifyContentsIfUntrusted = bVerifyContentsIfUntrusted;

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
		CORE_UNREFERENCED_PARAMETER(SystemArgument1);
		CORE_UNREFERENCED_PARAMETER(SystemArgument2);

		CORE_CHECK(GDriverContext != nullptr);
		CORE_CHECK(NormalContext != nullptr);

		FImageProtectionApcContext* Context = static_cast<FImageProtectionApcContext*>(NormalContext);
		
		auto& This = GDriverContext->GetSecurityManager();
		NTSTATUS Status = This.ApplyImageProtectionsImpl(Context->Process, Context->ImageBase, Context->FileObject, Context->bVerifyContentsIfUntrusted);
		if (!NT_SUCCESS(Status))
		{
			// Failed Log
		}

		FKrnlMemory::Free(Context);
	};

	auto ApcRundownRoutineFunc = [](PKAPC Apc) -> void
	{
		static_assert(FIELD_OFFSET(FImageProtectionApcContext, Apc) == 0, "Apc must be the first member of FImageProtectionApcContext to ensure safe memory deallocation.");
		FKrnlMemory::Free(Apc);
	};

	KeInitializeApc(&NormalContext->Apc, KeGetCurrentThread(), OriginalApcEnvironment, ApcKernelRoutine, ApcRundownRoutineFunc, ApcNormalRoutine, KernelMode, NormalContext);

	bool bInsertSucceed = KeInsertQueueApc(&NormalContext->Apc, nullptr, nullptr, IO_NO_INCREMENT);
	if (!bInsertSucceed)
	{
		// TODO: Failed Log
		FKrnlMemory::Free(NormalContext);
		return STATUS_INTERNAL_ERROR;
	}

	return STATUS_PENDING;
}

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
