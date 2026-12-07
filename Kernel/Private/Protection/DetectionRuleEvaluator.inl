#pragma once

namespace Argus::Policy::Detection
{
    template <EEventType Event, size_t N>
    EEvaluateResult EvaluateDetectionRule(const FRule& Rule, const FStringView (&Fields)[N]) noexcept
    {
        constexpr auto& FieldIds = TEventStructure<Event>::Fields;
        static_assert(N == RTL_NUMBER_OF(FieldIds), "Supply one value per event field in structure order.");
        if (KeGetCurrentIrql() > APC_LEVEL)
        {
            return EEvaluateResult::InvalidInput;
        }
        TStaticStack<bool, MaxEvaluationStackDepth> Stack;
        if (Rule.EventType != Event)
        {
            // A different event type makes the entire condition false.
            (void)Stack.TryPush(false);
        }
        else
        {
            if (Rule.MaxStackDepth == 0 || Rule.MaxStackDepth > MaxEvaluationStackDepth)
            {
                return EEvaluateResult::InvalidInput;
            }

            uint32 PredicateIndex = 0;

            EEvaluateResult TextError = EEvaluateResult::InvalidInput;
            auto ApplyText = [&](auto Operation) noexcept -> bool
            {
                if (PredicateIndex >= Rule.Predicates.Num() || Stack.Num() >= Rule.MaxStackDepth)
                {
                    return false;
                }

                const FPredicate& Predicate = Rule.Predicates[PredicateIndex++];
                const bool bIsValid = (Predicate.Field != EEventFieldType::Invalid) && Predicate.Expected.GetData() && Predicate.Expected.Len();
                if (!bIsValid)
                {
                    return false;
                }

                const FStringView* Actual = nullptr;
                for (size_t Index = 0; Index < N; ++Index)
                {
                    if (FieldIds[Index] == Predicate.Field)
                    {
                        Actual = &Fields[Index];
                        break;
                    }
                }
                if (!Actual || !Actual->GetData())
                {
                    TextError = EEvaluateResult::MissingField;
                    return false;
                }
                const bool Value = Operation.Apply(*Actual, Predicate.Expected, Predicate.Case);
                return Stack.TryPush(Value);
            };

            for (uint32 Index = 0; Index < Rule.Condition.Num(); ++Index)
            {
                bool bApplied;
                const EOp Op = Rule.Condition[Index];
                switch (Op)
                {
                case EOp::Equals:
                    bApplied = ApplyText(TOperation<EOp::Equals>{});
                    break;
                case EOp::Contains:
                    bApplied = ApplyText(TOperation<EOp::Contains>{});
                    break;
                case EOp::StartsWith:
                    bApplied = ApplyText(TOperation<EOp::StartsWith>{});
                    break;
                case EOp::EndsWith:
                    bApplied = ApplyText(TOperation<EOp::EndsWith>{});
                    break;
                case EOp::Glob:
                    bApplied = ApplyText(TOperation<EOp::Glob>{});
                    break;
                case EOp::And:
                case EOp::Or:
                {
                    bool Rhs;
                    if (!Stack.TryPop(Rhs))
                    {
                        return EEvaluateResult::InvalidInput;
                    }
                    bool* Lhs = Stack.Top();
                    if (!Lhs)
                    {
                        return EEvaluateResult::InvalidInput;
                    }
                    *Lhs = Op == EOp::And ? TOperation<EOp::And>::Apply(*Lhs, Rhs)
                                          : TOperation<EOp::Or>::Apply(*Lhs, Rhs);
                    continue;
                }
                case EOp::Not:
                {
                    bool* Value = Stack.Top();
                    if (!Value)
                    {
                        return EEvaluateResult::InvalidInput;
                    }
                    *Value = TOperation<EOp::Not>::Apply(*Value);
                    continue;
                }
                default:
                    return EEvaluateResult::InvalidInput;
                }
                if (!bApplied)
                {
                    return TextError;
                }
            }

            if (PredicateIndex != Rule.Predicates.Num() || Stack.Num() != 1)
            {
                return EEvaluateResult::InvalidInput;
            }
        }
        return *Stack.Top() ? EEvaluateResult::Match : EEvaluateResult::NoMatch;
    }
}
