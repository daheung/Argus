#include "Kernel/Private/Security/새 폴더/SecurityManager.h"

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

void FSecurityManager::OnProcessExit(PEPROCESS Process) noexcept
{
	ProcessRegistry.Remove(GetProcessInstanceKey(Process));
}

bool FSecurityManager::TryGetProcess(
	PEPROCESS Process, FSecurityProcess& OutProcess) const noexcept
{
	return ProcessRegistry.TryGet(GetProcessInstanceKey(Process), OutProcess);
}
