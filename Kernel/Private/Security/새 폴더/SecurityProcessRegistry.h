#pragma once

#include "Kernel/Public/Misc/KernelDefines.h"
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlArray.h"
#include "Kernel/Public/Containers/KrnlContainerLock.h"
#include "Kernel/Private/Security/새 폴더/SecurityStorageTypes.h"

// Tracks live process identities, independent of policy definitions.
// This first implementation is PASSIVE/APC-only and must not be used from a
// future WFP DISPATCH_LEVEL classify callback without a different lookup path.
class FSecurityProcessRegistry
{
	using FLock = TKrnlContainerLock<EContainerLockType::Wait>;
	using FReadGuard = FLock::FReadGuard;
	using FWriteGuard = FLock::FWriteGuard;

public:
	FORCEINLINE explicit FSecurityProcessRegistry(uint32 PoolTag) noexcept
		: Processes(PoolTag)
	{
	}

	FSecurityProcessRegistry(const FSecurityProcessRegistry&) = delete;
	FSecurityProcessRegistry& operator=(const FSecurityProcessRegistry&) = delete;

public:
	NODISCARD ESecurityProcessRegisterResult Register(const FSecurityProcessInstanceKey& Key, const FSecurityProcessInstanceKey& Creator) noexcept;

	void Remove(const FSecurityProcessInstanceKey& Key) noexcept;
	
	NODISCARD bool TryGet(const FSecurityProcessInstanceKey& Key, FSecurityProcess& OutProcess) const noexcept;

private:
	TPageArray<FSecurityProcess> Processes;
	mutable FLock Lock;
};
