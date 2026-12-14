#pragma once

#include "Agent/Public/Misc/Defines.h"

namespace Argus::Agent
{
	int RunAgent(HANDLE StopEvent, const std::wstring* RulePath = nullptr);
}
