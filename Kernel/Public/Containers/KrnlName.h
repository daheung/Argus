#pragma once
#include "Kernel/Public/Misc/KernelDefines.h"
#include "Kernel/Public/Containers/KrnlArray.h"

/**
 * Mutable UTF-16 name with fixed inline storage.
 * Capacity includes the null terminator: FKrnlName<7> can hold L"ABCDEF".
 */
template <size_t InCapacity>
class FKrnlName
{
public:
	static constexpr size_t Capacity = InCapacity;
	static constexpr size_t MaxNameLength = Capacity - 1;

	static_assert(Capacity > 0, "A name needs space for its null terminator.");
	static_assert(Capacity <= 0x7fffffff / sizeof(WIDECHAR),
		"Capacity must fit the array's element count and byte-size limits.");

	using ElementType = WIDECHAR;
	using AllocatorType = TKrnlFixedAllocator<ElementType, static_cast<int32>(Capacity), int32>;
	using SizeType = typename AllocatorType::SizeType;

	constexpr FKrnlName() noexcept = default;

	/** Creates an inline name from a UTF-16 literal, up to its first null. */
	template <size_t N>
	NODISCARD static constexpr FKrnlName FromLiteral(const WIDECHAR (&Literal)[N]) noexcept
	{
		static_assert(N <= Capacity, "Name literal exceeds the capacity including its terminator.");
		FKrnlName Result{};
		while (static_cast<size_t>(Result.Length) < N - 1 && Literal[Result.Length] != L'\0')
		{
			Result.Data[Result.Length] = Literal[Result.Length];
			++Result.Length;
		}
		return Result;
	}

	/** Copies CharacterCount code units; Source need not be null terminated. */
	NODISCARD FORCEINLINE bool TryAssign(const WIDECHAR* Source, size_t CharacterCount) noexcept
	{
		if (CharacterCount > MaxNameLength || (CharacterCount != 0 && Source == nullptr))
		{
			return false;
		}

		for (size_t Index = 0; Index < CharacterCount; ++Index)
		{
			if (Source[Index] == L'\0')
			{
				return false;
			}
		}

		if (CharacterCount != 0)
		{
			RtlMoveMemory(Data, Source, CharacterCount * sizeof(WIDECHAR));
		}
		Length = static_cast<SizeType>(CharacterCount);
		Data[Length] = L'\0';
		return true;
	}

	/** Accepts any null-terminated name that fits within Capacity. */
	NODISCARD FORCEINLINE bool TryAssignCString(const WIDECHAR* Source) noexcept
	{
		if (Source == nullptr)
		{
			return false;
		}

		for (size_t Index = 0; Index < Capacity; ++Index)
		{
			if (Source[Index] == L'\0')
			{
				return TryAssign(Source, Index);
			}
		}
		return false;
	}

	NODISCARD FORCEINLINE bool TrySetChar(size_t Index, WIDECHAR Character) noexcept
	{
		if (Index >= Len() || Character == L'\0')
		{
			return false;
		}
		Data[Index] = Character;
		return true;
	}

public:
	NODISCARD constexpr const WIDECHAR* operator*() const noexcept { return Data; }
	NODISCARD constexpr const WIDECHAR* GetData() const noexcept { return Data; }
	NODISCARD constexpr size_t Len() const noexcept { return static_cast<size_t>(Length); }
	NODISCARD constexpr bool IsEmpty() const noexcept { return Length == 0; }
	NODISCARD static constexpr size_t GetCapacity() noexcept { return Capacity; }

public:
	/** The argument types enforce matching capacities. */
	static FORCEINLINE void Swap(FKrnlName& First, FKrnlName& Second) noexcept
	{
		if (&First == &Second)
		{
			return;
		}

		const SizeType Count = First.Length > Second.Length ? First.Length : Second.Length;
		for (SizeType Index = 0; Index <= Count; ++Index)
		{
			const WIDECHAR Temp = First.Data[Index];
			First.Data[Index] = Second.Data[Index];
			Second.Data[Index] = Temp;
		}
		const SizeType TempLength = First.Length;
		First.Length = Second.Length;
		Second.Length = TempLength;
	}

	NODISCARD FORCEINLINE bool operator==(const FKrnlName& Other) const noexcept
	{
		if (Len() != Other.Len())
		{
			return false;
		}
		for (size_t Index = 0; Index < Len(); ++Index)
		{
			if (GetData()[Index] != Other.GetData()[Index])
			{
				return false;
			}
		}
		return true;
	}

	NODISCARD FORCEINLINE bool operator!=(const FKrnlName& Other) const noexcept
	{
		return !(*this == Other);
	}

private:
	WIDECHAR Data[Capacity]{};
	SizeType Length = 0;
};
