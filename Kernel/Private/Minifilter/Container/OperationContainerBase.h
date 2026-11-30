#pragma once

#include "Core/Public/Templates/TypeTraits.h"
#include "Kernel/Public/Containers/KrnlArray.h"
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlContainerLock.h"
#include "Kernel/Public/Containers/KrnlQueueTiming.h"
#include "Kernel/Public/Containers/KrnlSpscCircularQueue.h"

// Temporary lock-hold timing for the Cleanup operation container.
enum class EOperationContainerTimingKind : uint8
{
	None,
	Cleanup,
};

enum class EOperationContainerLockOperation : uint8
{
	Initialize,
	Push,
	TryPop,
	TryPopByPredicate,
	ForEach,
	IsEmpty,
	GetDroppedCount,
	Count,
};

using FOperationContainerLockTiming = FKrnlLockTiming;

template <typename OperationDescriptor, EPoolType InPoolType, EContainerLockType InLockType,
	EOperationContainerTimingKind InTimingKind = EOperationContainerTimingKind::None>
class FOperationContainer
{
	static_assert(InLockType != EContainerLockType::Spinlock || InPoolType == EPoolType::NonPaged,
		"Spinlock-protected operation containers require nonpaged queue storage");

public:
	static constexpr EPoolType PoolType = InPoolType;
	static constexpr EContainerLockType LockType = InLockType;
	static constexpr EOperationContainerTimingKind TimingKind = InTimingKind;
	static constexpr int32 MaxEvents = 1024;

	typedef OperationDescriptor DescriptorType;
	typedef DescriptorType FDescriptorType;
	typedef TKrnlContainerLock<LockType> FLockType;
	typedef TSpscCircularQueue<PoolType, DescriptorType> TQueue;

public:
	FOperationContainer() = default;
	NODISCARD FOperationContainerLockTiming GetLockTiming(EOperationContainerLockOperation Operation) const noexcept
	{
		return Timing.GetLockTiming(Operation);
	}

	NODISCARD bool Initialize() noexcept
	{
		return Timing.template Measure<FWriteGuard>(Lock, Container, EOperationContainerLockOperation::Initialize, [this]() noexcept
			{
				if (bInitialized)
				{
					return true;
				}
				bInitialized = Container.Initialize(MaxEvents) == EContainerStatus::Success;
				return bInitialized;
			});
	}

