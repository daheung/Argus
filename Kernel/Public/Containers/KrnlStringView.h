#pragma once

#include "Kernel/Public/Misc/KernelDefines.h"

#include "Core/Public/Misc/CString.h"

namespace ESearchCase
{
	enum Type
	{
		CaseSecsitive,
		IgnoreCase,
	};
}

namespace ESearchDir
{
	enum Type
	{
		FromStart,
		FromEnd,
	};
}

// Borrows Count code units. The buffer must outlive the view and may omit a terminator.
// IgnoreCase comparisons use RTL character conversion at IRQL <= APC_LEVEL.
template <typename CharType>
class TStringView
{
	static_assert(TIsSame<CharType, WIDECHAR>::Value || TIsSame<CharType, ANSICHAR>::Value, "TStringView supports wide and ANSI kernel strings.");

public:
	const CharType* DataPtr = nullptr;
	uint32 Size = 0;

	FORCEINLINE constexpr TStringView() noexcept = default;
	FORCEINLINE constexpr TStringView(const CharType* Buffer) noexcept
		: DataPtr(Buffer)
		, Size(Buffer ? TCString<CharType>::Strlen(Buffer) : 0)
	{
	}

	FORCEINLINE constexpr TStringView(const CharType* Buffer, uint32 Count) noexcept
		: DataPtr(Buffer)
		, Size(Count)
	{
	}

	// Borrow a counted UTF-16 buffer. Invalid descriptors leave the view null.
	template <typename Descriptor, typename = typename TEnableIf<
		TIsSame<CharType, WIDECHAR>::Value && TIsSame<Descriptor, UNICODE_STRING>::Value>::Type>
	explicit FORCEINLINE constexpr TStringView(const Descriptor* Text) noexcept
	{
		if (Text && Text->Buffer && Text->Length <= Text->MaximumLength &&
			Text->Length % sizeof(WCHAR) == 0)
		{
			DataPtr = Text->Buffer;
			Size = static_cast<uint32>(Text->Length / sizeof(WCHAR));
		}
	}

public:
	NODISCARD FORCEINLINE constexpr const CharType* GetData() const noexcept
	{
		return DataPtr;
	}

	NODISCARD FORCEINLINE constexpr uint32 Len() const noexcept
	{
		return Size;
	}

	NODISCARD FORCEINLINE constexpr bool IsEmpty() const noexcept
	{
		return Size == 0;
	}

	NODISCARD FORCEINLINE constexpr bool IsValidIndex(int64 Index) const noexcept
	{
		return Index >= 0 && Index < Size;
	}

	NODISCARD FORCEINLINE constexpr const CharType& operator[](uint32 Index) const noexcept
	{
		return DataPtr[Index];
	}

	NODISCARD FORCEINLINE int32 Compare(TStringView Other, ESearchCase::Type Case = ESearchCase::CaseSecsitive) const noexcept
	{
		const uint32 Common = Size < Other.Size ? Size : Other.Size;
		for (uint32 Index = 0; Index < Common; ++Index)
		{
			CharType Left = DataPtr[Index];
			CharType Right = Other.DataPtr[Index];
			if (Case == ESearchCase::IgnoreCase)
			{
				Left  = Upper(Left);
				Right = Upper(Right);
			}

			if (Left != Right)
			{
				return static_cast<uint32>(Left) < static_cast<uint32>(Right) ? -1 : 1;
			}
		}

		return Size == Other.Size ? 0 : (Size < Other.Size ? -1 : 1);
	}

	NODISCARD FORCEINLINE friend bool operator==(TStringView Lhs, TStringView Rhs) noexcept
	{
		return Lhs.Compare(Rhs, ESearchCase::IgnoreCase) == 0;
	}

	NODISCARD FORCEINLINE friend bool operator!=(TStringView Lhs, TStringView Rhs) noexcept
	{
		return Lhs.Compare(Rhs, ESearchCase::IgnoreCase) != 0;
	}

	NODISCARD FORCEINLINE friend bool operator<(TStringView Lhs, TStringView Rhs) noexcept
	{
		return Lhs.Compare(Rhs, ESearchCase::IgnoreCase) < 0;
	}

	NODISCARD FORCEINLINE friend bool operator<=(TStringView Lhs, TStringView Rhs) noexcept
	{
		return Lhs.Compare(Rhs, ESearchCase::IgnoreCase) <= 0;
	}

	NODISCARD FORCEINLINE friend bool operator>(TStringView Lhs, TStringView Rhs) noexcept
	{
		return Lhs.Compare(Rhs, ESearchCase::IgnoreCase) > 0;
	}

	NODISCARD FORCEINLINE friend bool operator>=(TStringView Lhs, TStringView Rhs) noexcept
	{
		return Lhs.Compare(Rhs, ESearchCase::IgnoreCase) >= 0;
	}

public:
	NODISCARD FORCEINLINE constexpr TStringView Left(int64 Count) const noexcept
	{
		return { DataPtr, ClampOffset(Count) };
	}

	NODISCARD FORCEINLINE constexpr TStringView RightChop(int64 Count) const noexcept
	{
		const uint32 Skip = ClampOffset(Count);
		return { Skip ? DataPtr + Skip : DataPtr, Size - Skip };
	}

	NODISCARD FORCEINLINE constexpr TStringView Right(int64 Count) const noexcept
	{
		return RightChop(Size - ClampOffset(Count));
	}

	NODISCARD FORCEINLINE constexpr TStringView LeftChop(int64 Count) const noexcept
	{
		return Left(Size - ClampOffset(Count));
	}

