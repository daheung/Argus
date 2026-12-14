#pragma once
#include "Core/Public/DeviceControl/Protocols/RegisterImageRuleProtocol.h"
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlArray.h"
#include "Kernel/Public/Containers/KrnlString.h"
#include "Kernel/Public/Containers/KrnlSmartPointer.h"
#include "Kernel/Public/Containers/KrnlContainerLock.h"
#include "Kernel/Private/Security/SecurityTypes.h"

/**
 * @brief Tracks enforcement for one generation of an image rule.
 * Shared ownership is managed by the execution-state store and its borrowers.
 */
struct FSecurityImageRuleExecutionState
{
    /** Identifies the operation that produced the most recently recorded failure. */
    enum class EFailureStage : uint8
    {
        /** No failure has been recorded at this APC stage. */
        None,
        
        /** Allocation of the APC context failed. */
        ApcAllocation,
        
        /** Insertion into the target thread's APC queue failed. */
        ApcInsertion,
        
        /** The unmap call returned a failure status. */
        Unmap,
    };

public:
    /** Identifies the registered rule across updates to its policy. */
    const uint64 RuleId;

    /** Policy revision within RuleId. Together the two fields identify this state. */
    const uint64 Generation;

    /** Spin lock for reading or updating this generation's flag, counters and failure details together. */
    TNonPageArrayLock StateLock;
    
    /** Whether this policy generation is active for enforcement. */
    bool bActive = true;
    
    /** Number of requests to enforce this generation, including requests that fail before queueing. */
    uint64 EnforcementRequests = 0;

    /** Delivered requests skipped because this policy generation became inactive. */
    uint64 PolicyCancellations = 0;
    
    /** Calls made to unmap a view, including calls still in progress. */
    uint64 UnmapAttempts = 0;
    
    /** Unmap calls that returned a success status. */
    uint64 UnmapSuccesses = 0;
    
    /** Unmap calls that returned a failure status. */
    uint64 UnmapFailures = 0;

    /** Tracks scheduling failures, rundown events and the last failure for one APC stage. */
    struct FApcStatistics
    {
        /** Context allocation or queue insertion failures at this stage. */
        uint64 SchedulingFailures = 0;
        /** Queued APCs released by this stage's rundown routine. */
        uint64 ApcRundowns = 0;
        /** Most recent failure recorded at this stage and its corresponding status. */
        EFailureStage LastFailureStage = EFailureStage::None;

        /** Status recorded with LastFailureStage when this stage most recently failed. */
        NTSTATUS LastFailureStatus = STATUS_SUCCESS;
    };

    /** Statistics for the APC that queues the deferred image protection work. */
    FApcStatistics FirstApc;

    /** Statistics for the APC that checks the policy and attempts to unmap the image. */
    FApcStatistics SecondApc;

public:
    /** Creates an active state with zero counters for the supplied rule and generation. */
    FORCEINLINE explicit FSecurityImageRuleExecutionState(uint64 InRuleId, uint64 InGeneration) noexcept
        : RuleId(InRuleId)
        , Generation(InGeneration)
    {
    }

    /** Borrowers share the same state and lock through a strong reference. */
    FSecurityImageRuleExecutionState(const FSecurityImageRuleExecutionState&) = delete;
    /** Preserves the state's identity and synchronization when shared by multiple owners. */
    FSecurityImageRuleExecutionState& operator=(const FSecurityImageRuleExecutionState&) = delete;
};

// The handle and its reference controller have no pointers into the array slot.
template <>
struct TIsTriviallyRelocatable<TKrnlSharedPtr<FSecurityImageRuleExecutionState>>
{
    static constexpr bool Value = true;
};

/** Stores one state per rule generation. All operations require IRQL <= APC_LEVEL. */
class FSecurityImageRulesExecutionState
{
public:
    using FStatePtr = TKrnlSharedPtr<FSecurityImageRuleExecutionState>;

    FORCEINLINE explicit FSecurityImageRulesExecutionState(uint32 PoolTag) noexcept 
        : States(PoolTag) 
    {
    }

public:
    // Returns false on a duplicate key or allocation failure.
    NODISCARD bool Add(uint64 RuleId, uint64 Generation) noexcept;

    // Returns an empty handle when the key is absent.
    NODISCARD FStatePtr Borrow(uint64 RuleId, uint64 Generation) const noexcept;
    
    // Both return false for a missing key or an outstanding strong reference.
    NODISCARD bool TryRemove(uint64 RuleId, uint64 Generation) noexcept;

    NODISCARD bool Remove(uint64 RuleId, uint64 Generation) noexcept;

private:
    int32 FindIndexLocked(uint64 RuleId, uint64 Generation) const noexcept;
    bool RemoveImpl(uint64 RuleId, uint64 Generation, bool bCheckSoleOwner) noexcept;

