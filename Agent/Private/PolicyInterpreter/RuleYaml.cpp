#include "Agent/Private/PolicyInterpreter/RuleYaml.h"
#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <utility>

namespace Argus::Rules::Yaml
{
	std::string Trim(const std::string& Text)
	{
		const auto First = Text.find_first_not_of(" \t\r\n");
		if (First == std::string::npos)
		{
			return {};
		}
		return Text.substr(First, Text.find_last_not_of(" \t\r\n") - First + 1);
	}

	std::string Lower(std::string Text)
	{
		std::transform(Text.begin(), Text.end(), Text.begin(),
		               [](unsigned char C)
		               {
			               return static_cast<char>(std::tolower(C));
		               });
		return Text;
	}

	std::string Unquote(const std::string& Raw)
	{
		const std::string Text = Trim(Raw);
		if (Text.size() < 2 || (Text.front() != '\'' && Text.front() != '"'))
		{
			return Text;
		}
		if (Text.back() != Text.front())
		{
			throw std::runtime_error("unclosed quoted scalar");
		}
		std::string Out;
		for (size_t I = 1; I + 1 < Text.size(); ++I)
		{
			const char C = Text[I];
			if (Text.front() == '\'' && C == '\'' && I + 2 < Text.size() && Text[I + 1] == '\'')
			{
				Out += '\'';
				++I;
			}
			else if (Text.front() == '"' && C == '\\' && I + 2 < Text.size())
			{
				const char Next = Text[++I];
				switch (Next)
				{
				case 'n':
					Out += '\n';
					break;
				case 'r':
					Out += '\r';
					break;
				case 't':
					Out += '\t';
					break;
				case '"':
					Out += '"';
					break;
				case '\\':
					Out += '\\';
					break;
				default:
					throw std::runtime_error("unsupported YAML escape");
				}
			}
			else
			{
				Out += C;
			}
		}
		return Out;
	}

	std::string RemoveComment(const std::string& Text)
	{
		char Quote = 0;
		for (size_t I = 0; I < Text.size(); ++I)
		{
			if (Quote == '\'' && Text[I] == '\'' && I + 1 < Text.size() && Text[I + 1] == '\'')
			{
				++I;
				continue;
			}
			if (Text[I] == '\\' && Quote == '"' && I + 1 < Text.size())
			{
				++I;
				continue;
			}
			if (Text[I] == Quote && Quote != 0)
			{
				Quote = 0;
			}
			else if (Quote == 0 && (Text[I] == '\'' || Text[I] == '"'))
			{
				Quote = Text[I];
			}
			else if (Quote == 0 && Text[I] == '#' && (I == 0 || std::isspace(static_cast<unsigned char>(Text[I - 1]))))
			{
				return Trim(Text.substr(0, I));
			}
		}
		return Trim(Text);
	}

	size_t MappingColon(const std::string& Text)
	{
		char Quote = 0;
		for (size_t I = 0; I < Text.size(); ++I)
		{
			if (Text[I] == '\\' && Quote == '"' && I + 1 < Text.size())
			{
				++I;
				continue;
			}
			if (Text[I] == Quote && Quote != 0)
			{
				Quote = 0;
			}
			else if (Quote == 0 && (Text[I] == '\'' || Text[I] == '"'))
			{
				Quote = Text[I];
			}
			else if (Quote == 0 && Text[I] == ':' && (I + 1 == Text.size() || Text[I + 1] == ' '))
			{
				return I;
			}
		}
		return std::string::npos;
	}

	FNode ParseScalar(const std::string& Text)
	{
		FNode Node;
		const std::string Value = Trim(Text);
		if (Value.empty() || Value == "|" || Value == ">" || Value[0] == '&' || Value[0] == '*' || Value[0] == '!')
		{
			throw std::runtime_error("unsupported or empty YAML value");
		}
		if (Value.front() == '[' && Value.back() == ']')
		{
			Node.Kind = FNode::EKind::List;
			const std::string Items = Value.substr(1, Value.size() - 2);
			char Quote = 0;
			size_t Start = 0;
			for (size_t I = 0; I <= Items.size(); ++I)
			{
				if (I < Items.size() && Items[I] == '\\' && Quote == '"' && I + 1 < Items.size())
				{
					++I;
					continue;
				}
				if (I < Items.size() && Items[I] == Quote && Quote != 0)
				{
					Quote = 0;
				}
				else if (I < Items.size() && Quote == 0 && (Items[I] == '\'' || Items[I] == '"'))
				{
					Quote = Items[I];
				}
				else if (I == Items.size() || (Quote == 0 && Items[I] == ','))
				{
					const std::string Item = Trim(Items.substr(Start, I - Start));
					if (!Item.empty())
					{
						Node.List.push_back(ParseScalar(Item));
					}
					Start = I + 1;
				}
			}
			if (Quote != 0)
			{
				throw std::runtime_error("unclosed flow sequence");
			}
			return Node;
		}
		if (Value.front() == '{' || Value.front() == '[')
		{
			throw std::runtime_error("unsupported flow YAML value");
		}
		Node.Scalar = Unquote(Value);
		return Node;
	}

