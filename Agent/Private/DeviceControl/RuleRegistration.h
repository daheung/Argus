#pragma once

#include "Agent/Public/Misc/Defines.h"

namespace Argus::Agent
{
	std::wstring DefaultRulePath();
	bool LoadAndRegisterRules(HANDLE Device, const std::wstring& Path, bool bExplicit);
}
