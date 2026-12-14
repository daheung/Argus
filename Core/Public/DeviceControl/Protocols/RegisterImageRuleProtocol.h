#pragma once

#include "Core/Public/DeviceControl/Protocols/RegisterProcessRuleProtocol.h"

enum class ESecurityImageMatchScope : uint32
{
    // Never matches. Invalid for registration regardless of actor or path.
    MatchNone,

    // Optional actor. Requires a nonempty path and an exact case-insensitive match.
    MatchFileOnly,

    // Optional actor. Requires a nonempty directory path. Matches descendants only, ignoring case.
    MatchDirectoryTree,

    // Optional actor. Compares the nonempty rule text with the full path or the final file name, ignoring case.
    MatchAny,

    // Requires a specific actor and an empty rule path. Matches every image in that process.
    MatchAll,

    // Optional actor. Matches the complete file name including its extension, ignoring case.
    // Registration rejects empty names, path separators and colons.
    MatchFileNameOnly,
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
    constexpr bool IsValidImageRuleScope(ESecurityImageMatchScope Scope, bool bHasActor,
        const WIDECHAR* Path, uint32 Chars) noexcept
    {
        if (Chars && !Path) return false;
        for (uint32 Index = 0; Index < Chars; ++Index)
        {
            const WIDECHAR Ch = Path[Index];
            if (!Ch) return false;
            if (Scope == ESecurityImageMatchScope::MatchFileNameOnly &&
                (Ch == L'\\' || Ch == L'/' || Ch == L':')) return false;
        }

        switch (Scope)
        {
        case ESecurityImageMatchScope::MatchFileOnly:
        case ESecurityImageMatchScope::MatchFileNameOnly:
        case ESecurityImageMatchScope::MatchDirectoryTree:
        case ESecurityImageMatchScope::MatchAny:
            return Chars != 0;
        case ESecurityImageMatchScope::MatchAll:
            return bHasActor && Chars == 0;
        default:
            return false;
        }
    }

    // ImagePathBytes counts UTF-16 bytes after this header, excluding the terminator.
    // The scope selects a path, a file name or an empty payload for MatchAll.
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