	NODISCARD FORCEINLINE constexpr TStringView Mid(int64 Start) const noexcept
	{
		return RightChop(Start);
	}

	NODISCARD FORCEINLINE constexpr TStringView Mid(int64 Start, int64 Count) const noexcept
	{
		if (Count <= 0)
		{
			return RightChop(Start).Left(0);
		}

		return RightChop(Start).Left(Start < 0 ? Count + Start : Count);
	}

	NODISCARD FORCEINLINE bool FindChar(CharType Value, int64& Index) const noexcept
	{
		Index = Find({ &Value, 1 }, ESearchCase::CaseSecsitive);
		return Index != INDEX_NONE;
	}

	NODISCARD FORCEINLINE bool FindLastChar(CharType Value, int64& Index) const noexcept
	{
		Index = Find({ &Value, 1 }, ESearchCase::CaseSecsitive, ESearchDir::FromEnd);
		return Index != INDEX_NONE;
	}

	NODISCARD FORCEINLINE bool Split(TStringView Separator, TStringView* LeftPart, TStringView* RightPart,
		ESearchCase::Type Case = ESearchCase::IgnoreCase, ESearchDir::Type Dir = ESearchDir::FromStart) const noexcept
	{
		const int64 Offset = Find(Separator, Case, Dir);
		if (Offset == INDEX_NONE)
		{
			return false;
		}

		const TStringView Prefix = Left(Offset);
		const TStringView Suffix = RightChop(Offset + Separator.Len());

		if (LeftPart)
		{
			*LeftPart = Prefix;
		}

		if (RightPart)
		{
			*RightPart = Suffix;
		}

		return true;
	}

	NODISCARD FORCEINLINE bool IsNumeric() const noexcept
	{
		if (IsEmpty())
		{
			return false;
		}

		uint32 Index = DataPtr[0] == '+' || DataPtr[0] == '-' ? 1 : 0;
		bool bHasDot = false;
		for (; Index < Size; ++Index)
		{
			const CharType C = DataPtr[Index];
			if (C == '.' && !bHasDot)
			{
				bHasDot = true;
			}
			else if (C < '0' || C > '9')
			{
				return false;
			}
		}

		return true;
	}

	NODISCARD FORCEINLINE bool Equals(TStringView Other, ESearchCase::Type Case = ESearchCase::CaseSecsitive) const noexcept
	{
		return Size == Other.Size && MatchesAt(0, Other, Case);
	}

	NODISCARD FORCEINLINE bool StartsWith(TStringView Prefix, ESearchCase::Type Case = ESearchCase::IgnoreCase) const noexcept
	{
		return Prefix.Size <= Size && MatchesAt(0, Prefix, Case);
	}

	NODISCARD FORCEINLINE bool EndsWith(TStringView Suffix, ESearchCase::Type Case = ESearchCase::IgnoreCase) const noexcept
	{
		return Suffix.Size <= Size && MatchesAt(Size - Suffix.Size, Suffix, Case);
	}

	NODISCARD FORCEINLINE int64 Find(TStringView Needle, ESearchCase::Type Case = ESearchCase::IgnoreCase,
		ESearchDir::Type Dir = ESearchDir::FromStart, int64 StartPosition = INDEX_NONE) const noexcept
	{
		if (Needle.Size > Size)
		{
			return INDEX_NONE;
		}
		if (Dir == ESearchDir::FromStart)
		{
			const int64 LastChar = Size ? Size - 1 : 0;
			const int64 Start = StartPosition < 0 ? 0 : (StartPosition > LastChar ? LastChar : StartPosition);
			for (int64 Offset = Start; Offset <= Size - Needle.Size; ++Offset)
			{
				if (MatchesAt(static_cast<uint32>(Offset), Needle, Case))
				{
					return Offset;
				}
			}
		}
		else
		{
			// Reverse search ends before StartPosition, even for an empty needle.
			const int64 End = StartPosition == INDEX_NONE || StartPosition >= Size ? Size : StartPosition;
			const uint32 Width = Needle.IsEmpty() ? 1 : Needle.Size;
			if (End < Width)
			{
				return INDEX_NONE;
			}
			for (int64 Offset = End - Width; Offset >= 0; --Offset)
			{
				if (MatchesAt(static_cast<uint32>(Offset), Needle, Case))
				{
					return Offset;
				}
			}
		}
		return INDEX_NONE;
	}

	NODISCARD FORCEINLINE bool Contains(TStringView Needle, ESearchCase::Type Case = ESearchCase::IgnoreCase,
		ESearchDir::Type Dir = ESearchDir::FromStart) const noexcept
	{
		return Find(Needle, Case, Dir) != INDEX_NONE;
	}

private:
	constexpr uint32 ClampOffset(int64 Offset) const noexcept
	{
		return Offset <= 0 ? 0 : (Offset >= Size ? Size : static_cast<uint32>(Offset));
	}

	static CharType Upper(CharType Value) noexcept
	{
		if constexpr (TIsSame<CharType, WIDECHAR>::Value)
		{
			return RtlUpcaseUnicodeChar(Value);
		}
		else
		{
			return RtlUpperChar(Value);
		}
	}

	bool MatchesAt(uint32 Offset, TStringView Other, ESearchCase::Type Case) const noexcept
	{
		for (uint32 Index = 0; Index < Other.Size; ++Index)
		{
			const CharType Left = DataPtr[Offset + Index];
			const CharType Right = Other.DataPtr[Index];
			if (Left != Right && (Case != ESearchCase::IgnoreCase || Upper(Left) != Upper(Right)))
			{
				return false;
			}
		}
		return true;
	}
};

using FStringView = TStringView<WIDECHAR>;
