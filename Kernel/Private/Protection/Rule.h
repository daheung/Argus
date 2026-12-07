#pragma once

#include "Kernel/Public/Misc/KernelTypes.h"
#include "Kernel/Public/Misc/KernelDefines.h"
#include "Kernel/Public/Containers/KrnlName.h"
#include "Core/Public/Policy/RuleTypes.h"
#include "Kernel/Public/Containers/KrnlStringView.h"
#include "Core/Public/Misc/CString.h"

// Borrows an immutable array. Its backing storage must outlive the view.
template <typename T>
class TStaticArrayView
{
public:
    template <size_t N>
    constexpr FORCEINLINE TStaticArrayView(const T(&Items)[N]) noexcept
        : Data(Items)
        , Count(static_cast<uint32>(N))
    {
        static_assert(N <= TNumericLimits<uint32>::Max(), "Array is too large for a rule view.");
    }

    FORCEINLINE constexpr uint32 Num() const noexcept
    {
        return Count;
    }

    FORCEINLINE constexpr const T& operator[](uint32 Index) const noexcept
    {
        return Data[Index];
    }

private:
    const T* Data;
    uint32 Count;
};

// Fixed-capacity LIFO storage. All slots are constructed with the stack.
template <typename T, uint32 Capacity>
class TStaticStack
{
    static_assert(Capacity > 0, "A stack needs at least one slot.");

public:
    constexpr uint32 Num() const noexcept { return Count; }

    NODISCARD constexpr bool TryPush(const T& Value) noexcept(noexcept(Items[0] = Value))
    {
        if (Count == Capacity)
        {
            return false;
        }
        Items[Count] = Value;
        ++Count;
        return true;
    }

    NODISCARD constexpr bool TryPop(T& Out) noexcept(noexcept(Out = Items[0]))
    {
        if (Count == 0)
        {
            return false;
        }
        Out = Items[Count - 1];
        --Count;
        return true;
    }

    // Returns nullptr when empty.
    constexpr T* Top() noexcept { return Count ? &Items[Count - 1] : nullptr; }

private:
    T Items[Capacity]{};
    uint32 Count = 0;
};

namespace Argus::Policy::Detection
{
    // Field IDs in the order in which the callback passes its values to the detection rule evaluator.
    template <EEventType Event>
    struct TEventStructure;

    template <>
    struct TEventStructure<EEventType::ProcessCreate>
    {
        inline static constexpr EEventFieldType Fields[] = {
            EEventFieldType::Image,
            EEventFieldType::CommandLine
        };
    };

    struct FPredicate
    {
        EEventFieldType Field;
        EEventCaseSensitivity Case;

        FStringView Expected;
    };

    // Each text comparison consumes one predicate and pushes one bool.
    enum class EOp : uint8 { Equals, Contains, StartsWith, EndsWith, Glob, And, Or, Not };

    template <EOp Op>
    struct TOperation;

    template <> struct TOperation<EOp::And> { static FORCEINLINE constexpr bool Apply(bool Lhs, bool Rhs) noexcept { return Lhs && Rhs; } };
    template <> struct TOperation<EOp::Or > { static FORCEINLINE constexpr bool Apply(bool Lhs, bool Rhs) noexcept { return Lhs || Rhs; } };
    template <> struct TOperation<EOp::Not> { static FORCEINLINE constexpr bool Apply(bool Exp          ) noexcept { return !Exp; } };

    namespace Private
    {
        FORCEINLINE constexpr ESearchCase::Type SearchCase(EEventCaseSensitivity Case) noexcept
        {
            return Case == EEventCaseSensitivity::IgnoreCase ? ESearchCase::IgnoreCase : ESearchCase::CaseSecsitive;
        }
    }

    template <>
    struct TOperation<EOp::Equals>
    {
        static FORCEINLINE bool Apply(FStringView Actual, FStringView Expected, EEventCaseSensitivity Case) noexcept
        {
            return Actual.Compare(Expected, Private::SearchCase(Case)) == 0;
        }
    };

