#include "SecurityProcessRules.h"

namespace
{
    using EFlags = Argus::Policy::EProcessPolicyFlags;
    constexpr uint32 ActorMask = static_cast<uint32>(EFlags::ActorBlockChildProcessCreation) |
        static_cast<uint32>(EFlags::ActorReduceProcessHandleRights) |
        static_cast<uint32>(EFlags::ActorReduceThreadHandleRights);
    constexpr uint32 TargetMask = static_cast<uint32>(EFlags::TargetReduceProcessHandleRights) |
        static_cast<uint32>(EFlags::TargetReduceThreadHandleRights);
}

FSecurityProcessRules::~FSecurityProcessRules() noexcept
{
    for (int32 Index = 0; Index < Entries.Num(); ++Index)
    {
        const auto& Entry = Entries[Index];
        if (Entry.Actor) ObDereferenceObject(Entry.Actor);
        if (Entry.Target) ObDereferenceObject(Entry.Target);
    }
}

bool FSecurityProcessRules::Register(PEPROCESS Actor, PEPROCESS Target, EFlags Flags,
    bool& AlreadyRegistered) noexcept
{
    AlreadyRegistered = false;
    if (!Actor && !Target)
        return false;
    if (Actor && Target && (static_cast<uint32>(Flags) & ~(ActorMask | TargetMask)) != 0)
        return false;

    FSecurityProcessRule Entry;
    Entry.ActorType = Actor ? EActorType::Process : EActorType::Any;
    Entry.TargetType = Target ? ETargetType::Process : ETargetType::Any;
    Entry.Actor = Actor;
    Entry.Target = Target;
    Entry.Flags = Flags;
    FLock::FWriteGuard Guard(Lock);
    AlreadyRegistered = Entries.FindIndexByPredicate([&Entry](const FSecurityProcessRule& Existing) {
        return Existing.Actor == Entry.Actor && Existing.Target == Entry.Target;
    }) != INDEX_NONE;
    if (AlreadyRegistered || Entries.Push(Entry) == INDEX_NONE)
        return false;

    if (Entry.Actor) ObReferenceObject(Entry.Actor);
    if (Entry.Target) ObReferenceObject(Entry.Target);
    return true;
}

bool FSecurityProcessRule::AppliesToActor() const noexcept
{
    return ActorType == EActorType::Process &&
        (TargetType == ETargetType::Any || (static_cast<uint32>(Flags) & ActorMask) != 0);
}

void FSecurityProcessRules::Remove(PEPROCESS Process) noexcept
{
    if (!Process)
        return;
    FLock::FWriteGuard Guard(Lock);
    for (int32 Index = Entries.Num(); Index > 0; --Index)
    {
        const auto& Entry = Entries[Index - 1];
        if (Entry.Actor != Process && Entry.Target != Process)
            continue;

        FSecurityProcessRule Removed{};
        Entries.PopAt(Index - 1, Removed);
        if (Removed.Actor) ObDereferenceObjectDeferDelete(Removed.Actor);
        if (Removed.Target) ObDereferenceObjectDeferDelete(Removed.Target);
    }
}
