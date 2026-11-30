#pragma once

#include "Kernel/Public/Containers/KrnlSpscCircularQueue.h"

// Bounded FIFO for one producer and one consumer. Initialize before either starts.
// Serialize additional producers or additional consumers externally.
template <EPoolType PoolType, typename ElementType, typename AllocatorType>
class TQueue
{
public:
	using SizeType = typename AllocatorType::SizeType;

	TQueue() = default;
	explicit TQueue(uint32 PoolTag) noexcept : Storage(PoolTag) {}

	NODISCARD EContainerStatus Initialize(SizeType Capacity) noexcept
	{
		return Storage.Initialize(Capacity);
	}

	// A full queue rejects the new element and retains every queued element.
	NODISCARD bool TryPush(const ElementType& Element) noexcept
	{
		return Storage.Push(Element) != static_cast<SizeType>(INDEX_NONE);
	}

	NODISCARD bool TryPush(ElementType&& Element) noexcept
	{
		return Storage.Push(Forward<ElementType>(Element)) != static_cast<SizeType>(INDEX_NONE);
	}

	NODISCARD bool TryPop(ElementType& OutElement) noexcept
	{
		return Storage.TryPop(OutElement);
	}

	NODISCARD bool IsEmpty() const noexcept { return Storage.IsEmpty(); }
	NODISCARD SizeType Num() const noexcept { return Storage.Num(); }

private:
	TSpscCircularQueue<PoolType, ElementType, AllocatorType> Storage;
};