    template <>
    struct TOperation<EOp::Contains>
    {
        static FORCEINLINE bool Apply(FStringView Actual, FStringView Expected, EEventCaseSensitivity Case) noexcept
        {
            return Actual.Contains(Expected, Private::SearchCase(Case));
        }
    };

    template <>
    struct TOperation<EOp::StartsWith>
    {
        static FORCEINLINE bool Apply(FStringView Actual, FStringView Expected, EEventCaseSensitivity Case) noexcept
        {
            return Actual.StartsWith(Expected, Private::SearchCase(Case));
        }
    };

    template <>
    struct TOperation<EOp::EndsWith>
    {
        static FORCEINLINE bool Apply(FStringView Actual, FStringView Expected, EEventCaseSensitivity Case) noexcept
        {
            return Actual.EndsWith(Expected, Private::SearchCase(Case));
        }
    };

    template <>
    struct TOperation<EOp::Glob>
    {
        static FORCEINLINE bool Apply(FStringView Actual, FStringView Pattern, EEventCaseSensitivity Case) noexcept
        {
            size_t ActualIndex = 0;
            size_t PatternIndex = 0;
            size_t StarIndex = static_cast<size_t>(INDEX_NONE);
            size_t StarMatchIndex = 0;

            while (ActualIndex < Actual.Len())
            {
                if (PatternIndex < Pattern.Len() &&
                    (Pattern.GetData()[PatternIndex] == L'?' ||
                        (Pattern.GetData()[PatternIndex] != L'*' &&
                        EqualChar(Actual.GetData()[ActualIndex], Pattern.GetData()[PatternIndex], Case))))
                {
                    ++ActualIndex;
                    ++PatternIndex;
                }
                else if (PatternIndex < Pattern.Len() && Pattern.GetData()[PatternIndex] == L'*')
                {
                    StarIndex = PatternIndex++;
                    StarMatchIndex = ActualIndex;
                }
                else if (StarIndex != static_cast<size_t>(INDEX_NONE))
                {
                    PatternIndex = StarIndex + 1;
                    ActualIndex = ++StarMatchIndex;
                }
                else
                {
                    return false;
                }
            }

            while (PatternIndex < Pattern.Len() && Pattern.GetData()[PatternIndex] == L'*')
            {
                ++PatternIndex;
            }

            return PatternIndex == Pattern.Len();
        }

    private:
        static FORCEINLINE bool EqualChar(WIDECHAR Left, WIDECHAR Right, EEventCaseSensitivity Case) noexcept
        {
            if (Case == EEventCaseSensitivity::MatchCase)
            {
                return Left == Right;
            }

            return RtlUpcaseUnicodeChar(Left) == RtlUpcaseUnicodeChar(Right);
        }
    };

    inline constexpr uint16 MaxEvaluationStackDepth = 64u;

    struct FRule
    {
        // 36 GUID characters and the terminator.
        FKrnlName<37> Id;
        
        EEventType EventType;

        TStaticArrayView<FPredicate> Predicates;
        TStaticArrayView<EOp> Condition;

        uint16 MaxStackDepth;
    };

    enum class EEvaluateResult : uint8
    {
        NoMatch,
        Match,
        MissingField,
        InvalidInput,
    };

    /**
     * @brief Evaluate one compiled rule against one event without allocating. Call at IRQL <= APC_LEVEL.
     * @param Fields Borrowed text views in TEventStructure<Event> order.
     * @return Match or NoMatch according to the event type and rule condition.
     * MissingField means a referenced event field was unavailable. InvalidInput indicates
     * invalid evaluation input or an IRQL above APC_LEVEL.
     */
    template <EEventType Event, size_t N>
    NODISCARD EEvaluateResult EvaluateDetectionRule(const FRule& Rule, const FStringView (&Fields)[N]) noexcept;

    class FBuiltInDetectionRules
    {
    public:
        // The generated table and its backing arrays live for the driver lifetime.
        NODISCARD TStaticArrayView<FRule> GetRules() const noexcept;
    };
}

#include "Kernel/Private/Protection/DetectionRuleEvaluator.inl"
