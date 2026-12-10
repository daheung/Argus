#pragma once

#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlArray.h"
#include "Kernel/Public/Containers/KrnlString.h"
#include "Kernel/Public/Containers/KrnlContainerLock.h"
#include "Kernel/Private/Security/SecurityTypes.h"



#include "Core/Public/DeviceControl/Protocols/RegisterImageRuleProtocol.h"

/**
 * @brief Describes an image policy for one process instance or, with a null Actor, all processes.
 *
 * The caller keeps a non-null Actor valid through registration. On insertion,
 * FSecurityImageRules takes one process object reference for the entry. Updating
 * the same key retains that reference. Removal or store destruction releases it.
 *
 * Evaluate reads registered entries under the shared lock and returns decision flags by value.
 * Copying the rule or Actor pointer acquires no process reference.
 *
 * @note The reference keeps the EPROCESS object allocated. The process may still
 * exit, and individual image views may be unmapped during the object's lifetime.
 */
struct FSecurityImageRule
{
public:
    PEPROCESS Actor; // Null selects all processes.
    FPageString Image;
    ESecurityImageMatchScope ImageScope;
    ESecurityImageTrustSet ImageTrustSet;
    bool bVerifyContentsIfUntrusted;

public:
    FSecurityImageRule() noexcept
        : Actor(nullptr)
        , Image()
        , ImageScope(ESecurityImageMatchScope::MatchNone)
        , ImageTrustSet(ESecurityImageTrustSet::TrustAll)
        , bVerifyContentsIfUntrusted(false)
    {
    }

    NODISCARD bool Match(PEPROCESS Process, FStringView ImagePath) const noexcept;
};

namespace Argus::Security
{
    NODISCARD FORCEINLINE bool HasImageTrustFlag(const ESecurityImageTrustSet TrustSet, const ESecurityImageTrustSet TrustFlag) noexcept
    {
        return static_cast<uint16>(TrustSet & TrustFlag) != 0;
    }

    NODISCARD FORCEINLINE bool VerifyImageTrustSet(const IMAGE_INFO& ImageInfo, const FSecurityImageRule& Rule) noexcept
    {
        const uint32 ImageSignatureLevel = ImageInfo.ImageSignatureLevel;
        if (Rule.ImageTrustSet == ESecurityImageTrustSet::TrustNone)
        {
            return false;
        }
        
        ESecurityImageTrustSet TrustFlag = ESecurityImageTrustSet::TrustNone;
        switch (ImageSignatureLevel)
        {
        case SE_SIGNING_LEVEL_MICROSOFT:
            TrustFlag = ESecurityImageTrustSet::TrustMicrosoft;
            break;
        case SE_SIGNING_LEVEL_WINDOWS:
            TrustFlag = ESecurityImageTrustSet::TrustWindows;
            break;
        case SE_SIGNING_LEVEL_WINDOWS_TCB:
            TrustFlag = ESecurityImageTrustSet::TrustWindowsTCB;
            break;
        case SE_SIGNING_LEVEL_ANTIMALWARE:
            TrustFlag = ESecurityImageTrustSet::TrustAntimalware;
            break;
        case SE_SIGNING_LEVEL_AUTHENTICODE:
            TrustFlag = ESecurityImageTrustSet::TrustAuthenticode;
            break;
        case SE_SIGNING_LEVEL_UNSIGNED:
            TrustFlag = ESecurityImageTrustSet::TrustUnsigned;
            break;
        case SE_SIGNING_LEVEL_UNCHECKED:
            TrustFlag = ESecurityImageTrustSet::TrustUnchecked;
            break;
        default:
            return false;
        }

        return HasImageTrustFlag(Rule.ImageTrustSet, TrustFlag);
    }
}

// Image owns a separate paged allocation and has no pointers into the rule.
template <>
struct TIsTriviallyRelocatable<FSecurityImageRule>
{
    enum { Value = true };
};

class FSecurityImageRules
{
    using FLock = TKrnlContainerLock<EContainerLockType::Wait>;

public:
    FORCEINLINE explicit FSecurityImageRules(uint32 PoolTag) noexcept 
        : Rules(PoolTag) 
    {
    }

    ~FSecurityImageRules() noexcept;
    FSecurityImageRules(const FSecurityImageRules&) = delete;
    FSecurityImageRules& operator=(const FSecurityImageRules&) = delete;

public:
    // Register or update the policy for this actor, scope, and path.
    bool Register(FSecurityImageRule&& Rule) noexcept;
    bool Remove(PEPROCESS Actor, ESecurityImageMatchScope Scope, FStringView Image) noexcept;
    void RemoveForProcess(PEPROCESS Process) noexcept;

    // Aggregate all matching rules under one shared lock at IRQL <= APC_LEVEL.
    NODISCARD FSecurityExecutionResult Evaluate(PEPROCESS Process, FStringView ImagePath, const IMAGE_INFO* ImageInfo) const noexcept;

private:
    int32 FindIndex(PEPROCESS Actor, ESecurityImageMatchScope Scope, FStringView Image) const noexcept;
    void RemoveAt(int32 Index) noexcept;

    TPageArray<FSecurityImageRule> Rules;
    mutable FLock Lock;
};
