#pragma once

#include "Agent/Private/PolicyInterpreter/Rules.h"

namespace Argus::Rules
{
	EEventFieldType ResolveField(const std::string& Name);
	EEventType ResolveEventType(const std::string& Category);
}
