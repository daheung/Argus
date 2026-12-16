#pragma once

#include "Kernel/Public/Logging/KernelLog.h"
#include "Kernel/Public/Containers/KrnlExecutionTimer.h"

struct FKrnlLockTiming
{
	uint64 Samples = 0;
	uint64 MaxTicks = 0;
	uint64 MaxMicroseconds = 0;
	uint32 NumBeforeMax = 0;
	uint64 AverageNanoseconds = 0;
	uint32 MedianMicroseconds = 0;
	bool bMedianIsLowerBound = false;
};

// Statistics are optional. A missed allocation must never prevent a queue operation.
template <typename OperationType, uint32 NumBits, bool Enabled = true>
class TKrnlQueueTiming
{
	static constexpr uint32 Count = static_cast<uint32>(OperationType::Count);
	static constexpr uint64 LockWarningMicroseconds = 25;
	struct FTimingCounters
	{
		// 1 us buckets; the last bucket represents durations of at least 255 us.
		static constexpr uint32 HistogramBucketCount = 256;
		volatile LONG64 Samples = 0;
		volatile LONG64 TotalTicks = 0;
		volatile LONG64 MaxTicksAndNum = 0;
		volatile LONG64 MicrosecondHistogram[HistogramBucketCount]{};
	};

	struct FStorage { FTimingCounters Entries[Count]; };

public:
	static constexpr uint64 NumMask = (uint64{ 1 } << NumBits) - 1;

	TKrnlQueueTiming(const char* InLabel, const char* const (&InNames)[Count], bool InWarnOnSlow) noexcept
		: Label(InLabel)
		, Names(InNames)
		, WarnOnSlow(InWarnOnSlow)
	{
		if constexpr (Enabled)
		{
			Storage = static_cast<FStorage*>(ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(FStorage), 'mTqK'));
			if (Storage)
			{
				ConstructItem(Storage);
				CounterFrequency = FKrnlExecutionTimer::QueryFrequency();
			}
		}
	}

	TKrnlQueueTiming(const TKrnlQueueTiming&) = delete;
	TKrnlQueueTiming& operator=(const TKrnlQueueTiming&) = delete;

	~TKrnlQueueTiming() noexcept
	{
		if (Storage)
		{
			for (uint32 Index = 0; Index < Count; ++Index)
			{
				const auto Snapshot = GetLockTiming(static_cast<OperationType>(Index));
				if (Snapshot.Samples)
				{
					Print(Index, Snapshot, true, false);
				}
			}

			DestructItem(Storage);
			ExFreePoolWithTag(Storage, 'mTqK');
		}
	}

public:
	template <typename GuardType, typename LockType, typename QueueType, typename FuncType>
	auto Measure(LockType& Lock, const QueueType& Queue, OperationType Operation, FuncType&& Func) const noexcept
	{
		if constexpr (Enabled)
		{
			if (Storage)
			{
				FKrnlExecutionTimer::FSample Sample{};
				auto Result = FKrnlExecutionTimer::Measure<GuardType>(Lock,
					[&Queue]() noexcept { return Queue.Num(); }, Sample, Forward<FuncType>(Func));
				Record(Operation, Sample.ElapsedTicks, Sample.NumBefore);
				return Result;
			}
		}

		GuardType Guard(Lock);
		return ::Invoke(Forward<FuncType>(Func));
	}

	FKrnlLockTiming GetLockTiming(OperationType Operation) const noexcept
	{
		const uint32 Index = static_cast<uint32>(Operation);
		if (!Storage || Index >= static_cast<uint32>(OperationType::Count))
		{
			return {};
		}

		auto& Counters = Storage->Entries[Index];
		const uint64 Samples = static_cast<uint64>(InterlockedCompareExchange64(&Counters.Samples, 0, 0));
		const uint64 TotalTicks = static_cast<uint64>(InterlockedCompareExchange64(&Counters.TotalTicks, 0, 0));
		const uint64 PackedMax = static_cast<uint64>(InterlockedCompareExchange64(&Counters.MaxTicksAndNum, 0, 0));
		const uint64 MaxTicks = PackedMax >> NumBits;
		const uint32 NumBeforeMax = static_cast<uint32>(PackedMax & NumMask);
		const uint64 AverageTicks = Samples != 0 ? TotalTicks / Samples : 0;
		const uint64 AverageNanoseconds = AverageTicks <= MAX_uint64 / 1000000000
			&& CounterFrequency != 0 ? AverageTicks * 1000000000 / CounterFrequency : 0;
		uint32 Median = 0;
		bool bMedianIsLowerBound = false;
		if (Samples != 0)
		{
			const uint64 LowerRank = (Samples - 1) / 2;
			const uint64 UpperRank = Samples / 2;
			uint64 Seen = 0;
			uint32 LowerBucket = FTimingCounters::HistogramBucketCount - 1;
			uint32 UpperBucket = LowerBucket;
			bool bFoundLower = false;
			for (uint32 Bucket = 0; Bucket < FTimingCounters::HistogramBucketCount; ++Bucket)
			{
				Seen += static_cast<uint64>(InterlockedCompareExchange64(
					&Counters.MicrosecondHistogram[Bucket], 0, 0));
				if (!bFoundLower && Seen > LowerRank)
				{
					LowerBucket = Bucket;
					bFoundLower = true;
				}
				if (Seen > UpperRank)
				{
					UpperBucket = Bucket;
					break;
				}
			}
			Median = (LowerBucket + UpperBucket) / 2;
			bMedianIsLowerBound = UpperBucket == FTimingCounters::HistogramBucketCount - 1;
		}
		return { Samples, MaxTicks, FKrnlExecutionTimer::TicksToMicroseconds(MaxTicks, CounterFrequency),
			NumBeforeMax, AverageNanoseconds, Median, bMedianIsLowerBound };
	}

