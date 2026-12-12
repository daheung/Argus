#pragma once

#include <map>
#include <string>
#include <vector>

namespace Argus::Rules::Yaml
{
	struct FLine
	{
		size_t Indent;
		std::string Text;
		size_t Number;
	};

	struct FNode
	{
		std::string Scalar;
		std::map<std::string, FNode> Map;
		std::vector<FNode> List;
		enum class EKind
		{
			Scalar,
			Map,
			List
		};

		EKind Kind = EKind::Scalar;
	};

	std::string Trim(const std::string& Text);
	std::string Lower(std::string Text);
	std::string Unquote(const std::string& Raw);
	std::string RemoveComment(const std::string& Text);
	size_t MappingColon(const std::string& Text);
	FNode ParseBlock(const std::vector<FLine>& Lines, size_t& Index, size_t Indent);
	const FNode& Required(const FNode& Node, const char* Key);
	std::string Scalar(const FNode& Node);
}
