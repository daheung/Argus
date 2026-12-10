#pragma once

#include "Kernel/Public/Misc/KernelTypes.h"
#include "Kernel/Public/Misc/KernelDefines.h"

struct FSecurityExecutionResult
{
	uint32 DetectionRuleIndex = static_cast<uint32>(INDEX_NONE);
	bool HasActorRule = false;
	bool BlockCreation = false;
	bool ReduceActorRights = false;
	bool ReduceTargetRights = false;
	bool HasImageRule = false;
	bool NeedsImageContentVerification = false;
};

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
