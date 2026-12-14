#pragma once

#include "Core/Public/Templates/TypeTraits.h"
#include "Kernel/Public/Containers/KrnlArray.h"
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlContainerLock.h"
#include "Kernel/Public/Containers/KrnlSpscCircularQueue.h"

template <typename OperationDescriptor, EPoolType InPoolType, EContainerLockType InLockType>
class FOperationContainer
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
		FWriteGuard Guard(Lock);
		if (bInitialized)
		{
			return true;
		}
		bInitialized = Container.Initialize(MaxEvents) == EContainerStatus::Success;
		return bInitialized;
	}

	FORCEINLINE bool Push(DescriptorType&& Descriptor)
	{
		FWriteGuard Guard(Lock);
		if (!bInitialized || Container.Push(MoveTempIfPossible(Descriptor)) == INDEX_NONE)
		{
			++DroppedCount;
			return false;
		}
		return true;
	}

	NODISCARD uint64 GetDroppedCount() const noexcept
	{
		FReadGuard Guard(Lock);
		return DroppedCount;
	}

	NODISCARD bool TryPop(DescriptorType& OutDescriptor) noexcept
	{
		FWriteGuard Guard(Lock);
		return bInitialized && Container.TryPopConsumer([&OutDescriptor](DescriptorType& QueuedDescriptor) noexcept
			{
				DestructItem(&OutDescriptor);
				ConstructItem(&OutDescriptor, MoveTemp(QueuedDescriptor));
			});
	}

	template <typename PredicateType>
	NODISCARD bool TryPopByPredicate(PredicateType&& Predicate, DescriptorType& OutDescriptor) noexcept
	{
		FWriteGuard Guard(Lock);
		return bInitialized && Container.TryPopByPredicate(Forward<PredicateType>(Predicate), OutDescriptor);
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
		FReadGuard Guard(Lock);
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
	}

	NODISCARD bool IsEmpty() const noexcept
	{
		FReadGuard Guard(Lock);
		return Container.IsEmpty();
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
	typedef typename FLockType::FReadGuard  FReadGuard;
	typedef typename FLockType::FWriteGuard FWriteGuard;

	mutable FLockType Lock;
	TQueue Container;
	uint64 DroppedCount = 0;
	bool bInitialized = false;
};