	FNode ParseBlock(const std::vector<FLine>& Lines, size_t& Index, size_t Indent)
	{
		if (Index >= Lines.size() || Lines[Index].Indent != Indent)
		{
			throw std::runtime_error("invalid YAML indentation");
		}
		FNode Node;
		const bool bIsList = Lines[Index].Text.rfind("- ", 0) == 0;
		Node.Kind = bIsList ? FNode::EKind::List : FNode::EKind::Map;
		while (Index < Lines.size() && Lines[Index].Indent == Indent)
		{
			const FLine& Line = Lines[Index];
			if (bIsList)
			{
				if (Line.Text.rfind("- ", 0) != 0)
				{
					throw std::runtime_error("mixed YAML mapping and sequence");
				}
				const std::string Item = Trim(Line.Text.substr(2));
				++Index;
				if (Item.empty())
				{
					if (Index >= Lines.size() || Lines[Index].Indent <= Indent)
					{
						throw std::runtime_error("empty YAML sequence item");
					}
					Node.List.push_back(ParseBlock(Lines, Index, Lines[Index].Indent));
				}
				else if (MappingColon(Item) != std::string::npos)
				{
					// Sequence of selector mappings: - Field: value, followed by peer fields.
					std::vector<FLine> Nested{{Indent + 2, Item, Line.Number}};
					while (Index < Lines.size() && Lines[Index].Indent > Indent)
					{
						Nested.push_back(Lines[Index++]);
					}
					size_t NestedIndex = 0;
					FNode Child = ParseBlock(Nested, NestedIndex, Indent + 2);
					if (NestedIndex != Nested.size())
					{
						throw std::runtime_error("invalid YAML list mapping");
					}
					Node.List.push_back(std::move(Child));
				}
				else
				{
					if (Index < Lines.size() && Lines[Index].Indent > Indent)
					{
						throw std::runtime_error("scalar has nested YAML value at line " + std::to_string(Line.Number));
					}
					Node.List.push_back(ParseScalar(Item));
				}
			}
			else
			{
				const size_t Colon = MappingColon(Line.Text);
				if (Colon == std::string::npos)
				{
					throw std::runtime_error("invalid YAML mapping");
				}
				const std::string Key = Unquote(Line.Text.substr(0, Colon));
				if (Key.empty() || Node.Map.count(Key))
				{
					throw std::runtime_error("empty or duplicate YAML key");
				}
				const std::string Value = Trim(Line.Text.substr(Colon + 1));
				++Index;
				if (Value.empty())
				{
					if (Index >= Lines.size() || Lines[Index].Indent <= Indent)
					{
						throw std::runtime_error("empty YAML mapping value");
					}
					Node.Map.emplace(Key, ParseBlock(Lines, Index, Lines[Index].Indent));
				}
				else
				{
					if (Index < Lines.size() && Lines[Index].Indent > Indent)
					{
						throw std::runtime_error("scalar has nested YAML value at line " + std::to_string(Line.Number));
					}
					Node.Map.emplace(Key, ParseScalar(Value));
				}
			}
		}
		return Node;
	}

	const FNode& Required(const FNode& Node, const char* Key)
	{
		if (Node.Kind != FNode::EKind::Map)
		{
			throw std::runtime_error("expected YAML mapping");
		}
		const auto It = Node.Map.find(Key);
		if (It == Node.Map.end())
		{
			throw std::runtime_error(std::string("missing ") + Key);
		}
		return It->second;
	}

	std::string Scalar(const FNode& Node)
	{
		if (Node.Kind != FNode::EKind::Scalar)
		{
			throw std::runtime_error("expected scalar value");
		}
		return Node.Scalar;
	}
}
