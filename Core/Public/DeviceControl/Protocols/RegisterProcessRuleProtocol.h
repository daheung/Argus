#pragma once

#include "Core/Public/DeviceControl/Protocols/RegisterProcessProtocol.h"
#include "Core/Public/Policy/PolicyTypes.h"

namespace Argus::DeviceControl
{
    enum class EProcessSelector : uint32 { Any, Instance };

    struct FProcessSelector
    {
        EProcessSelector Kind;
        uint32 ProcessId;
        int64 CreatedAt;
    };

    struct FRegisterProcessRule
    {
        static constexpr uint32 CurrentVersion = 1;
        uint32 Version = CurrentVersion;
        Argus::Policy::EProcessPolicyFlags Flags{};
        FProcessSelector Actor{};
        FProcessSelector Target{};
    };

    static_assert(sizeof(FProcessSelector) == 16 && sizeof(FRegisterProcessRule) == 40);
    static_assert(sizeof(FOutRegisterProcess) == 4);

    constexpr bool IsValidSelector(const FProcessSelector& S) noexcept
    {
        return (S.Kind == EProcessSelector::Any && S.ProcessId == 0 && S.CreatedAt == 0) ||
            (S.Kind == EProcessSelector::Instance && S.ProcessId != 0 && S.CreatedAt > 0);
    }

    constexpr bool IsValidProcessRule(const FRegisterProcessRule& Rule) noexcept
    {
        using F = Argus::Policy::EProcessPolicyFlags;
        constexpr uint32 ActorMask = static_cast<uint32>(F::ActorBlockChildProcessCreation) |
            static_cast<uint32>(F::ActorReduceProcessHandleRights) | static_cast<uint32>(F::ActorReduceThreadHandleRights);
        constexpr uint32 TargetMask = static_cast<uint32>(F::TargetReduceProcessHandleRights) |
            static_cast<uint32>(F::TargetReduceThreadHandleRights);
        const bool HasActor = Rule.Actor.Kind == EProcessSelector::Instance;
        const bool HasTarget = Rule.Target.Kind == EProcessSelector::Instance;
        const uint32 Allowed = (HasActor ? ActorMask : 0u) | (HasTarget ? TargetMask : 0u);
        return Rule.Version == Rule.CurrentVersion && IsValidSelector(Rule.Actor) && IsValidSelector(Rule.Target) &&
            (HasActor || HasTarget) && (static_cast<uint32>(Rule.Flags) & ~Allowed) == 0;
    }
}
