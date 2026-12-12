#include "Agent/Private/PolicyInterpreter/Rules.h"
#include <cstring>
#include <stdexcept>

namespace Argus::Rules
{
namespace
{
	void WriteBytes(std::vector<uint8_t>& Bytes, const void* Data, size_t Length)
	{
		if (Length == 0) return;
		if (Length > Argus::DeviceControl::RuleMaxRequestBytes - Bytes.size())
			throw std::runtime_error("serialized rule exceeds 64 KiB");
		const auto* Ptr = static_cast<const uint8_t*>(Data);
		Bytes.insert(Bytes.end(), Ptr, Ptr + Length);
	}

	Argus::DeviceControl::FStringDescriptor WriteString(std::vector<uint8_t>& Bytes, const std::string& String)
	{
		if (String.find('\0') != std::string::npos) throw std::runtime_error("embedded null in rule string");
		if (String.empty()) return {};
		const auto Offset = static_cast<uint64>(Bytes.size());
		WriteBytes(Bytes, String.data(), String.size());
		return { Offset, static_cast<uint64>(String.size()) };
	}

	void ValidateRule(const FRule& Rule)
	{
		using namespace Argus::DeviceControl;
		if (!Argus::Policy::IsEventKind(Rule.EventType)) throw std::runtime_error("invalid event kind");
		if (Rule.EventType == EEventType::WindowsEventLog) throw std::runtime_error("Windows Event Log rules are unsupported");
		if (Rule.Id.empty() || Rule.Title.empty()) throw std::runtime_error("missing rule id or title");
		if (Rule.Predicates.empty() || Rule.Predicates.size() > RuleMaxPredicates) throw std::runtime_error("invalid predicate count");
		if (Rule.Instructions.empty() || Rule.Instructions.size() > RuleMaxInstructions) throw std::runtime_error("invalid instruction count");
		for (const auto& Predicate : Rule.Predicates)
		{
			if (!Argus::Policy::IsEventFieldType(Predicate.FieldType)) throw std::runtime_error("invalid field id");
			if (static_cast<uint8>(Predicate.Match) > static_cast<uint8>(Argus::Policy::EEventMatch::Glob)) throw std::runtime_error("invalid match operator");
			if (Predicate.CaseSensitivity != EEventCaseSensitivity::IgnoreCase &&
				Predicate.CaseSensitivity != EEventCaseSensitivity::MatchCase) throw std::runtime_error("invalid case sensitivity");
			if (Predicate.Value.empty()) throw std::runtime_error("empty match value");
		}
		uint32_t Depth = 0;
		size_t NextPredicate = 0;
		for (const auto& Token : Rule.Instructions)
		{
			switch (Token.ExpTokenType)
			{
			case Argus::Policy::EEventMatchExpTokenType::Predicate:
				if (Token.PredicateType != Argus::Policy::EEventMatchExpPredicate::Bool)
					throw std::runtime_error("invalid predicate token");
				if (NextPredicate >= Rule.Predicates.size()) throw std::runtime_error("too many predicate operations");
				++NextPredicate;
				++Depth;
				break;
			case Argus::Policy::EEventMatchExpTokenType::Operator:
				switch (Token.OperatorType)
				{
				case Argus::Policy::EEventMatchExpOperator::And:
				case Argus::Policy::EEventMatchExpOperator::Or:
					if (Depth < 2) throw std::runtime_error("invalid binary instruction");
					--Depth;
					break;
				case Argus::Policy::EEventMatchExpOperator::Not:
					if (Depth < 1) throw std::runtime_error("invalid unary instruction");
					break;
				default: throw std::runtime_error("invalid instruction operator");
				}
				break;
			default: throw std::runtime_error("invalid expression token type");
			}
		}
		if (Depth != 1) throw std::runtime_error("invalid final stack depth");
		if (NextPredicate != Rule.Predicates.size()) throw std::runtime_error("unreferenced predicates");
	}
}

std::vector<uint8_t> SerializeRule(const FRule& Rule)
{
	using namespace Argus::DeviceControl;
	ValidateRule(Rule);
	const auto AlignBytes = [](uint64 Bytes, uint32 Alignment) noexcept -> uint64
	{
		return (Bytes + Alignment - 1u) / Alignment * Alignment;
	};
	FRegisterRuleHeaderRP Header{};
	Header.Version = FRegisterRuleHeaderRP::HeaderVersion;
	Header.HeaderBytes = sizeof(Header);
	Header.RecordRuleCount = 1;
	Header.RecordOperationCount = static_cast<uint32>(Rule.Instructions.size());
	const uint64 RecordOffset = AlignBytes(Header.HeaderBytes, FRegisterRuleRecordRP::RecordAlignment);
	const uint64 RecordStride = AlignBytes(sizeof(FRegisterRuleRecordRP), FRegisterRuleRecordRP::RecordAlignment);
	const uint64 OperationOffset = AlignBytes(RecordOffset + Header.RecordRuleCount * RecordStride,
		FRegisterRuleExpTokenRecordRP::RecordAlignment);
	const uint64 OperationStride = AlignBytes(sizeof(FRegisterRuleExpTokenRecordRP),
		FRegisterRuleExpTokenRecordRP::RecordAlignment);
	FRegisterRuleRecordRP Record{};
	Record.EventType = Rule.EventType;
	Record.PredicateOffset = AlignBytes(OperationOffset + Header.RecordOperationCount * OperationStride,
		static_cast<uint32>(alignof(FRulePredicateRP)));
	Record.PredicateCount = static_cast<uint64>(Rule.Predicates.size());
	const uint64 TablesEnd = Record.PredicateOffset + Record.PredicateCount * sizeof(FRulePredicateRP);
	if (TablesEnd > RuleMaxRequestBytes) throw std::runtime_error("serialized rule exceeds 64 KiB");
	std::vector<uint8_t> Bytes(static_cast<size_t>(TablesEnd), 0);
	Record.RuleId = WriteString(Bytes, Rule.Id);
	Record.RuleIdStatus = EStringStatus::Captured;
	for (size_t Index = 0; Index < Rule.Predicates.size(); ++Index)
	{
		const auto& Predicate = Rule.Predicates[Index];
		FRulePredicateRP Wire{};
		Wire.FieldType = Predicate.FieldType;
		Wire.Value = WriteString(Bytes, Predicate.Value);
		Wire.ValueStatus = EStringStatus::Captured;
		Wire.Match = Predicate.Match;
		Wire.CaseSensitivity = Predicate.CaseSensitivity;
		const size_t Offset = static_cast<size_t>(Record.PredicateOffset) + Index * sizeof(Wire);
		std::memcpy(Bytes.data() + Offset + offsetof(FRulePredicateRP, FieldType), &Wire.FieldType, sizeof(Wire.FieldType));
		std::memcpy(Bytes.data() + Offset + offsetof(FRulePredicateRP, Match), &Wire.Match, sizeof(Wire.Match));
		std::memcpy(Bytes.data() + Offset + offsetof(FRulePredicateRP, CaseSensitivity), &Wire.CaseSensitivity, sizeof(Wire.CaseSensitivity));
		std::memcpy(Bytes.data() + Offset + offsetof(FRulePredicateRP, ValueStatus), &Wire.ValueStatus, sizeof(Wire.ValueStatus));
		std::memcpy(Bytes.data() + Offset + offsetof(FRulePredicateRP, Value), &Wire.Value, sizeof(Wire.Value));
	}
	for (size_t Index = 0; Index < Rule.Instructions.size(); ++Index)
	{
		const FRegisterRuleExpTokenRecordRP& Wire = Rule.Instructions[Index];
		const size_t Offset = static_cast<size_t>(OperationOffset + Index * OperationStride);
		std::memcpy(Bytes.data() + Offset, &Wire, sizeof(Wire));
	}
	if (Bytes.size() > RuleMaxRequestBytes) throw std::runtime_error("serialized rule exceeds 64 KiB");
	Header.TotalBytes = static_cast<uint32>(Bytes.size());
	// Copy only members: compiler padding has no data and stays zero in Bytes.
	const auto WriteMember = [&Bytes](size_t Offset, const auto& Value)
	{
		std::memcpy(Bytes.data() + Offset, &Value, sizeof(Value));
	};
	WriteMember(offsetof(FRegisterRuleHeaderRP, Version), Header.Version);
	WriteMember(offsetof(FRegisterRuleHeaderRP, HeaderBytes), Header.HeaderBytes);
	WriteMember(offsetof(FRegisterRuleHeaderRP, TotalBytes), Header.TotalBytes);
	WriteMember(offsetof(FRegisterRuleHeaderRP, RecordRuleCount), Header.RecordRuleCount);
	WriteMember(offsetof(FRegisterRuleHeaderRP, RecordOperationCount), Header.RecordOperationCount);
	WriteMember(RecordOffset + offsetof(FRegisterRuleRecordRP, RuleIdStatus), Record.RuleIdStatus);
	WriteMember(RecordOffset + offsetof(FRegisterRuleRecordRP, RuleId), Record.RuleId);
	WriteMember(RecordOffset + offsetof(FRegisterRuleRecordRP, EventType), Record.EventType);
	WriteMember(RecordOffset + offsetof(FRegisterRuleRecordRP, PredicateOffset), Record.PredicateOffset);
	WriteMember(RecordOffset + offsetof(FRegisterRuleRecordRP, PredicateCount), Record.PredicateCount);
	return Bytes;
}
}
