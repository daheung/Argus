#include "SecurityImageRules.h"

namespace
{
    bool IsValid(const FSecurityImageRule& Rule) noexcept
    {
        if ((static_cast<uint16>(Rule.ImageTrustSet) & ~static_cast<uint16>(ESecurityImageTrustSet::TrustAll)) != 0)
        {
            return false;
        }

        switch (Rule.ImageScope)
        {
        case ESecurityImageMatchScope::MatchAny:
            return Rule.Actor != nullptr && Rule.Image.Len() == 0;
        case ESecurityImageMatchScope::MatchFileOnly:
        case ESecurityImageMatchScope::MatchDirectoryTree:
            return Rule.Image.Len() > 0;
        default:
            return false;
        }
    }
}

bool FSecurityImageRule::Match(PEPROCESS Process, FStringView ImagePath) const noexcept
{
    if (Actor && Actor != Process)
    {
        return false;
    }

    const FStringView Path = Image.AsView();
    switch (ImageScope)
    {
    case ESecurityImageMatchScope::MatchAny:
        return Actor != nullptr && Path.IsEmpty();
    case ESecurityImageMatchScope::MatchFileOnly:
        return !Path.IsEmpty() && ImagePath.Equals(Path, ESearchCase::IgnoreCase);
    case ESecurityImageMatchScope::MatchDirectoryTree:
        return !Path.IsEmpty() && ImagePath.Len() > Path.Len() &&
            ImagePath.StartsWith(Path, ESearchCase::IgnoreCase) &&
            (Path[Path.Len() - 1] == L'\\' || ImagePath[Path.Len()] == L'\\');
    default:
        return false;
    }
}

FSecurityImageRules::~FSecurityImageRules() noexcept
{
    for (int32 Index = 0; Index < Rules.Num(); ++Index)
    {
        if (Rules[Index].Actor)
        {
            ObDereferenceObject(Rules[Index].Actor);
        }
    }
}

FSecurityExecutionResult FSecurityImageRules::Evaluate(PEPROCESS Process, FStringView ImagePath, const IMAGE_INFO* ImageInfo) const noexcept
{
    FSecurityExecutionResult Result{};
    FLock::FReadGuard Guard(Lock);
    for (int32 Index = 0; Index < Rules.Num(); ++Index)
    {
        const auto& Rule = Rules[Index];
        if (!Rule.Match(Process, ImagePath))
            continue;

        Result.HasImageRule = true;
        Result.HasActorRule |= Rule.Actor != nullptr;
        if (ImageInfo && !Argus::Security::VerifyImageTrustSet(*ImageInfo, Rule))
        {
            Result.BlockCreation |= !Rule.bVerifyContentsIfUntrusted;
            Result.NeedsImageContentVerification |= Rule.bVerifyContentsIfUntrusted;
        }
    }
    if (Result.BlockCreation)
        Result.NeedsImageContentVerification = false;
    return Result;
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
    if (Existing != INDEX_NONE)
    {
        Rules[Existing].ImageTrustSet = Rule.ImageTrustSet;
        Rules[Existing].bVerifyContentsIfUntrusted = Rule.bVerifyContentsIfUntrusted;
        return true;
    }

    const auto Index = Rules.Push(MoveTemp(Rule));
    if (Index == INDEX_NONE)
    {
        return false;
    }

    if (Rules[Index].Actor)
    {
        ObReferenceObject(Rules[Index].Actor);
    }
    return true;
}

void FSecurityImageRules::RemoveAt(int32 Index) noexcept
{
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
