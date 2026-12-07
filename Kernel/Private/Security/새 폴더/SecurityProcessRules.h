#pragma once

#include "Core/Public/Policy/PolicyTypes.h"
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlArray.h"
#include "Kernel/Public/Containers/KrnlContainerLock.h"

enum class EActorType : uint8 
{ 
    Any, 
    Process 
};

enum class ETargetType : uint8 
{ 
    Any, 
    Process 
};

struct FSecurityProcessRule
{
public:
    EActorType ActorType;
    ETargetType TargetType;
    PEPROCESS Actor;
    PEPROCESS Target;
    Argus::Policy::EProcessPolicyFlags Flags;

public:
    FSecurityProcessRule() noexcept
        : ActorType(EActorType::Any)
        , TargetType(ETargetType::Any)
        , Actor(nullptr)
        , Target(nullptr)
        , Flags(Argus::Policy::EProcessPolicyFlags::None)
    {
    }

public:
    bool AppliesToActor() const noexcept;

    FORCEINLINE bool Matches(PEPROCESS RequestActor, PEPROCESS RequestTarget) const noexcept
    {
        return (ActorType == EActorType::Any || Actor == RequestActor) &&
            (TargetType == ETargetType::Any || Target == RequestTarget);
    }
};

class FSecurityProcessRules
{
    using FLock = TKrnlContainerLock<EContainerLockType::Wait>;

public:
    FORCEINLINE explicit FSecurityProcessRules(uint32 PoolTag) noexcept 
        : Entries(PoolTag)
    {
    }

    ~FSecurityProcessRules() noexcept;

public:
    // A null endpoint denotes Any; at least one endpoint must be concrete.
    bool Register(PEPROCESS Actor, PEPROCESS Target, Argus::Policy::EProcessPolicyFlags Flags, bool& AlreadyRegistered) noexcept;

    /**
     * @brief Visit registered process rules in array order under the shared rules lock.
     * @param Pred Called with a borrowed const FSecurityProcessRule&. Return false to continue or true to stop.
     * @return True if Pred stopped traversal. Returns false after visiting all rules or when the store is empty.
     * @pre Call at IRQL <= APC_LEVEL.
     * @note Pred must not re-enter this store or retain references to its entries.
     */
    template <typename Predicate>
    FORCEINLINE bool ForEach(Predicate&& Pred) const noexcept
    {
        FLock::FReadGuard Guard(Lock);
        uint32 Index = Entries.FindIndexByPredicate(Pred);
        return Index != INDEX_NONE;
    }

    void Remove(PEPROCESS Process) noexcept;

private:
    TPageArray<FSecurityProcessRule> Entries;
    mutable FLock Lock;
};
