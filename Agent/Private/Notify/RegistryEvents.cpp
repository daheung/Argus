#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/Notify/RegistryEvents.h"
#include "Agent/Private/Logging/AgentLog.h"

namespace Argus::Agent
{
	const char* RegistryOperationName(Argus::Notify::ERegistryOperationType Type) noexcept
	{
		using TypeEnum = Argus::Notify::ERegistryOperationType;
		switch (Type)
		{
		case TypeEnum::CreateKey: return "create_key";
		case TypeEnum::OpenKey: return "open_key";
		case TypeEnum::DeleteKey: return "delete_key";
		case TypeEnum::RenameKey: return "rename_key";
		case TypeEnum::SetValue: return "set_value";
		case TypeEnum::DeleteValue: return "delete_value";
		case TypeEnum::QueryKey: return "query_key";
		case TypeEnum::QueryValue: return "query_value";
		case TypeEnum::QueryMultipleValues: return "query_multiple_values";
		case TypeEnum::EnumerateKey: return "enumerate_key";
		case TypeEnum::EnumerateValue: return "enumerate_value";
		case TypeEnum::SetKeyInformation: return "set_key_information";
		case TypeEnum::QueryKeySecurity: return "query_key_security";
		case TypeEnum::SetKeySecurity: return "set_key_security";
		case TypeEnum::FlushKey: return "flush_key";
		case TypeEnum::LoadKey: return "load_key";
		case TypeEnum::UnloadKey: return "unload_key";
		case TypeEnum::RestoreKey: return "restore_key";
		case TypeEnum::SaveKey: return "save_key";
		case TypeEnum::ReplaceKey: return "replace_key";
		case TypeEnum::CloseKey: return "close_key";
		case TypeEnum::QueryKeyName: return "query_key_name";
		case TypeEnum::SaveMergedKey: return "save_merged_key";
		default: return "unknown";
		}
	}

	const char* RegistryPhaseName(Argus::Notify::ERegistryNotifyPhase Phase) noexcept
	{
		switch (Phase)
		{
		case Argus::Notify::ERegistryNotifyPhase::Pre: return "pre";
		case Argus::Notify::ERegistryNotifyPhase::Post: return "post";
		default: return "unknown";
		}
	}

	const char* RegistryDecisionName(Argus::Notify::ERegistryDecision Decision) noexcept
	{
		switch (Decision)
		{
		case Argus::Notify::ERegistryDecision::Allowed: return "allowed";
		case Argus::Notify::ERegistryDecision::Blocked: return "blocked";
		default: return "unknown";
		}
	}

	const char* RegistryNameStatusName(Argus::Notify::ERegistryNameStatus Status) noexcept
	{
		switch (Status)
		{
		case Argus::Notify::ERegistryNameStatus::Captured: return "captured";
		case Argus::Notify::ERegistryNameStatus::Unavailable: return "unavailable";
		case Argus::Notify::ERegistryNameStatus::AllocationFailed: return "allocation_failed";
		case Argus::Notify::ERegistryNameStatus::NotApplicable: return "not_applicable";
		default: return "unknown";
		}
	}

	std::string RegistryRequesterRoles(Argus::Notify::ERegistryRequesterRole Roles)
	{
		const uint8 Bits = static_cast<uint8>(Roles);
		std::string Result;
		const auto Append = [&Result](const char* Name)
		{
			if (!Result.empty())
			{
				Result += '|';
			}
			Result += Name;
		};
		if ((Bits & static_cast<uint8>(Argus::Notify::ERegistryRequesterRole::Agent)) != 0) Append("agent");
		if ((Bits & static_cast<uint8>(Argus::Notify::ERegistryRequesterRole::Protected)) != 0) Append("protected");
		if ((Bits & static_cast<uint8>(Argus::Notify::ERegistryRequesterRole::Isolated)) != 0) Append("isolated");
		return Result.empty() ? "none" : Result;
	}