	FORCEINLINE bool Push(DescriptorType&& Descriptor)
	{
		uint64 WarningTotal = 0;
		uint64 WarningDelta = 0;
		uint64 WarningAttemptsPerSecond = 0;
		uint64 WarningDropsPerSecond = 0;
		const char* DropReason = nullptr;
		const bool bPushed = Timing.template Measure<FWriteGuard>(Lock, Container, EOperationContainerLockOperation::Push, [&]()
			{
				constexpr uint64 TicksPerSecond = 10'000'000;
				const uint64 Now = KeQueryInterruptTime();
				const uint64 Second = Now / TicksPerSecond;
				if (Second != CurrentSecond)
				{
					// Report the last completed second, including idle seconds.
					const bool bAdjacent = Second == CurrentSecond + 1;
					PreviousSecondAttempts = bAdjacent ? CurrentSecondAttempts : 0;
					PreviousSecondDrops = bAdjacent ? CurrentSecondDrops : 0;
					CurrentSecond = Second;
					CurrentSecondAttempts = 0;
					CurrentSecondDrops = 0;
				}
				++CurrentSecondAttempts;
				if (!bInitialized || Container.Push(MoveTempIfPossible(Descriptor)) == INDEX_NONE)
				{
					++DroppedCount;
					++CurrentSecondDrops;
					if (LastReportedDropCount == 0 || Now - LastDropWarningTime >= TicksPerSecond)
					{
						WarningAttemptsPerSecond = PreviousSecondAttempts;
						WarningDropsPerSecond = PreviousSecondDrops;
						WarningTotal = DroppedCount;
						WarningDelta = DroppedCount - LastReportedDropCount;
						DropReason = bInitialized ? "queue_full" : "uninitialized";
						LastReportedDropCount = DroppedCount;
						LastDropWarningTime = Now;
					}
					return false;
				}
				return true;
			});
		if (WarningTotal != 0)
		{
			DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
				"[Argus] WARN kernel file.drop operation=%s reason=%s delta=%llu total=%llu "
				"attempts=%llu event/s drops=%llu event/s\n",
				DescriptorType::OperationName, DropReason, WarningDelta, WarningTotal,
				WarningAttemptsPerSecond, WarningDropsPerSecond);
		}
		return bPushed;
	}

	NODISCARD bool TryPop(DescriptorType& OutDescriptor) noexcept
	{
		return Timing.template Measure<FWriteGuard>(Lock, Container, EOperationContainerLockOperation::TryPop, [this, &OutDescriptor]() noexcept
			{
				return bInitialized && Container.TryPopConsumer([&OutDescriptor](DescriptorType& QueuedDescriptor) noexcept
					{
						DestructItem(&OutDescriptor);
						ConstructItem(&OutDescriptor, MoveTemp(QueuedDescriptor));
					});
			});
	}

	template <typename PredicateType>
	NODISCARD bool TryPopByPredicate(PredicateType&& Predicate, DescriptorType& OutDescriptor) noexcept
	{
		return Timing.template Measure<FWriteGuard>(Lock, Container, EOperationContainerLockOperation::TryPopByPredicate,
			[this, &Predicate, &OutDescriptor]() noexcept
			{
				return bInitialized && Container.TryPopByPredicate(Forward<PredicateType>(Predicate), OutDescriptor);
			});
	}

	template <typename VisitorType>
	bool TryUpdateNewest(VisitorType&& UpdateIfMatching) noexcept
	{
		FWriteGuard Guard(Lock);
		if (bInitialized)
		{
			for (auto End = Container.Num(); End > 0; --End)
			{
				if (::Invoke(UpdateIfMatching, Container[End - 1]))
				{
					return true;
				}
			}
		}
		return false;
	}

	template <typename VisitorType>
	FORCEINLINE uint32 ForEach(VisitorType&& Visitor) const noexcept
	{
		return Timing.template Measure<FReadGuard>(Lock, Container, EOperationContainerLockOperation::ForEach, [this, &Visitor]() noexcept
			{
				if (!bInitialized)
				{
					return static_cast<uint32>(INDEX_NONE);
				}

				using USizeType = typename TMakeUnsigned<typename TQueue::SizeType>::Type;
				USizeType Index = 0;
				for (; Index < static_cast<USizeType>(Container.Num()); ++Index)
				{
					const auto& Descriptor = Container[Index];
					if (!(::Invoke(Visitor, Descriptor, Index)))
					{
						break;
					}
				}
				return static_cast<uint32>(Index);
			});
	}

	NODISCARD bool IsEmpty() const noexcept
	{
		return Timing.template Measure<FReadGuard>(Lock, Container, EOperationContainerLockOperation::IsEmpty, [this]() noexcept
			{
				return Container.IsEmpty();
			});
	}

	NODISCARD uint64 GetDroppedCount() const noexcept
	{
		return Timing.template Measure<FReadGuard>(Lock, Container, EOperationContainerLockOperation::GetDroppedCount, [this]() noexcept
			{
				return DroppedCount;
			});
	}

private:
	typedef typename FLockType::FReadGuard  FReadGuard;
	typedef typename FLockType::FWriteGuard FWriteGuard;
	using FTiming = TKrnlQueueTiming<EOperationContainerLockOperation, 11, TimingKind != EOperationContainerTimingKind::None>;
	static_assert(MaxEvents <= FTiming::DepthMask, "Queue depth must fit in timing sample");
	inline static constexpr const char* OperationNames[] = {
		"Initialize", "Push", "TryPop", "TryPopByPredicate", "ForEach", "IsEmpty", "GetDroppedCount"
	};

	mutable FLockType Lock;
	TQueue Container;
	FTiming Timing{ "Cleanup operation", OperationNames, LockType == EContainerLockType::Spinlock };
	uint64 DroppedCount = 0;
	uint64 LastReportedDropCount = 0;
	uint64 LastDropWarningTime = 0;
	uint64 CurrentSecond = 0;
	uint64 CurrentSecondAttempts = 0;
	uint64 CurrentSecondDrops = 0;
	uint64 PreviousSecondAttempts = 0;
	uint64 PreviousSecondDrops = 0;
	bool bInitialized = false;
};
