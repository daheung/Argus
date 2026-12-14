#include "SecurityImageRules.h"

namespace
{
    bool IsValid(const FSecurityImageRule& Rule) noexcept
    {
        if ((static_cast<uint16>(Rule.ImageTrustSet) & ~static_cast<uint16>(ESecurityImageTrustSet::TrustAll)) != 0)
        {
            return false;
        }

        const auto Path = Rule.Image.AsView();
        return Argus::DeviceControl::IsValidImageRuleScope(
            Rule.ImageScope, Rule.Actor != nullptr, Path.GetData(), Path.Len());
    }
}

int32 FSecurityImageRulesExecutionState::FindIndexLocked(uint64 RuleId, uint64 Generation) const noexcept
{
    return States.FindIndexByPredicate([&](const FStatePtr& State) 
    {
        return State->RuleId == RuleId && State->Generation == Generation;
    });
}

bool FSecurityImageRulesExecutionState::Add(uint64 RuleId, uint64 Generation) noexcept
{
    TPageArrayLock::FWriteGuard Guard(Lock);
    if (!RuleId || !Generation || FindIndexLocked(RuleId, Generation) != INDEX_NONE)
    {
        return false;
    }
    auto State = MakeShared<EPoolType::NonPaged, FSecurityImageRuleExecutionState>(RuleId, Generation);
    return State && States.Push(State) != INDEX_NONE;
}

FSecurityImageRulesExecutionState::FStatePtr FSecurityImageRulesExecutionState::Borrow(uint64 RuleId, uint64 Generation) const noexcept
{
    TPageArrayLock::FReadGuard Guard(Lock);
    const int32 Index = FindIndexLocked(RuleId, Generation);
    if (Index == INDEX_NONE)
    {
        return FStatePtr();
    }
    return FStatePtr(States[Index]);
}

bool FSecurityImageRulesExecutionState::TryRemove(uint64 RuleId, uint64 Generation) noexcept
{
    return RemoveImpl(RuleId, Generation, false);
}

bool FSecurityImageRulesExecutionState::Remove(uint64 RuleId, uint64 Generation) noexcept
{
    return RemoveImpl(RuleId, Generation, true);
}

bool FSecurityImageRulesExecutionState::RemoveImpl(uint64 RuleId, uint64 Generation, bool bCheckSoleOwner) noexcept
{
    TPageArrayLock::FWriteGuard Guard(Lock);
    const int32 Index = FindIndexLocked(RuleId, Generation);
    if (Index == INDEX_NONE)
    {
        return false;
    }
    const bool bSoleOwner = States[Index].IsUnique();
    if (!bSoleOwner)
    {
        if (bCheckSoleOwner)
        {
            CORE_CHECK(bSoleOwner);
        }
        return false;
    }
    return States.RemoveAt(Index);
}

bool FSecurityImageRule::Match(PEPROCESS Process, FStringView ImagePath) const noexcept
{
    if (Actor && Actor != Process)
    {
        return false;
    }

    const FStringView Path = Image.AsView();
    if (ImageScope == ESecurityImageMatchScope::MatchAll)
    {
        return Actor != nullptr && Path.IsEmpty();
    }
    if (Path.IsEmpty())
    {
        return false;
    }

    const auto MatchFileOnly = [&]() noexcept -> bool
    {
        return ImagePath.Equals(Path, ESearchCase::IgnoreCase);
    };
    const auto MatchFileNameOnly = [&]() noexcept -> bool
    {
        FStringView FileName = ImagePath;
        FStringView Suffix;
        if (ImagePath.Split(L"\\", nullptr, &Suffix, ESearchCase::CaseSecsitive, ESearchDir::FromEnd))
        {
            FileName = Suffix;
        }
        if (FileName.Split(L"/", nullptr, &Suffix, ESearchCase::CaseSecsitive, ESearchDir::FromEnd))
        {
            FileName = Suffix;
        }

        return FileName.Equals(Path, ESearchCase::IgnoreCase);
    };
    const auto MatchDirectoryTree = [&]() noexcept -> bool
    {
        return ImagePath.Len() > Path.Len() &&
            ImagePath.StartsWith(Path, ESearchCase::IgnoreCase) &&
            (Path[Path.Len() - 1] == L'\\' || ImagePath[Path.Len()] == L'\\');
    };

    switch (ImageScope)
    {
    case ESecurityImageMatchScope::MatchAny:
        return MatchFileOnly() || MatchFileNameOnly();
    case ESecurityImageMatchScope::MatchFileOnly:
        return MatchFileOnly();
    case ESecurityImageMatchScope::MatchFileNameOnly:
        return MatchFileNameOnly();
    case ESecurityImageMatchScope::MatchDirectoryTree:
        return MatchDirectoryTree();
    default:
        return false;
    }
}

