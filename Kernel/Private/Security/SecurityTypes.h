#pragma once

#include "Kernel/Public/Misc/KernelTypes.h"
#include "Kernel/Public/Misc/KernelDefines.h"

enum class EActorType : uint8
{
    Any,
    Process
};

enum class ETargetType : uint8
{
    Any,
    Process,
    Image,
};

enum class ESecurityExecutionStatus : uint8
{
    /** Processing finished without blocking the operation or reducing access. */
    Completed,

    /** Process creation was denied or an image mapping was removed. */
    Blocked,
    
    /** One or more requested handle access rights were removed. */
    AccessReduced,
    
    /** Protection work was queued. Its final outcome is pending. */
    Deferred,
    
    /** Invalid input or an operation error prevented processing. */
    FailedInvalidParameter,

    FailedInsufficientResources,

    FailedUnknown,
};