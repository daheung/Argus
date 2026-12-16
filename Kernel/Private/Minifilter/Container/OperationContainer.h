#pragma once

#include "Kernel/Public/Logging/KernelLog.h"
#include "Kernel/Public/Misc/KernelDefines.h"

#if defined(DEBUG)
#include "Kernel/Public/Containers/KrnlArray.h"
#include "Kernel/Public/Containers/KrnlContainerLock.h"
#include "Kernel/Public/Containers/KrnlSpscCircularQueue.h"
#include "Kernel/Public/Containers/KrnlQueueTiming.h"
#include "Kernel/Public/Misc/KernelTrace.h"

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

template <typename OperationDescriptor, EPoolType InPoolType, EContainerLockType InLockType, bool bMeasureLockTime>
class TDebugOperationContainer final
{
	static_assert(InLockType != EContainerLockType::Spinlock || InPoolType == EPoolType::NonPaged,
		"Spinlock-protected operation containers require nonpaged queue storage");

public:
	static constexpr EPoolType PoolType = InPoolType;
	static constexpr EContainerLockType LockType = InLockType;
	static constexpr int32 MaxEvents = 1024;

	typedef OperationDescriptor DescriptorType;
	typedef DescriptorType FDescriptorType;
	typedef TKrnlContainerLock<LockType> FLockType;
	typedef TSpscCircularQueue<PoolType, DescriptorType> TQueue;

public:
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
		constexpr uint64 Keyword = 0x02;
		FTraceLock Trace{ Lock, Container, !!TraceLoggingProviderEnabled(GArgusKernelTrace, 5, Keyword) };
		uint64 WarningTotal = 0;
		uint64 WarningDelta = 0;
		uint64 WarningAttemptsPerSecond = 0;
		uint64 WarningDropsPerSecond = 0;
		const char* DropReason = nullptr;
		const bool bPushed = Timing.template Measure<TTraceGuard<FWriteGuard>>(Trace, Container, EOperationContainerLockOperation::Push, [&]()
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
						DropReason = bInitialized ? "QueueFull" : "Uninitialized";
						LastReportedDropCount = DroppedCount;
						LastDropWarningTime = Now;
					}
					return false;
				}
				++AcceptedTotal;
				return true;
			});
		if (Trace.Enabled)
		{
			TraceLoggingWrite(GArgusKernelTrace, "TryPush", TraceLoggingLevel(5), TraceLoggingKeyword(Keyword),
				TraceLoggingString(DescriptorType::OperationName, "Queue"), TraceLoggingBool(bPushed, "Success"),
				TraceLoggingUInt64(Trace.WaitUs(), "LockWaitUs"), TraceLoggingUInt64(Trace.HeldUs(), "LockHeldUs"),
				TraceLoggingUInt32(Trace.NumAfter, "Num"));
		}
		if (WarningTotal != 0)
		{
			ARGUS_LOG(LogFile, Warning,
				"File event dropped Operation=%s Reason=%s Delta=%llu Total=%llu "
				"Attempts=%llu event/s Drops=%llu event/s",
				DescriptorType::OperationName, DropReason, WarningDelta, WarningTotal,
				WarningAttemptsPerSecond, WarningDropsPerSecond);
		}
		return bPushed;
	}

	NODISCARD bool TryPop(DescriptorType& OutDescriptor) noexcept
	{
		constexpr uint64 Keyword = 0x04;
		FTraceLock Trace{ Lock, Container, !!TraceLoggingProviderEnabled(GArgusKernelTrace, 5, Keyword) };
		const auto Result = Timing.template Measure<TTraceGuard<FWriteGuard>>(Trace, Container, EOperationContainerLockOperation::TryPop, [this, &OutDescriptor]() noexcept
			{
				const bool bPopped = bInitialized && Container.TryPopConsumer([&OutDescriptor](DescriptorType& QueuedDescriptor) noexcept
					{
						DestructItem(&OutDescriptor);
						ConstructItem(&OutDescriptor, MoveTemp(QueuedDescriptor));
					});
				PoppedTotal += bPopped;
				return bPopped;
			});
		if (Trace.Enabled)
		{
			TraceLoggingWrite(GArgusKernelTrace, "Pop", TraceLoggingLevel(5), TraceLoggingKeyword(Keyword),
				TraceLoggingString(DescriptorType::OperationName, "Queue"), TraceLoggingBool(Result, "Success"),
				TraceLoggingUInt64(Trace.WaitUs(), "LockWaitUs"), TraceLoggingUInt64(Trace.HeldUs(), "LockHeldUs"),
				TraceLoggingUInt32(Trace.NumAfter, "Num"));
		}
		return Result;
	}

	template <typename PredicateType>
	NODISCARD bool TryPopByPredicate(PredicateType&& Predicate, DescriptorType& OutDescriptor) noexcept
	{
		constexpr uint64 Keyword = 0x08;
		FTraceLock Trace{ Lock, Container, !!TraceLoggingProviderEnabled(GArgusKernelTrace, 5, Keyword) };
		const auto Result = Timing.template Measure<TTraceGuard<FWriteGuard>>(Trace, Container, EOperationContainerLockOperation::TryPopByPredicate,
			[this, &Predicate, &OutDescriptor]() noexcept
			{
				const bool bPopped = bInitialized && Container.TryPopByPredicate(Forward<PredicateType>(Predicate), OutDescriptor);
				PoppedTotal += bPopped;
				return bPopped;
			});
		if (Trace.Enabled)
		{
			TraceLoggingWrite(GArgusKernelTrace, "TryPopByPredicate", TraceLoggingLevel(5), TraceLoggingKeyword(Keyword),
				TraceLoggingString(DescriptorType::OperationName, "Queue"), TraceLoggingBool(Result, "Success"),
				TraceLoggingUInt64(Trace.WaitUs(), "LockWaitUs"), TraceLoggingUInt64(Trace.HeldUs(), "LockHeldUs"),
				TraceLoggingUInt32(Trace.NumAfter, "Num"));
		}
		return Result;
	}

	template <typename VisitorType>
	bool TryUpdateNewest(VisitorType&& UpdateIfMatching) noexcept
	{
		constexpr uint64 Keyword = 0x10;
		FTraceLock Trace{ Lock, Container, !!TraceLoggingProviderEnabled(GArgusKernelTrace, 5, Keyword) };
		bool bUpdated = false;
		{
			TTraceGuard<FWriteGuard> Guard(Trace);
			if (bInitialized)
			{
				for (auto End = Container.Num(); End > 0; --End)
				{
					if (::Invoke(UpdateIfMatching, Container[End - 1]))
					{
						bUpdated = true;
						break;
					}
				}
			}
		}
		if (Trace.Enabled)
		{
			TraceLoggingWrite(GArgusKernelTrace, "TryUpdateNewest", TraceLoggingLevel(5), TraceLoggingKeyword(Keyword),
				TraceLoggingString(DescriptorType::OperationName, "Queue"), TraceLoggingBool(bUpdated, "Success"),
				TraceLoggingUInt64(Trace.WaitUs(), "LockWaitUs"), TraceLoggingUInt64(Trace.HeldUs(), "LockHeldUs"),
				TraceLoggingUInt32(Trace.NumAfter, "Num"));
		}
		return bUpdated;
	}

	template <typename VisitorType>
	FORCEINLINE uint32 ForEach(VisitorType&& Visitor) const noexcept
	{
		constexpr uint64 Keyword = 0x20;
		FTraceLock Trace{ Lock, Container, !!TraceLoggingProviderEnabled(GArgusKernelTrace, 5, Keyword) };
		const auto Result = Timing.template Measure<TTraceGuard<FReadGuard>>(Trace, Container, EOperationContainerLockOperation::ForEach, [this, &Visitor]() noexcept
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
		if (Trace.Enabled)
		{
			TraceLoggingWrite(GArgusKernelTrace, "ForEach", TraceLoggingLevel(5), TraceLoggingKeyword(Keyword),
				TraceLoggingString(DescriptorType::OperationName, "Queue"), TraceLoggingInt32(static_cast<INT32>(Result), "ResultIndex"),
				TraceLoggingUInt64(Trace.WaitUs(), "LockWaitUs"), TraceLoggingUInt64(Trace.HeldUs(), "LockHeldUs"),
				TraceLoggingUInt32(Trace.NumAfter, "Num"));
		}
		return Result;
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

	void WriteQueueSnapshot() const noexcept
	{
		ULONG Num;
		uint64 Accepted, Popped, Dropped;
		{
			FReadGuard Guard(Lock);
			Num = static_cast<ULONG>(Container.Num());
			Accepted = AcceptedTotal;
			Popped = PoppedTotal;
			Dropped = DroppedCount;
		}
		Argus::Trace::WriteQueueSnapshot(DescriptorType::OperationName, Num, Accepted, Popped, Dropped);
	}

	NODISCARD FOperationContainerLockTiming GetLockTiming(EOperationContainerLockOperation Operation) const noexcept
	{
		return Timing.GetLockTiming(Operation);
	}

	/**
	 * @brief Returns the queue depth observed by the consumer without acquiring the queue lock.
	 * The head and tail are read atomically. When the sole consumer calls Num(), the tail
	 * stays fixed, so the head read determines the depth even if producers are pushing.
	 * Use the result to size the next batch. If another consumer can pop concurrently,
	 * the two reads may describe different queue states.
	 * @pre The initialized queue must remain alive throughout the call.
	 */
	NODISCARD FORCEINLINE uint32 Num() const noexcept 
	{ 
		return Container.Num(); 
	}

	/**
	 * @brief Returns the usable record capacity without acquiring the queue lock.
	 * Initialization fixes the capacity for the queue's lifetime, so concurrent pushes
	 * and pops cannot change it.
	 * @pre Initialization must have completed and the queue must remain alive throughout the call.
	 */
	NODISCARD FORCEINLINE uint32 Max() const noexcept 
	{ 
		return Container.Max(); 
	}

private:
	// Per-call sample. Convert ticks only after the guard has released the queue lock.
	struct FTraceLock
	{
		FLockType& Lock;
		const TQueue& Queue;
		bool Enabled;
		uint32 NumAfter = 0;
		LARGE_INTEGER Frequency{};
		LONGLONG Attempt = 0;
		LONGLONG Acquired = 0;
		LONGLONG Releasing = 0;

		uint64 WaitUs() const noexcept
		{
			return FKrnlExecutionTimer::TicksToMicroseconds(Acquired - Attempt, Frequency.QuadPart);
		}

		uint64 HeldUs() const noexcept
		{
			return FKrnlExecutionTimer::TicksToMicroseconds(Releasing - Acquired, Frequency.QuadPart);
		}
	};

	template <typename GuardType>
	class TTraceGuard
	{
		static FLockType& BeginAcquire(FTraceLock& Trace) noexcept
		{
			if (Trace.Enabled)
			{
				Trace.Attempt = KeQueryPerformanceCounter(&Trace.Frequency).QuadPart;
			}
			return Trace.Lock;
		}

		FTraceLock& Trace;
		GuardType Guard;

	public:
		explicit TTraceGuard(FTraceLock& InTrace) noexcept
			: Trace(InTrace), Guard(BeginAcquire(InTrace))
		{
			if (Trace.Enabled)
			{
				Trace.Acquired = KeQueryPerformanceCounter(nullptr).QuadPart;
			}
		}

		~TTraceGuard() noexcept
		{
			if (Trace.Enabled)
			{
				Trace.NumAfter = static_cast<uint32>(Trace.Queue.Num());
				Trace.Releasing = KeQueryPerformanceCounter(nullptr).QuadPart;
			}
			// Guard releases the lock immediately after this destructor body.
		}
	};

	using FTiming = TKrnlQueueTiming<EOperationContainerLockOperation, 11, bMeasureLockTime>;
	static_assert(MaxEvents <= FTiming::NumMask, "Queue count must fit in timing sample");
	
	inline static constexpr const char* OperationNames[] = {
		"Initialize", "Push", "TryPop", "TryPopByPredicate", "ForEach", "IsEmpty", "GetDroppedCount"
	};

	FTiming Timing{ DescriptorType::OperationName, OperationNames, LockType == EContainerLockType::Spinlock };
	uint64 AcceptedTotal = 0;
	uint64 PoppedTotal = 0;

	typedef typename FLockType::FReadGuard  FReadGuard;
	typedef typename FLockType::FWriteGuard FWriteGuard;

	mutable FLockType Lock;
	TQueue Container;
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

template <typename Descriptor, EPoolType Pool, EContainerLockType LockKind, bool bMeasureLockTime = false>
using TConfiguredOperationContainer = TDebugOperationContainer<Descriptor, Pool, LockKind, bMeasureLockTime>;
#else
#include "Kernel/Private/Minifilter/Container/OperationContainerBase.h"

template <typename Descriptor, EPoolType Pool, EContainerLockType LockKind, bool bMeasureLockTime = false>
using TConfiguredOperationContainer = FOperationContainer<Descriptor, Pool, LockKind>;
#endif
