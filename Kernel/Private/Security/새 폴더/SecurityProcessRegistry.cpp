#include "Kernel/Private/Security/새 폴더/SecurityProcessRegistry.h"

ESecurityProcessRegisterResult FSecurityProcessRegistry::Register(
	const FSecurityProcessInstanceKey& Key,
	const FSecurityProcessInstanceKey& Creator) noexcept
{
	if (Key.ProcessId == 0 || Key.CreatedAt == 0)
	{
		return ESecurityProcessRegisterResult::Unavailable;
	}

	FWriteGuard Guard(Lock);
	for (int32 Index = 0; Index < Processes.Num(); ++Index)
	{
		const FSecurityProcessInstanceKey& ExistingKey = Processes[Index].Key;
		if (ExistingKey.ProcessId == Key.ProcessId && ExistingKey.CreatedAt == Key.CreatedAt)
		{
			return ESecurityProcessRegisterResult::AlreadyRegistered;
		}
	}
	return Processes.Push(FSecurityProcess{ Key, Creator }) != INDEX_NONE
		? ESecurityProcessRegisterResult::Registered
		: ESecurityProcessRegisterResult::AllocationFailed;
}

void FSecurityProcessRegistry::Remove(const FSecurityProcessInstanceKey& Key) noexcept
{
	if (Key.ProcessId == 0 || Key.CreatedAt == 0)
	{
		return;
	}

	FWriteGuard Guard(Lock);
	for (int32 Index = 0; Index < Processes.Num(); ++Index)
	{
		const FSecurityProcessInstanceKey& ExistingKey = Processes[Index].Key;
		if (ExistingKey.ProcessId == Key.ProcessId && ExistingKey.CreatedAt == Key.CreatedAt)
		{
			FSecurityProcess Removed{};
			(void)Processes.PopAt(Index, Removed);
			return;
		}
	}
}

bool FSecurityProcessRegistry::TryGet(
	const FSecurityProcessInstanceKey& Key, FSecurityProcess& OutProcess) const noexcept
{
	if (Key.ProcessId == 0 || Key.CreatedAt == 0)
	{
		return false;
	}
	FReadGuard Guard(Lock);
	for (int32 Index = 0; Index < Processes.Num(); ++Index)
	{
		const FSecurityProcessInstanceKey& ExistingKey = Processes[Index].Key;
		if (ExistingKey.ProcessId == Key.ProcessId && ExistingKey.CreatedAt == Key.CreatedAt)
		{
			OutProcess = Processes[Index];
			return true;
		}
	}
	return false;
}