FSecurityImageRules::~FSecurityImageRules() noexcept
{
    for (int32 Index = 0; Index < Rules.Num(); ++Index)
    {
        DeactivateState(Rules[Index]);
        if (Rules[Index].Actor)
        {
            ObDereferenceObject(Rules[Index].Actor);
        }
    }
}

int32 FSecurityImageRules::FindIndex(PEPROCESS Actor, ESecurityImageMatchScope Scope, FStringView Image) const noexcept
{
    return Rules.FindIndexByPredicate([&](const FSecurityImageRule& Rule) {
        return Rule.Actor == Actor && Rule.ImageScope == Scope &&
            Rule.Image.AsView().Equals(Image, ESearchCase::IgnoreCase);
    });
}

bool FSecurityImageRules::Register(FSecurityImageRule&& Rule) noexcept
{
    if (!IsValid(Rule))
    {
        return false;
    }

    FLock::FWriteGuard Guard(Lock);
    const auto Existing = FindIndex(Rule.Actor, Rule.ImageScope, Rule.Image.AsView());
    if (Existing != INDEX_NONE && Rules[Existing].ImageTrustSet == Rule.ImageTrustSet &&
        Rules[Existing].bVerifyContentsIfUntrusted == Rule.bVerifyContentsIfUntrusted)
    {
        return true;
    }

    if (Existing != INDEX_NONE)
    {
        auto& Entry = Rules[Existing];
        if (!ExecutionStates.Add(Entry.RuleId, Entry.Generation + 1))
        {
            return false;
        }
        DeactivateState(Entry);
        ++Entry.Generation;
        Entry.ImageTrustSet = Rule.ImageTrustSet;
        Entry.bVerifyContentsIfUntrusted = Rule.bVerifyContentsIfUntrusted;
        return true;
    }

    Rule.RuleId = LastRuleId + 1;
    Rule.Generation = 1;
    const auto Index = Rules.Push(MoveTemp(Rule));
    if (Index == INDEX_NONE)
    {
        return false;
    }

    if (!ExecutionStates.Add(Rules[Index].RuleId, Rules[Index].Generation))
    {
        Rules.RemoveAt(Index);
        return false;
    }
    LastRuleId = Rules[Index].RuleId;
    if (Rules[Index].Actor)
    {
        ObReferenceObject(Rules[Index].Actor);
    }
    return true;
}

void FSecurityImageRules::DeactivateState(const FSecurityImageRule& Rule) noexcept
{
    {
        auto State = ExecutionStates.Borrow(Rule.RuleId, Rule.Generation);
        if (!State)
        {
            return;
        }
        TNonPageArrayLock::FGuard Guard(State->StateLock);
        State->bActive = false;
    }
    // An outstanding borrower keeps this entry available for explicit removal.
    (void)ExecutionStates.TryRemove(Rule.RuleId, Rule.Generation);
}

void FSecurityImageRules::RemoveAt(int32 Index) noexcept
{
    DeactivateState(Rules[Index]);
    PEPROCESS Actor = Rules[Index].Actor;
    Rules.RemoveAt(Index);
    if (Actor)
    {
        ObDereferenceObjectDeferDelete(Actor);
    }
}

bool FSecurityImageRules::Remove(PEPROCESS Actor, ESecurityImageMatchScope Scope, FStringView Image) noexcept
{
    FLock::FWriteGuard Guard(Lock);
    const auto Index = FindIndex(Actor, Scope, Image);
    if (Index == INDEX_NONE)
    {
        return false;
    }

    RemoveAt(Index);
    return true;
}

void FSecurityImageRules::RemoveForProcess(PEPROCESS Process) noexcept
{
    if (!Process)
    {
        return;
    }

    FLock::FWriteGuard Guard(Lock);
    for (int32 Index = Rules.Num(); Index > 0; --Index)
    {
        if (Rules[Index - 1].Actor == Process)
        {
            RemoveAt(Index - 1);
        }
    }
}
