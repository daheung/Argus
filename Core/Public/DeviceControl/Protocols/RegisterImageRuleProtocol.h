#pragma once

#include "Core/Public/DeviceControl/Protocols/RegisterProcessRuleProtocol.h"

enum class ESecurityImageMatchScope : uint32
{
    MatchNone,
    MatchFileOnly,
    MatchDirectoryTree,
    MatchAny,
};

// A zero mask keeps the rule active without granting any signing-level exemptions.
enum class ESecurityImageTrustSet : uint16
{
    TrustNone         = 0,
    TrustMicrosoft    = 1 << 0,
    TrustWindows      = 1 << 1,
    TrustWindowsTCB   = 1 << 2,
    TrustAntimalware  = 1 << 3,
    TrustAuthenticode = 1 << 4,
    TrustUnsigned     = 1 << 5,
    TrustUnchecked    = 1 << 6,
    TrustAll          = (1 << 7) - 1,
};

NODISCARD FORCEINLINE constexpr ESecurityImageTrustSet operator|(ESecurityImageTrustSet Lhs, ESecurityImageTrustSet Rhs) noexcept
{
    return static_cast<ESecurityImageTrustSet>(static_cast<uint16>(Lhs) | static_cast<uint16>(Rhs));
}

NODISCARD FORCEINLINE constexpr ESecurityImageTrustSet operator&(ESecurityImageTrustSet Lhs, ESecurityImageTrustSet Rhs) noexcept
{
    return static_cast<ESecurityImageTrustSet>(static_cast<uint16>(Lhs) & static_cast<uint16>(Rhs));
}

namespace Argus::DeviceControl
{
    // Followed by ImagePathBytes of UTF-16 path data without a terminator.
    struct FRegisterImageRule
    {
        static constexpr uint32 CurrentVersion = 1;
        uint32 Version = CurrentVersion;
        ESecurityImageMatchScope Scope = ESecurityImageMatchScope::MatchNone;
        FProcessSelector Actor{};
        ESecurityImageTrustSet TrustSet = ESecurityImageTrustSet::TrustAll;
        uint8 VerifyContentsIfUntrusted = 0;
        uint8 Reserved = 0;
        uint32 ImagePathBytes = 0;
    };
    static_assert(sizeof(FRegisterImageRule) == 32);
}
