#include "Agent/Private/PolicyInterpreter/Rules.h"
#include "Agent/Private/PolicyInterpreter/RuleMapping.h"
#include "Agent/Private/PolicyInterpreter/RuleYaml.h"
#include "Agent/Private/PolicyInterpreter/RuleCondition.h"
#include <cctype>
#include <set>
#include <stdexcept>
#include <utility>

namespace Argus::Rules
{
	namespace
	{
		using namespace Yaml;

		FRule ConvertDocument(const std::vector<std::string>& Document)
		{
			FRule Rule;
			std::vector<FLine> DetectionLines;
			bool bInDetection = false;
			for (size_t I = 0; I < Document.size(); ++I)
			{
				const std::string& Raw = Document[I];
				if (Raw.find('\t') != std::string::npos)
				{
					throw std::runtime_error("YAML tabs are unsupported");
				}
				const size_t Indent = Raw.find_first_not_of(' ');
				if (Indent == std::string::npos || Raw[Indent] == '#')
				{
					continue;
				}
				const std::string Text = RemoveComment(Raw.substr(Indent));
				if (Text.empty())
				{
					continue;
				}
				if (Indent == 0)
				{
					bInDetection = Text == "detection:";
					if (!bInDetection)
					{
						const size_t Colon = MappingColon(Text);
						if (Colon == std::string::npos)
						{
							continue;
						}
						const std::string Key = Unquote(Trim(Text.substr(0, Colon)));
						const std::string Value = Text.substr(Colon + 1);
						// Check before conversion even when detection is present: ignoring
						// these keys would turn a dependent rule into an independent one.
						if (Key == "correlation")
						{
							throw std::runtime_error(
							    "correlation requires stateful matching; only single-event rules are supported");
						}
						if (Key == "action")
						{
							throw std::runtime_error("rule collection actions are unsupported; each document must be a "
							                         "standalone single-event rule");
						}
						if (Key == "id")
						{
							Rule.Id = Unquote(Value);
						}
						else if (Key == "title")
						{
							Rule.Title = Unquote(Value);
						}
						else if (Key == "status" && (Unquote(Value) == "deprecated" || Unquote(Value) == "unsupported"))
						{
							throw std::runtime_error("inactive rule");
						}
					}
				}
				else if (bInDetection)
				{
					DetectionLines.push_back({Indent, Text, I + 1});
				}
			}
			if (Rule.Id.empty() || Rule.Title.empty() || DetectionLines.empty())
			{
				throw std::runtime_error("missing id, title or detection");
			}
			size_t Index = 0;
			FNode Detection = ParseBlock(DetectionLines, Index, DetectionLines[0].Indent);
			if (Index != DetectionLines.size())
			{
				throw std::runtime_error("invalid detection indentation");
			}
			if (Detection.Map.count("timeframe"))
			{
				throw std::runtime_error("timeframe requires stateful matching");
			}
			ParseCondition(Rule, Detection);
			// The logsource is parsed independently so its fields cannot be treated as detection predicates.
			std::vector<FLine> LogsourceLines;
			bool bInLogsource = false;
			size_t LogsourceIndent = 0;
			for (size_t I = 0; I < Document.size(); ++I)
			{
				const std::string& Raw = Document[I];
				const size_t Indent = Raw.find_first_not_of(' ');
				if (Indent == std::string::npos || Raw[Indent] == '#')
				{
					continue;
				}
				const std::string Text = RemoveComment(Raw.substr(Indent));
				if (Text.empty())
				{
					continue;
				}
				if (Indent == 0)
				{
					bInLogsource = Text == "logsource:";
					LogsourceIndent = 0;
					continue;
				}
				if (bInLogsource)
				{
					if (LogsourceIndent == 0)
					{
						LogsourceIndent = Indent;
					}
					if (Indent == LogsourceIndent &&
					    (Text.rfind("product:", 0) == 0 || Text.rfind("category:", 0) == 0 ||
					     Text.rfind("service:", 0) == 0))
					{
						LogsourceLines.push_back({Indent, Text, I + 1});
					}
				}
			}
			if (LogsourceLines.empty())
			{
				throw std::runtime_error("missing logsource");
			}
			Index = 0;
			const FNode Logsource = ParseBlock(LogsourceLines, Index, LogsourceLines[0].Indent);
			if (Index != LogsourceLines.size())
			{
				throw std::runtime_error("invalid logsource indentation");
			}
			const std::string Product = Scalar(Required(Logsource, "product"));
			if (Logsource.Map.count("service"))
			{
				throw std::runtime_error("kernel callback rules do not support logsource.service");
			}
			const std::string Category = Lower(Scalar(Required(Logsource, "category")));
			if (Lower(Product) != "windows")
			{
				throw std::runtime_error("non-Windows logsource");
			}
			Rule.EventType = ResolveEventType(Category);
			return Rule;
		}

	}
	FLoadResult LoadRules(const std::string& Utf8Yaml)
	{
		FLoadResult Result;
		std::vector<std::string> Document;
		std::set<std::string> Ids;
		bool bCollectionActionSeen = false;
		const auto Finish = [&]()
		{
			if (Document.empty())
			{
				return;
			}
			bool bHasContent = false;
			for (const auto& Line : Document)
			{
				const std::string Clean = Trim(Line);
				if (!Clean.empty() && Clean[0] != '#')
				{
					bHasContent = true;
					break;
				}
			}
			if (!bHasContent)
			{
				Document.clear();
				return;
			}
			++Result.Documents;
			try
			{
				for (const auto& Line : Document)
				{
					if (Line.empty() || std::isspace(static_cast<unsigned char>(Line[0])))
					{
						continue;
					}
					const std::string Text = RemoveComment(Line);
					const size_t Colon = MappingColon(Text);
					if (Colon != std::string::npos && Unquote(Trim(Text.substr(0, Colon))) == "action")
					{
						bCollectionActionSeen = true;
					}
				}
				// Later documents may inherit defaults from a global directive. They
				// cannot be treated as independent even if they look self-contained.
				if (bCollectionActionSeen)
				{
					throw std::runtime_error("rule collection actions are unsupported; dependent documents are not "
					                         "standalone single-event rules");
				}
				FRule Rule = ConvertDocument(Document);
				// Validate wire limits as part of loading, so validation and sending agree.
				SerializeRule(Rule);
				if (!Ids.insert(Rule.Id).second)
				{
					throw std::runtime_error("duplicate rule id");
				}
				Result.Rules.push_back(std::move(Rule));
			}
			catch (const std::exception& Ex)
			{
				Result.Rejected.push_back("document " + std::to_string(Result.Documents) + ": " + Ex.what());
			}
			Document.clear();
		};
		size_t Start = 0;
		while (Start < Utf8Yaml.size())
		{
			const size_t End = Utf8Yaml.find('\n', Start);
			std::string Line = Utf8Yaml.substr(Start, End == std::string::npos ? End : End - Start);
			if (!Line.empty() && Line.back() == '\r')
			{
				Line.pop_back();
			}
			if (Line == "---" || Line == "...")
			{
				Finish();
			}
			else
			{
				Document.push_back(std::move(Line));
			}
			if (End == std::string::npos)
			{
				break;
			}
			Start = End + 1;
		}
		Finish();
		return Result;
	}
}
