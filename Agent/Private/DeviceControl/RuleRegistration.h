#pragma once

#include <Windows.h>
#include <string>

namespace Argus::Agent
{
	std::wstring DefaultRulePath();
	bool LoadAndRegisterRules(HANDLE Device, const std::wstring& Path, bool bExplicit);
}
