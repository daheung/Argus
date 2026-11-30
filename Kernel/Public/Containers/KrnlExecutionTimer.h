#pragma once

#include "Core/Public/Math/NumericLimits.h"
#include "Kernel/Public/Misc/KernelDefines.h"

// Allocation-free interval timer. Start and Stop may run at DISPATCH_LEVEL.
// Cache QueryFrequency() during initialization when converting many samples.
class FKrnlExecutionTimer final
{
public:
	FKrnlExecutionTimer() noexcept = default;

public:
	void Start() noexcept
	{
		StartedAt = KeQueryPerformanceCounter(nullptr).QuadPart;
		Elapsed = 0;
		bRunning = true;
	}

	// A repeated Stop returns the last completed interval.
	NODISCARD uint64 Stop() noexcept
	{
		if (bRunning)
		{
			const LONGLONG StoppedAt = KeQueryPerformanceCounter(nullptr).QuadPart;
			Elapsed = StoppedAt >= StartedAt
				? static_cast<uint64>(StoppedAt) - static_cast<uint64>(StartedAt) : 0;
			bRunning = false;
		}
		return Elapsed;
	}

	NODISCARD FORCEINLINE uint64 GetElapsedTicks() const noexcept 
	{ 
		return Elapsed; 
	}

	NODISCARD FORCEINLINE bool IsRunning() const noexcept 
	{ 
		return bRunning; 
	}

	struct FSample
	{
		uint32 DepthBefore;
		uint64 ElapsedTicks;
	};

	// Capture depth under the lock, then time only the operation. The caller
	// receives the completed sample after the guard has released the lock.
	template <typename GuardType, typename LockType, typename DepthType, typename FuncType, typename... ArgsType>
	static FORCEINLINE auto Measure(LockType& Lock, DepthType&& GetDepth, FSample& Sample, FuncType&& Func, ArgsType&&... Args) noexcept
		-> decltype(Invoke(Forward<FuncType>(Func), Forward<ArgsType>(Args)...))
	{
		GuardType Guard(Lock);
		Sample.DepthBefore = static_cast<uint32>(::Invoke(Forward<DepthType>(GetDepth)));

		FKrnlExecutionTimer Timer;
		Timer.Start();

		struct FStopTimer
		{
			FKrnlExecutionTimer& TimerRef;
			uint64& ElapsedTicks;
			~FStopTimer() noexcept { ElapsedTicks = TimerRef.Stop(); }
		} StopBeforeUnlock{ Timer, Sample.ElapsedTicks };

		return ::Invoke(Forward<FuncType>(Func), Forward<ArgsType>(Args)...);
	}

	NODISCARD static FORCEINLINE uint64 QueryFrequency() noexcept
	{
		LARGE_INTEGER Frequency{};
		(void)KeQueryPerformanceCounter(&Frequency);
		return Frequency.QuadPart > 0 ? static_cast<uint64>(Frequency.QuadPart) : 0;
	}

	NODISCARD static FORCEINLINE uint64 TicksToMicroseconds(uint64 Ticks, uint64 Frequency) noexcept
	{
		if (Frequency == 0)
		{
			return 0;
		}

		constexpr uint64 MaxUint64 = TNumericLimits<uint64>::Max();
		if (Ticks > MaxUint64 / 1000000)
		{
			return MaxUint64;
		}

		return Ticks * 1000000 / Frequency;
	}

private:
	LONGLONG StartedAt = 0;
	uint64 Elapsed = 0;
	bool bRunning = false;
};