private:
	void Record(OperationType Operation, uint64 ElapsedTicks, uint32 NumBefore) const noexcept
	{
		const uint32 Index = static_cast<uint32>(Operation);
		if (Index >= static_cast<uint32>(OperationType::Count)
			|| ElapsedTicks > (static_cast<uint64>(MAX_int64) >> NumBits)
			|| NumBefore > NumMask)
		{
			return;
		}

		auto& Counters = Storage->Entries[Index];
		const uint64 Microseconds = FKrnlExecutionTimer::TicksToMicroseconds(ElapsedTicks, CounterFrequency);
		const uint32 Bucket = Microseconds < FTimingCounters::HistogramBucketCount - 1
			? static_cast<uint32>(Microseconds) : FTimingCounters::HistogramBucketCount - 1;
		(void)InterlockedExchangeAdd64(&Counters.TotalTicks, static_cast<LONG64>(ElapsedTicks));
		(void)InterlockedIncrement64(&Counters.MicrosecondHistogram[Bucket]);
		const LONG64 Samples = InterlockedIncrement64(&Counters.Samples);
		const LONG64 PackedSample = static_cast<LONG64>((ElapsedTicks << NumBits) | NumBefore);
		LONG64 PreviousMax = InterlockedCompareExchange64(&Counters.MaxTicksAndNum, 0, 0);
		while (ElapsedTicks > (static_cast<uint64>(PreviousMax) >> NumBits))
		{
			const LONG64 Observed = InterlockedCompareExchange64(&Counters.MaxTicksAndNum, PackedSample, PreviousMax);
			if (Observed == PreviousMax)
			{
				if (Samples == 1 || Microseconds >= LockWarningMicroseconds)
				{
					auto Snapshot = GetLockTiming(Operation);
					Snapshot.MaxMicroseconds = Microseconds;
					Snapshot.MaxTicks = ElapsedTicks;
					Snapshot.NumBeforeMax = NumBefore;
					Print(Index, Snapshot, false, WarnOnSlow && Microseconds >= LockWarningMicroseconds);
				}
				break;
			}
			PreviousMax = Observed;
		}
	}

	FORCEINLINE void Print(uint32 Index, const FKrnlLockTiming& Snapshot, bool Summary, bool Warning) const noexcept
	{
		const auto Level = Warning ? Argus::KernelLogging::ELogVerbosity::Warning : Argus::KernelLogging::ELogVerbosity::Log;
		if (!LogPerformance.IsEnabled(Level))
		{
			return;
		}
		// Capitalize the display label without changing the ETW queue name.
		const char* Name = Label && *Label ? Label : "Unknown";
		const char Initial = Name[0] >= 'a' && Name[0] <= 'z' ? static_cast<char>(Name[0] - 'a' + 'A') : Name[0];
		Argus::KernelLogging::Write(LogPerformance.Name, Level,
			"%c%s.%s%s Max=%I64uus Ticks=%I64u NumBeforeMax=%lu Avg=%I64u.%03I64uus Median=%s%luus Samples=%I64u\n",
			Initial, Name + 1, Names[Index], Summary ? " Summary" : "",
			static_cast<uint64>(Snapshot.MaxMicroseconds),
			static_cast<uint64>(Snapshot.MaxTicks),
			static_cast<uint32>(Snapshot.NumBeforeMax),
			static_cast<uint64>(Snapshot.AverageNanoseconds / 1000),
			static_cast<uint64>(Snapshot.AverageNanoseconds % 1000),
			Snapshot.bMedianIsLowerBound ? ">=" : "",
			static_cast<uint32>(Snapshot.MedianMicroseconds),
			static_cast<uint64>(Snapshot.Samples));
	}

	const char* Label;
	const char* const (&Names)[Count];
	bool WarnOnSlow;
	FStorage* Storage = nullptr;
	uint64 CounterFrequency = 0;
};
