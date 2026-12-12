#pragma once

#include <Windows.h>
#include <string>

namespace Argus::Agent
{
	int RunAgent(HANDLE StopEvent, const std::wstring* RulePath = nullptr);
}