    TPageArray<FStatePtr> States;
    mutable TPageArrayLock Lock;
};

/**
 * @brief Describes an image policy for one process instance or, with a null Actor, all processes.
 *
 * The caller keeps a non-null Actor valid through registration. On insertion,
 * FSecurityImageRules takes one process object reference for the entry. Updating
 * the same key retains that reference. Removal or store destruction releases it.
 *
 * ForEach holds the store's shared lock while its predicate runs. The predicate
 * may borrow the entry and its Actor for synchronous calls within that scope.
 * Copying the Actor pointer acquires no process reference. A consumer that needs
 * the process after the predicate returns must hold an independent reference.
 *
 * @note The reference keeps the EPROCESS object allocated. The process may still
 * exit, and individual image views may be unmapped during the object's lifetime.
 */
struct FSecurityImageRule
{
public:
    uint64 RuleId = 0; // Assigned on insertion.
    uint64 Generation = 0;
    PEPROCESS Actor; // Null selects all processes.
    FPageString Image;
    ESecurityImageMatchScope ImageScope;
    ESecurityImageTrustSet ImageTrustSet;
    bool bVerifyContentsIfUntrusted;

public:
    FORCEINLINE FSecurityImageRule() noexcept
        : Actor(nullptr)
        , Image()
        , ImageScope(ESecurityImageMatchScope::MatchNone)
        , ImageTrustSet(ESecurityImageTrustSet::TrustAll)
        , bVerifyContentsIfUntrusted(false)
    {
    }

    /**
     * @brief Checks whether this rule applies to an image load before trust evaluation.
     *
     * @param Process Process loading the image. A non-null Actor must match this instance.
     * @param ImagePath Path reported for the loaded image, compared case-insensitively.
     * @return True if both the actor and scope conditions match. A match alone does not
     *         determine whether the image is blocked.
     *
     * Path-based scopes require a nonempty rule path (Image). A null Actor selects
     * all processes for these scopes.
     * - MatchFileOnly requires an exact path match.
     * - MatchFileNameOnly matches the final path component including its extension.
     * - MatchDirectoryTree matches descendants at a backslash boundary, excluding Image itself.
     * - MatchAny compares the same rule text against the full path and the final file name.
     *   Either exact match is sufficient. Use MatchDirectoryTree to match descendants.
     * - MatchAll requires a specific Actor and an empty Image. It ignores ImagePath.
     * - MatchNone and unknown scopes never match.
     */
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
public:
    using FLock = TKrnlContainerLock<EContainerLockType::Wait>;

public:
    FORCEINLINE FSecurityImageRules(uint32 PoolTag, FSecurityImageRulesExecutionState& InExecutionStates) noexcept
        : Rules(PoolTag)
        , ExecutionStates(InExecutionStates)
    {
    }

    ~FSecurityImageRules() noexcept;
    FSecurityImageRules(const FSecurityImageRules&) = delete;
    FSecurityImageRules& operator=(const FSecurityImageRules&) = delete;

    FORCEINLINE const FSecurityImageRule& operator[](int32 Index) const noexcept
    {
        CORE_CHECK(Index < Rules.Num());
        return this->Rules[Index];
    }

public:
    // Register or update the policy for this actor, scope, and path.
    bool Register(FSecurityImageRule&& Rule) noexcept;
    bool Remove(PEPROCESS Actor, ESecurityImageMatchScope Scope, FStringView Image) noexcept;
    void RemoveForProcess(PEPROCESS Process) noexcept;

    // Visit enabled rules under the shared lock at IRQL <= APC_LEVEL.
    // Return true to stop. Do not re-enter or retain borrowed entries.
    template <typename Predicate>
    bool ForEach(Predicate&& Pred) const noexcept
    {
        FLock::FReadGuard Guard(Lock);
        for (int32 Index = 0; Index < Rules.Num(); ++Index)
        {
            const auto& Rule = Rules[Index];
            if (::Invoke(Pred, Rule, Index))
            {
                return true;
            }
        }
        return false;
    }

public:
    NODISCARD FORCEINLINE const FLock& GetLock() const noexcept
    {
        return this->Lock;
    }

private:
    int32 FindIndex(PEPROCESS Actor, ESecurityImageMatchScope Scope, FStringView Image) const noexcept;
    void RemoveAt(int32 Index) noexcept;
    void DeactivateState(const FSecurityImageRule& Rule) noexcept;

    TPageArray<FSecurityImageRule> Rules;
    FSecurityImageRulesExecutionState& ExecutionStates;
    uint64 LastRuleId = 0;
    mutable FLock Lock;
};
