#include "Kernel/Private/Protection/Rule.h"

namespace Argus::Policy::Detection
{
    template <size_t N>
    static constexpr FStringView Literal(const WIDECHAR (&Value)[N]) noexcept
    {
        return { Value, static_cast<uint32>(N - 1) };
    }

    // BEGIN SIGMAHQ BUILTIN RULES
    // Source: sigma_windows_policy.yml, SigmaHQ commit 54967d64e6dda2b4daa81f47f7a8bf1f591b68a0 (DRL-1.1).
    // 2 single-event rules; 0 documents excluded by the Agent validator.
    // A matching kernel event adapter must supply every referenced field before a rule is evaluated.

    // 1: HackTool - Empire PowerShell UAC Bypass (3268b746-88d8-4cd3-bffc-30077d02c787)
    static constexpr FPredicate Sigma0001Predicates[] = {
        { EEventFieldType::CommandLine, EEventCaseSensitivity::IgnoreCase, Literal(L" -NoP -NonI -w Hidden -c $x=$((gp HKCU:Software\\Microsoft\\Windows Update).Update)") },
        { EEventFieldType::CommandLine, EEventCaseSensitivity::IgnoreCase, Literal(L" -NoP -NonI -c $x=$((gp HKCU:Software\\Microsoft\\Windows Update).Update);") },
    };
    static constexpr EOp Sigma0001Condition[] = {
        EOp::Contains, EOp::Contains, EOp::Or,
    };

    // 2: LockerGoga Ransomware Activity (74db3488-fd28-480a-95aa-b7af626de068)
    static constexpr FPredicate Sigma0002Predicates[] = {
        { EEventFieldType::CommandLine, EEventCaseSensitivity::IgnoreCase, Literal(L"-i SM-tgytutrc -s") },
    };
    static constexpr EOp Sigma0002Condition[] = {
        EOp::Contains,
    };

    // END SIGMAHQ BUILTIN RULES

    static constexpr FRule BuiltInRules[] = {
        { decltype(FRule::Id)::FromLiteral(L"3268b746-88d8-4cd3-bffc-30077d02c787"), EEventType::ProcessCreate, Sigma0001Predicates, Sigma0001Condition, 2 },
        { decltype(FRule::Id)::FromLiteral(L"74db3488-fd28-480a-95aa-b7af626de068"), EEventType::ProcessCreate, Sigma0002Predicates, Sigma0002Condition, 1 },
    };

    TStaticArrayView<FRule> FBuiltInDetectionRules::GetRules() const noexcept
    {
        return BuiltInRules;
    }
}