	std::string FormatRegistryName(const uint8* Buffer, uint64 Offset, uint64 ByteCount,
		Argus::Notify::ERegistryNameStatus Status)
	{
		if (Status != Argus::Notify::ERegistryNameStatus::Captured)
		{
			return std::string("<") + RegistryNameStatusName(Status) + ">";
		}
		if (ByteCount == 0)
		{
			return {};
		}

		const size_t CharCount = static_cast<size_t>(ByteCount / sizeof(WCHAR));
		std::wstring Wide(CharCount, L'\0');
		std::memcpy(Wide.data(), Buffer + static_cast<size_t>(Offset), static_cast<size_t>(ByteCount));
		const int WideLength = static_cast<int>(CharCount);
		const int Utf8Bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
			Wide.data(), WideLength, nullptr, 0, nullptr, nullptr);
		if (Utf8Bytes <= 0)
		{
			return "<invalid-utf16>";
		}
		std::string Utf8(static_cast<size_t>(Utf8Bytes), '\0');
		if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
			Wide.data(), WideLength, Utf8.data(), Utf8Bytes, nullptr, nullptr) != Utf8Bytes)
		{
			return "<invalid-utf16>";
		}
		return EscapeForLog(Utf8);
	}

	bool ParseRegistryBatch(const uint8* Buffer, size_t BytesReturned,
		Argus::DeviceControl::FRegistryNotifyHeader& Header,
		std::vector<Argus::DeviceControl::FRegistryNotifyRecord>& Records)
	{
		using FHeader = Argus::DeviceControl::FRegistryNotifyHeader;
		using FRecord = Argus::DeviceControl::FRegistryNotifyRecord;
		if (BytesReturned < sizeof(FHeader))
		{
			return false;
		}
		std::memcpy(&Header, Buffer, sizeof(Header));
		if (Header.Version != FHeader::HeaderVerion ||
			Header.HeaderBytes != sizeof(FHeader) ||
			Header.TotalBytes != BytesReturned ||
			Header.Reserved != 0)
		{
			return false;
		}

		uint64 Offset = Header.HeaderBytes;
		while (Offset < Header.TotalBytes)
		{
			if (Header.TotalBytes - Offset < sizeof(FRecord))
			{
				return false;
			}
			FRecord Record{};
			std::memcpy(&Record, Buffer + static_cast<size_t>(Offset), sizeof(Record));
			if (Record.RecordHeaderBytes != sizeof(FRecord) ||
				Record.RecordBytes < Record.RecordHeaderBytes ||
				Record.RecordBytes > Header.TotalBytes - Offset ||
				Record.RecordBytes % FRecord::RecordAlignment != 0 ||
				Record.PaddingBytes >= FRecord::RecordAlignment ||
				Record.KeyNameBytes % sizeof(WCHAR) != 0 ||
				Record.ValueNameBytes % sizeof(WCHAR) != 0)
			{
				return false;
			}

			const uint64 PayloadBytes = Record.RecordBytes - Record.RecordHeaderBytes;
			if (Record.KeyNameBytes > PayloadBytes ||
				Record.ValueNameBytes > PayloadBytes - Record.KeyNameBytes ||
				Record.PaddingBytes != PayloadBytes - Record.KeyNameBytes - Record.ValueNameBytes)
			{
				return false;
			}
			const uint64 KeyOffset = Offset + Record.RecordHeaderBytes;
			const uint64 ValueOffset = KeyOffset + Record.KeyNameBytes;
			if (Record.KeyNameOffset != KeyOffset ||
				Record.ValueNameOffset != ValueOffset ||
				(Record.KeyNameStatus != Argus::Notify::ERegistryNameStatus::Captured && Record.KeyNameBytes != 0) ||
				(Record.ValueNameStatus != Argus::Notify::ERegistryNameStatus::Captured && Record.ValueNameBytes != 0))
			{
				return false;
			}
			const uint64 PaddingOffset = ValueOffset + Record.ValueNameBytes;
			for (uint64 Index = 0; Index < Record.PaddingBytes; ++Index)
			{
				if (Buffer[static_cast<size_t>(PaddingOffset + Index)] != 0)
				{
					return false;
				}
			}
			Records.push_back(Record);
			Offset += Record.RecordBytes;
		}
		return Offset == Header.TotalBytes;
	}

	void LogRegistryRecord(const uint8* Buffer,
		const Argus::DeviceControl::FRegistryNotifyRecord& Record)
	{
		if (auto* Binary = FReplyLogBatch::GetBinary())
		{
			const bool bBlocked = Record.Decision == Argus::Notify::ERegistryDecision::Blocked;
			FRegistryLogRecord Event{};
			Event.OperationId = Record.OperationId;
			Event.ProcessId = Record.ProcessId;
			Event.ThreadId = Record.ThreadId;
			Event.Status = Record.Status;
			Event.IsolationFlags = Record.IsolationFlags;
			Event.OperationType = static_cast<uint16>(Record.OperationType);
			Event.Phase = static_cast<uint8>(Record.Phase);
			Event.RequesterRoles = static_cast<uint8>(Record.RequesterRoles);
			Event.Decision = static_cast<uint8>(Record.Decision);
			Event.KeyStatus = static_cast<uint8>(Record.KeyNameStatus);
			Event.ValueStatus = static_cast<uint8>(Record.ValueNameStatus);
			Binary->Append(bBlocked ? ELogEventType::RegistryBlock : ELogEventType::RegistryOperation,
				Record.OccurredAt, Event,
				{{Event.Key, Buffer + Record.KeyNameOffset, Record.KeyNameBytes},
				 {Event.Value, Buffer + Record.ValueNameOffset, Record.ValueNameBytes}},
				bBlocked ? ELogLevel::Block : ELogLevel::Audit);
			return;
		}
		const std::string Key = FormatRegistryName(Buffer, Record.KeyNameOffset,
			Record.KeyNameBytes, Record.KeyNameStatus);
		const std::string Value = FormatRegistryName(Buffer, Record.ValueNameOffset,
			Record.ValueNameBytes, Record.ValueNameStatus);
		const std::string Roles = RegistryRequesterRoles(Record.RequesterRoles);
		const bool bBlocked = Record.Decision == Argus::Notify::ERegistryDecision::Blocked;
		Log(stdout, Record.OccurredAt, bBlocked ? "BLOCK" : "AUDIT",
			bBlocked ? "registry.block" : "registry.operation",
			"operation=%s phase=%s requester_roles=%s requester_mask=0x%02X pid=%u tid=%u operation_id=%llu "
			"decision=%s status=0x%08X key_status=%s key=\"%s\" value_status=%s value=\"%s\" isolation_flags=0x%08X",
			RegistryOperationName(Record.OperationType), RegistryPhaseName(Record.Phase), Roles.c_str(),
			static_cast<unsigned>(Record.RequesterRoles), Record.ProcessId, Record.ThreadId,
			static_cast<unsigned long long>(Record.OperationId),
			RegistryDecisionName(Record.Decision), static_cast<uint32>(Record.Status),
			RegistryNameStatusName(Record.KeyNameStatus), Key.c_str(),
			RegistryNameStatusName(Record.ValueNameStatus), Value.c_str(), Record.IsolationFlags);
	}
}
