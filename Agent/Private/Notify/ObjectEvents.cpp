#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/Notify/ObjectEvents.h"
#include "Agent/Private/Logging/AgentLog.h"

namespace Argus::Agent
{
	bool ParseObjectOperationBatch(const uint8* Buffer, size_t BytesReturned,
		const Argus::DeviceControl::FObjectOperationRP& Request,
		Argus::DeviceControl::FObjectOperationNotifyHeader& Header,
		std::vector<Argus::DeviceControl::FObjectOperationNotifyRecord>& Records)
	{
		using FHeader = Argus::DeviceControl::FObjectOperationNotifyHeader;
		using FRecord = Argus::DeviceControl::FObjectOperationNotifyRecord;
		if (BytesReturned < sizeof(FHeader))
		{
			return false;
		}
		std::memcpy(&Header, Buffer, sizeof(Header));
		if (Header.Version != FHeader::HeaderVersion ||
			Header.HeaderBytes != sizeof(FHeader) ||
			Header.TotalBytes != BytesReturned ||
			Header.Reserved != 0)
		{
			return false;
		}

		const size_t PayloadBytes = BytesReturned - sizeof(FHeader);
		if (PayloadBytes % sizeof(FRecord) != 0 ||
			Header.TotalCount != PayloadBytes / sizeof(FRecord) ||
			Header.TotalCount > Request.CurRecordCount ||
			Header.NextRecordCount > Request.NextRecordCount ||
			Header.NextRecordBytes != static_cast<uint64>(Header.NextRecordCount) * sizeof(FRecord))
		{
			return false;
		}

		const size_t Count = PayloadBytes / sizeof(FRecord);
		Records.reserve(Count);
		for (size_t Index = 0; Index < Count; ++Index)
		{
			FRecord Record{};
			std::memcpy(&Record, Buffer + sizeof(FHeader) + Index * sizeof(FRecord), sizeof(Record));
			Records.push_back(Record);
		}
		return true;
	}

	const char* ObjectOperationName(Argus::Notify::EObjectOperationType Type) noexcept
	{
		switch (Type)
		{
		case Argus::Notify::EObjectOperationType::Create: return "create";
		case Argus::Notify::EObjectOperationType::Duplicate: return "duplicate";
		default: return "unknown";
		}
	}

	const char* ObjectTargetName(Argus::Notify::EObjectTargetType Type) noexcept
	{
		switch (Type)
		{
		case Argus::Notify::EObjectTargetType::Process: return "process";
		case Argus::Notify::EObjectTargetType::Thread: return "thread";
		default: return "unknown";
		}
	}

	void LogObjectOperationRecord(const Argus::DeviceControl::FObjectOperationNotifyRecord& Record)
	{
		const uint32 RemovedAccess = Record.DesiredAccessBeforePolicy & ~Record.DesiredAccessAfterPolicy;
		if (RemovedAccess == 0)
		{
			return;
		}

		if (auto* Binary = FReplyLogBatch::GetBinary())
		{
			const FObjectLogRecord Event{
				Record.PreOperationAt, static_cast<uint32>(Record.OperationType), static_cast<uint32>(Record.TargetType),
				Record.RequesterProcessId, Record.RequesterThreadId, Record.HandleOwnerProcessId,
				Record.SourceProcessId, Record.TargetProcessId, Record.TargetThreadId, Record.OriginalDesiredAccess,
				Record.DesiredAccessBeforePolicy, Record.DesiredAccessAfterPolicy, RemovedAccess,
				Record.GrantedAccess, Record.ReturnStatus
			};
			Binary->Append(ELogEventType::ObjectHandle, Record.PostOperationAt, Event);
			return;
		}
		const std::string PreTime = FormatTime(Record.PreOperationAt);
		Log(stdout, Record.PostOperationAt, "AUDIT", "object.handle_operation",
			"operation=%s target_type=%s requester_pid=%u requester_tid=%u owner_pid=%u "
			"source_pid=%u target_pid=%u target_tid=%u pre=%s "
			"original_access=0x%08X desired_before=0x%08X desired_after=0x%08X "
			"removed_access=0x%08X granted_access=0x%08X status=0x%08X",
			ObjectOperationName(Record.OperationType), ObjectTargetName(Record.TargetType),
			Record.RequesterProcessId, Record.RequesterThreadId, Record.HandleOwnerProcessId,
			Record.SourceProcessId, Record.TargetProcessId, Record.TargetThreadId, PreTime.c_str(),
			Record.OriginalDesiredAccess, Record.DesiredAccessBeforePolicy,
			Record.DesiredAccessAfterPolicy, RemovedAccess, Record.GrantedAccess, Record.ReturnStatus);
	}
}
