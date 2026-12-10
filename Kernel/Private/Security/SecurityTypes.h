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