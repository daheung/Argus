#include "Kernel/Private/Security/SecurityLogQueue.h"

namespace
{
	uint64 NewBootSessionId() noexcept
	{
		LARGE_INTEGER Now{};
		KeQuerySystemTimePrecise(&Now);
		return static_cast<uint64>(Now.QuadPart);
	}

}

FSecurityLogQueue::FSecurityLogQueue(uint32 PoolTag) noexcept
	: Queue(PoolTag)
	, BootSessionId(NewBootSessionId())
{
}
