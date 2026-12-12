#include "Agent/Private/PolicyInterpreter/RuleCondition.h"
#include "Agent/Private/PolicyInterpreter/RuleMapping.h"
#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace Argus::Rules
{
	namespace
	{
		using namespace Yaml;

		void AppendOp(FRule& Rule, EEventMatchOperation Op)
		{
			if (Rule.Instructions.size() >= Argus::DeviceControl::RuleMaxInstructions)
			{
				throw std::runtime_error("too many condition operations");
			}
			Argus::DeviceControl::FRegisterRuleExpTokenRecordRP Token{};
			Token.ExpTokenType = Argus::Policy::EEventMatchExpTokenType::Operator;
			Token.OperatorType = Op;
			Rule.Instructions.push_back(Token);
		}

		void AppendPredicate(FRule& Rule)
		{
			if (Rule.Instructions.size() >= Argus::DeviceControl::RuleMaxInstructions)
			{
				throw std::runtime_error("too many condition operations");
			}
			Argus::DeviceControl::FRegisterRuleExpTokenRecordRP Token{};
			Token.ExpTokenType = Argus::Policy::EEventMatchExpTokenType::Predicate;
			Token.PredicateType = Argus::Policy::EEventMatchExpPredicate::Bool;
			Rule.Instructions.push_back(Token);
		}

		void AddField(FRule& Rule, const std::string& RawField, const FNode& Values)
		{
			const size_t Pipe = RawField.find('|');
			const std::string Field = RawField.substr(0, Pipe);
			if (Field.empty())
			{
				throw std::runtime_error("empty field name");
			}
			const EEventFieldType FieldType = ResolveField(Field);
			EEventMatch Match = Argus::Policy::EEventMatch::Equals;

			bool bAll = false;
			EEventCaseSensitivity CaseSensitivity = EEventCaseSensitivity::IgnoreCase;
			if (Pipe != std::string::npos)
			{
				size_t Begin = Pipe + 1;
				while (Begin < RawField.size())
				{
					const size_t End = RawField.find('|', Begin);
					const std::string Modifier = Lower(RawField.substr(Begin, End - Begin));
					if (Modifier == "contains")
					{
						Match = Argus::Policy::EEventMatch::Contains;
					}
					else if (Modifier == "startswith")
					{
						Match = Argus::Policy::EEventMatch::StartsWith;
					}
					else if (Modifier == "endswith")
					{
						Match = Argus::Policy::EEventMatch::EndsWith;
					}
					else if (Modifier == "all")
					{
						bAll = true;
					}
					else if (Modifier == "cased")
					{
						CaseSensitivity = EEventCaseSensitivity::MatchCase;
					}
					else
					{
						throw std::runtime_error("unsupported field modifier: " + Modifier);
					}
					if (End == std::string::npos)
					{
						break;
					}
					Begin = End + 1;
				}
			}
			const auto AddValue = [&](const FNode& Item)
			{
				const std::string Value = Scalar(Item);
				if (Value.empty() || Value == "null" || Value == "~")
				{
					throw std::runtime_error("empty/null match value");
				}
				const EEventMatch EffectiveMatch =
				    Match == Argus::Policy::EEventMatch::Equals &&
				            (Value.find('*') != std::string::npos || Value.find('?') != std::string::npos)
				        ? Argus::Policy::EEventMatch::Glob
				        : Match;
				if (Match != Argus::Policy::EEventMatch::Equals &&
				    (Value.find('*') != std::string::npos || Value.find('?') != std::string::npos))
				{
					throw std::runtime_error("wildcards with field modifier are unsupported");
				}
				if (Rule.Predicates.size() >= Argus::DeviceControl::RuleMaxPredicates)
				{
					throw std::runtime_error("too many predicates");
				}
				AppendPredicate(Rule);
				Rule.Predicates.push_back({FieldType, Value, EffectiveMatch, CaseSensitivity});
			};
			if (Values.Kind == FNode::EKind::List)
			{
				if (Values.List.empty())
				{
					throw std::runtime_error("empty match list");
				}
				for (size_t I = 0; I < Values.List.size(); ++I)
				{
					AddValue(Values.List[I]);
					if (I)
					{
						AppendOp(Rule, bAll ? Argus::Policy::EEventMatchExpOperator::And
						                    : Argus::Policy::EEventMatchExpOperator::Or);
					}
				}
			}
			else
			{
				AddValue(Values);
			}
		}

		void AddSelector(FRule& Rule, const FNode& Node)
		{
			if (Node.Kind == FNode::EKind::List)
			{
				if (Node.List.empty())
				{
					throw std::runtime_error("empty selector list");
				}
				for (size_t I = 0; I < Node.List.size(); ++I)
				{
					AddSelector(Rule, Node.List[I]);
					if (I)
					{
						AppendOp(Rule, Argus::Policy::EEventMatchExpOperator::Or);
					}
				}
				return;
			}
			if (Node.Kind != FNode::EKind::Map || Node.Map.empty())
			{
				throw std::runtime_error("selector must be a nonempty mapping");
			}
			size_t Count = 0;
			for (const auto& Pair : Node.Map)
			{
				AddField(Rule, Pair.first, Pair.second);
				if (Count++)
				{
					AppendOp(Rule, Argus::Policy::EEventMatchExpOperator::And);
				}
			}
		}

		struct FConditionParser
		{
			FRule& Rule;
			const FNode& Detection;
			std::vector<std::string> Tokens;
			size_t At = 0;

			FConditionParser(FRule& InRule, const FNode& bInDetection, const std::string& Condition)
			    : Rule(InRule), Detection(bInDetection)
			{
				// The program can only read predicates from the current event.
				// Legacy aggregation syntax requires counters/history across events.
				if (Condition.find('|') != std::string::npos)
				{
					throw std::runtime_error("aggregation requires stateful matching");
				}
				for (size_t I = 0; I < Condition.size();)
				{
					if (std::isspace(static_cast<unsigned char>(Condition[I])))
					{
						++I;
						continue;
					}
					if (Condition[I] == '(' || Condition[I] == ')')
					{
						Tokens.emplace_back(1, Condition[I++]);
						continue;
					}
					const size_t Start = I;
					while (I < Condition.size() && !std::isspace(static_cast<unsigned char>(Condition[I])) &&
					       Condition[I] != '(' && Condition[I] != ')')
					{
						++I;
					}
					Tokens.push_back(Condition.substr(Start, I - Start));
				}
			}

			bool Eat(const char* Token)
			{
				if (At < Tokens.size() && Lower(Tokens[At]) == Token)
				{
					++At;
					return true;
				}
				return false;
			}

			void Selector(const std::string& Name)
			{
				const auto It = Detection.Map.find(Name);
				if (It == Detection.Map.end() || Name == "condition")
				{
					throw std::runtime_error("unknown selector: " + Name);
				}
				AddSelector(Rule, It->second);
			}

			void Primary()
			{
				if (Eat("("))
				{
					Or();
					if (!Eat(")"))
					{
						throw std::runtime_error("unclosed condition parenthesis");
					}
					return;
				}
				if (At >= Tokens.size())
				{
					throw std::runtime_error("incomplete condition");
				}
				const std::string Word = Tokens[At++];
				if (Lower(Word) == "1" || Lower(Word) == "all")
				{
					if (!Eat("of") || At >= Tokens.size())
					{
						throw std::runtime_error("invalid condition quantifier");
					}
					const std::string Pattern = Tokens[At++];
					std::vector<std::string> Names;
					for (const auto& Pair : Detection.Map)
					{
						if (Pair.first == "condition" || Pair.first == "timeframe")
						{
							continue;
						}
						if (Pattern == "them" ||
						    (Pattern.back() == '*' && Pair.first.rfind(Pattern.substr(0, Pattern.size() - 1), 0) == 0))
						{
							Names.push_back(Pair.first);
						}
					}
					if (Names.empty())
					{
						throw std::runtime_error("condition quantifier matches no selectors");
					}
					for (size_t I = 0; I < Names.size(); ++I)
					{
						Selector(Names[I]);
						if (I)
						{
							AppendOp(Rule, Lower(Word) == "all" ? Argus::Policy::EEventMatchExpOperator::And
							                                    : Argus::Policy::EEventMatchExpOperator::Or);
						}
					}
					return;
				}
				Selector(Word);
			}

			void Not()
			{
				if (Eat("not"))
				{
					Not();
					AppendOp(Rule, Argus::Policy::EEventMatchExpOperator::Not);
				}
				else
				{
					Primary();
				}
			}

			void And()
			{
				Not();
				while (Eat("and"))
				{
					Not();
					AppendOp(Rule, Argus::Policy::EEventMatchExpOperator::And);
				}
			}

			void Or()
			{
				And();
				while (Eat("or"))
				{
					And();
					AppendOp(Rule, Argus::Policy::EEventMatchExpOperator::Or);
				}
			}

			void Parse()
			{
				Or();
				if (At != Tokens.size())
				{
					throw std::runtime_error("unsupported condition syntax");
				}
			}
		};

	}

	void ParseCondition(FRule& Rule, const Yaml::FNode& Detection)
	{
		FConditionParser(Rule, Detection, Yaml::Scalar(Yaml::Required(Detection, "condition"))).Parse();
	}
}
