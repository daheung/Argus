#pragma once

#include "Agent/Private/PolicyInterpreter/Rules.h"
#include "Agent/Private/PolicyInterpreter/RuleYaml.h"

namespace Argus::Rules
{
	void ParseCondition(FRule& Rule, const Yaml::FNode& Detection);
}
