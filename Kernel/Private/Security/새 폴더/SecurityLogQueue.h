#pragma once

#include "Kernel/Public/Misc/KernelDefines.h"
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlContainerLock.h"
#include "Kernel/Public/Containers/KrnlQueueTiming.h"
#include "Kernel/Public/Containers/KrnlSpscCircularQueue.h"
#include "Kernel/Private/Security/새 폴더/SecurityStorageTypes.h"

enum class ESecurityLogFlags : uint32
{
	None				= 0,
	IdentityUnavailable = 1u << 0,
	FieldUnavailable	= 1u << 1,
	TextTruncated		= 1u << 2,
	RuleRefsTruncated	= 1u << 3,
	PreOnly				= 1u << 4,
};

// Supplied by the producer. These values relate records from one operation;
// they are not a serialized Agent protocol header.
struct FSecurityLogContext
{
	uint64 OperationId = 0;
	uint64 PolicyGeneration = 0;
	FSecurityProcessInstanceKey Actor{};
	uint32 Flags = 0; // ESecurityLogFlags bit set.
};

// Queue metadata accompanies each blocked event.
struct FQueuedSecurityLog
{
	FSecurityLogContext Context{};
	uint64 Sequence = 0;
	int64 Timestamp = 0;
	FSecurityLogRecord Record{};
};

// Temporary instrumentation: time spent holding the security log queue spin lock.
enum class ESecurityLogLockOperation : uint8
{
	TryPush,
	TryPop,
	GetCapacity,
	GetPendingCount,
	GetDroppedCount,
	GetLastSequence,
	Count,
};

using FSecurityLogLockTiming = FKrnlLockTiming;

namespace Argus::Security::Private
{
	NODISCARD FORCEINLINE bool IsValidPayload(const FSecurityLogRecord& Record) noexcept
	{
		switch (Record.GetEventType())
		{
		case ESecurityEventType::SE_ProcessCreate:
		{
			const auto* Payload = Record.GetEvent<ESecurityEventType::SE_ProcessCreate>();
			return Record.GetPhase() == ESecurityCallbackPhase::Notify && Payload &&
				Payload->ImagePathBytes <= sizeof(Payload->ImagePath) &&
				Payload->ImagePathBytes  % sizeof(WCHAR) == 0;
		}
		case ESecurityEventType::SE_FileOpen:
		{
			const auto* Payload = Record.GetEvent<ESecurityEventType::SE_FileOpen>();
			return Record.GetPhase() == ESecurityCallbackPhase::Pre && Payload &&
				Payload->PathBytes <= sizeof(Payload->Path) &&
				Payload->PathBytes  % sizeof(WCHAR) == 0;
		}
		default:
			return false;
		}
	}
}

class FSecurityLogQueue
{
	using FLock = TKrnlContainerLock<EContainerLockType::Spinlock>;
	using FTiming = TKrnlQueueTiming<ESecurityLogLockOperation, 9>;
	inline static constexpr const char* OperationNames[] = {
		"TryPush", "TryPop", "GetCapacity", "GetPendingCount", "GetDroppedCount", "GetLastSequence"
	};

public:
	explicit FSecurityLogQueue(uint32 PoolTag) noexcept;
	NODISCARD uint64 GetBootSessionId() const noexcept { return BootSessionId; }

	FSecurityLogQueue(const FSecurityLogQueue&) = delete;
	FSecurityLogQueue& operator=(const FSecurityLogQueue&) = delete;
	NODISCARD FSecurityLogLockTiming GetLockTiming(ESecurityLogLockOperation Operation) const noexcept
	{
		return Timing.GetLockTiming(Operation);
	}

public:
	NODISCARD bool Initialize() noexcept
	{
		if (bInitialized)
		{
			return true;
		}

		bInitialized = Queue.Initialize(static_cast<int32>(Capacity)) == EContainerStatus::Success;
		return bInitialized;
	}

	// Publish once the callback has denied the operation.
	NODISCARD bool TryPush(const FSecurityLogRecord& Record, const FSecurityLogContext& Context) noexcept
	{
		if (!Argus::Security::Private::IsValidPayload(Record))
		{
			return false;
		}

		FQueuedSecurityLog Entry{ Context, 0, 0, Record };

		LARGE_INTEGER Now{};
		KeQuerySystemTimePrecise(&Now);
		Entry.Timestamp = Now.QuadPart;

		return Timing.Measure<FLock::FGuard>(Lock, Queue, ESecurityLogLockOperation::TryPush, [this, &Entry]() noexcept
		{
			if (!bInitialized || Queue.IsFull())
			{
				++Dropped;
				return false;
			}

			Entry.Sequence = LastSequence + 1;

			const bool bPushed = Queue.Push(Entry) != INDEX_NONE;
			if (!bPushed)
			{
				++Dropped;
				return false;
			}

			LastSequence = Entry.Sequence;
			return true;
		});
	}

	NODISCARD FORCEINLINE bool TryPop(FQueuedSecurityLog& OutRecord) noexcept
	{
		return Timing.Measure<FLock::FGuard>(Lock, Queue, ESecurityLogLockOperation::TryPop, [this, &OutRecord]() noexcept
		{
			return bInitialized && Queue.TryPop(OutRecord);
		});
	}

public:
	NODISCARD FORCEINLINE uint32 GetCapacity() const noexcept
	{
		return Timing.Measure<FLock::FGuard>(Lock, Queue, ESecurityLogLockOperation::GetCapacity, [this]() noexcept
		{
			return bInitialized ? Capacity : 0;
		});
	}

	NODISCARD FORCEINLINE uint32 GetPendingCount() const noexcept
	{
		return Timing.Measure<FLock::FGuard>(Lock, Queue, ESecurityLogLockOperation::GetPendingCount, [this]() noexcept
		{
			return static_cast<uint32>(Queue.Num());
		});
	}

	NODISCARD FORCEINLINE uint64 GetDroppedCount() const noexcept
	{
		return Timing.Measure<FLock::FGuard>(Lock, Queue, ESecurityLogLockOperation::GetDroppedCount, [this]() noexcept
		{
			return Dropped;
		});
	}

	NODISCARD FORCEINLINE uint64 GetLastSequence() const noexcept
	{
		return Timing.Measure<FLock::FGuard>(Lock, Queue, ESecurityLogLockOperation::GetLastSequence, [this]() noexcept
		{
			return LastSequence;
		});
	}

	static constexpr uint32 Capacity = 256;
	static_assert(Capacity <= FTiming::DepthMask, "Queue depth must fit in timing sample");

private:
	TSpscCircularQueue<EPoolType::NonPaged, FQueuedSecurityLog> Queue;
	mutable FLock Lock;
	const uint64 BootSessionId;
	FTiming Timing{ "security log", OperationNames, true };
	uint64 LastSequence = 0;
	uint64 Dropped = 0;
	bool bInitialized = false;
};

