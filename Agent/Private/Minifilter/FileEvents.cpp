#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/Minifilter/FileEvents.h"
#include "Agent/Private/Logging/AgentLog.h"

namespace Argus::Agent
{
	const char* FltStringStatusName(Argus::DeviceControl::EStringStatus Status) noexcept
	{
		switch (Status)
		{
		case Argus::DeviceControl::EStringStatus::NotApplicable: return "not_applicable";
		case Argus::DeviceControl::EStringStatus::Captured: return "captured";
		case Argus::DeviceControl::EStringStatus::Unavailable: return "unavailable";
		case Argus::DeviceControl::EStringStatus::AllocationFailed: return "allocation_failed";
		default: return "unknown";
		}
	}

	bool ValidateFltString(const Argus::DeviceControl::FStringDescriptor& String,
		Argus::DeviceControl::EStringStatus Status, size_t TotalBytes, size_t& Offset) noexcept
	{
		if (Status > Argus::DeviceControl::EStringStatus::AllocationFailed || Offset > TotalBytes ||
			String.Offset != Offset || String.Bytes % sizeof(WCHAR) != 0 ||
			String.Bytes > TotalBytes - Offset ||
			(Status != Argus::DeviceControl::EStringStatus::Captured && String.Bytes != 0))
		{
			return false;
		}
		Offset += static_cast<size_t>(String.Bytes);
		return true;
	}

	bool ParseFltOperationBatch(const uint8* Buffer, size_t BytesReturned,
		const Argus::DeviceControl::FFltIrpOperationRP& Request,
		Argus::DeviceControl::FFltIrpOperationHeader& Header,
		std::vector<Argus::DeviceControl::FFltIrpCreateOperationRecord>& Records,
		std::vector<Argus::DeviceControl::FFltIrpReadOperationRecord>& Reads,
		std::vector<Argus::DeviceControl::FFltIrpWriteOperationRecord>& Writes,
		std::vector<Argus::DeviceControl::FFltIrpCleanupOperationRecord>& Cleanups,
		std::vector<Argus::DeviceControl::FFltIrpCloseOperationRecord>& Closes)
	{
		using FHeader = Argus::DeviceControl::FFltIrpOperationHeader;
		using FRecord = Argus::DeviceControl::FFltIrpCreateOperationRecord;
		using FWrite = Argus::DeviceControl::FFltIrpWriteOperationRecord;
		using FRead = Argus::DeviceControl::FFltIrpReadOperationRecord;
		using EOperation = Argus::Policy::EMinifilterPolicyOperationFlags;
		using FCleanup = Argus::DeviceControl::FFltIrpCleanupOperationRecord;
		using FClose = Argus::DeviceControl::FFltIrpCloseOperationRecord;
		size_t MinimumRecordBytes = sizeof(FRecord);
		auto IncludeSize = [&](EOperation Flag, size_t Bytes) {
			if (static_cast<bool>(Request.OperationFlgs & Flag) && Bytes < MinimumRecordBytes)
			{
				MinimumRecordBytes = Bytes;
			}
		};
		IncludeSize(EOperation::Read, sizeof(FRead));
		IncludeSize(EOperation::Write, sizeof(FWrite));
		IncludeSize(EOperation::Cleanup, sizeof(FCleanup));
		IncludeSize(EOperation::Close, sizeof(FClose));
		if (BytesReturned < sizeof(FHeader))
		{
			return false;
		}
		std::memcpy(&Header, Buffer, sizeof(Header));
		if (Header.Version != FHeader::HeaderVersion ||
			Header.HeaderBytes != sizeof(FHeader) || Header.TotalBytes != BytesReturned ||
			Header.TotalCount > Request.CurRecordCount ||
			Header.NextRecordCount > Request.NextRecordCount ||
			(Header.NextRecordCount == 0) != (Header.NextRecordBytes == 0) ||
			Header.NextRecordBytes < static_cast<uint64>(Header.NextRecordCount) * MinimumRecordBytes)
		{
			return false;
		}

		size_t Offset = sizeof(FHeader);
		while (Offset < BytesReturned)
		{
			EOperation Operation{};
			if (BytesReturned - Offset < sizeof(Operation) || Records.size() + Reads.size() + Writes.size() + Cleanups.size() + Closes.size() >= Header.TotalCount)
			{
				return false;
			}
			std::memcpy(&Operation, Buffer + Offset, sizeof(Operation));
			if (!static_cast<bool>(Request.OperationFlgs & Operation))
			{
				return false;
			}
			if (Operation == EOperation::Cleanup)
			{
				if (BytesReturned - Offset < sizeof(FCleanup))
				{
					return false;
				}
				FCleanup Record{};
				std::memcpy(&Record, Buffer + Offset, sizeof(Record));
				if (Record.HasCompletion > 1)
				{
					return false;
				}
				Cleanups.push_back(Record);
				Offset += sizeof(Record);
				continue;
			}
			if (Operation == EOperation::Close)
			{
				if (BytesReturned - Offset < sizeof(FClose))
				{
					return false;
				}
				FClose Record{};
				std::memcpy(&Record, Buffer + Offset, sizeof(Record));
				Closes.push_back(Record);
				Offset += sizeof(Record);
				continue;
			}
			if (Operation == EOperation::Write)
			{
				if (BytesReturned - Offset < sizeof(FWrite))
				{
					return false;
				}
				FWrite Write{};
				std::memcpy(&Write, Buffer + Offset, sizeof(Write));
				if (Write.bIsCompletionWrite > 1 || Write.bIsWriteThrough > 1)
				{
					return false;
				}
				Writes.push_back(Write);
				Offset += sizeof(Write);
				continue;
			}
			if (Operation == EOperation::Read)
			{
				if (BytesReturned - Offset < sizeof(FRead))
				{
					return false;
				}
				FRead Read{};
				std::memcpy(&Read, Buffer + Offset, sizeof(Read));
				if (Read.PaddingBytes != 0) // The fixed READ record already ends on the alignment boundary.
				{
					return false;
				}
				Reads.push_back(Read);
				Offset += sizeof(Read);
				continue;
			}
			if (BytesReturned - Offset < sizeof(FRecord))
			{
				return false;
			}
			FRecord Record{};
			std::memcpy(&Record, Buffer + Offset, sizeof(Record));
			if (Record.OperationFlags != Argus::Policy::EMinifilterPolicyOperationFlags::Create ||
				Record.PaddingBytes >= FRecord::RecordAlignment)
			{
				return false;
			}

			size_t NextOffset = Offset + sizeof(FRecord);
			if (!ValidateFltString(Record.VolumeName, Record.VolumeNameStatus, BytesReturned, NextOffset) ||
				!ValidateFltString(Record.FilePathName, Record.FilePathNameStatus, BytesReturned, NextOffset) ||
				!ValidateFltString(Record.CompletionVolumeName, Record.CompletionVolumeNameStatus, BytesReturned, NextOffset) ||
				!ValidateFltString(Record.CompletionFilePathName, Record.CompletionFilePathNameStatus, BytesReturned, NextOffset) ||
				Record.PaddingBytes > BytesReturned - NextOffset)
			{
				return false;
			}
			for (size_t Index = 0; Index < Record.PaddingBytes; ++Index)
			{
				if (Buffer[NextOffset + Index] != 0)
				{
					return false;
				}
			}
			NextOffset += static_cast<size_t>(Record.PaddingBytes);
			if ((NextOffset - Offset) % FRecord::RecordAlignment != 0)
			{
				return false;
			}
			Records.push_back(Record);
			Offset = NextOffset;
		}
		return Offset == BytesReturned && Records.size() + Reads.size() + Writes.size() + Cleanups.size() + Closes.size() == Header.TotalCount;
	}

	std::string FormatFltString(const uint8* Buffer, const Argus::DeviceControl::FStringDescriptor& String,
		Argus::DeviceControl::EStringStatus Status)
	{
		if (Status != Argus::DeviceControl::EStringStatus::Captured)
		{
			return std::string("<") + FltStringStatusName(Status) + ">";
		}
		return FormatProcessText(Buffer, String.Offset, String.Bytes, "");
	}

	void LogFltCreateRecord(const uint8* Buffer,
		const Argus::DeviceControl::FFltIrpCreateOperationRecord& Record)
	{
		if (auto* Binary = FReplyLogBatch::GetBinary())
		{
			FFileCreateLogRecord Event{};
			Event.OperationId = Record.OperationId;
			Event.ProcessId = Record.RequestorPid;
			Event.ThreadId = Record.RequestorTid;
			Event.DesiredAccess = Record.FileDesiredAccess;
			Event.Disposition = Record.FileDisposition;
			Event.SharedAccess = Record.FileSharedAccess;
			Event.Attributes = Record.FileAttributes;
			Event.CompletionStatus = Record.CompletionStatus;
			Event.ProcessorMode = static_cast<uint8>(Record.ProcessorMode);
			Event.VolumeStatus = static_cast<uint8>(Record.VolumeNameStatus);
			Event.PathStatus = static_cast<uint8>(Record.FilePathNameStatus);
			Event.CompletionVolumeStatus = static_cast<uint8>(Record.CompletionVolumeNameStatus);
			Event.CompletionPathStatus = static_cast<uint8>(Record.CompletionFilePathNameStatus);
			Binary->Append(ELogEventType::FileCreate, static_cast<int64>(Record.ObservedAt), Event,
				{{Event.Volume, Buffer + Record.VolumeName.Offset, Record.VolumeName.Bytes},
				 {Event.Path, Buffer + Record.FilePathName.Offset, Record.FilePathName.Bytes},
				 {Event.CompletionVolume, Buffer + Record.CompletionVolumeName.Offset, Record.CompletionVolumeName.Bytes},
				 {Event.CompletionPath, Buffer + Record.CompletionFilePathName.Offset, Record.CompletionFilePathName.Bytes}});
			return;
		}
		const std::string Path = FormatFltString(Buffer, Record.FilePathName, Record.FilePathNameStatus);
		const std::string CompletionPath = FormatFltString(Buffer, Record.CompletionFilePathName, Record.CompletionFilePathNameStatus);
		const std::string Volume = FormatFltString(Buffer, Record.VolumeName, Record.VolumeNameStatus);
		const std::string CompletionVolume = FormatFltString(Buffer, Record.CompletionVolumeName, Record.CompletionVolumeNameStatus);
		Log(stdout, static_cast<int64>(Record.ObservedAt), "AUDIT", "file.create",
			"pid=%u tid=%u mode=%u handle_context=%llu desired_access=0x%08X disposition=%u "
			"share=0x%04X attributes=0x%04X completion_status=0x%08X "
			"volume_status=%s volume=\"%s\" path_status=%s path=\"%s\" "
			"completion_volume_status=%s completion_volume=\"%s\" "
			"completion_path_status=%s completion_path=\"%s\"",
			Record.RequestorPid, Record.RequestorTid, static_cast<unsigned>(Record.ProcessorMode),
			static_cast<unsigned long long>(Record.OperationId), Record.FileDesiredAccess, Record.FileDisposition,
			static_cast<unsigned>(Record.FileSharedAccess), static_cast<unsigned>(Record.FileAttributes),
			Record.CompletionStatus,
			FltStringStatusName(Record.VolumeNameStatus), Volume.c_str(),
			FltStringStatusName(Record.FilePathNameStatus), Path.c_str(),
			FltStringStatusName(Record.CompletionVolumeNameStatus), CompletionVolume.c_str(),
			FltStringStatusName(Record.CompletionFilePathNameStatus), CompletionPath.c_str());
	}

	void LogFltReadRecord(const Argus::DeviceControl::FFltIrpReadOperationRecord& Record)
	{
		if (auto* Binary = FReplyLogBatch::GetBinary())
		{
			FFileIoLogRecord Event{};
			Event.OperationId = Record.OperationId;
			Event.ProcessId = Record.RequestorPid;
			Event.ThreadId = Record.RequestorTid;
			Event.ProcessorMode = static_cast<uint8>(Record.ProcessorMode);
			Event.ByteOffset = Record.ByteOffset;
			Event.RequestedBytes = Record.RequestedBytes;
			Event.bFastIo = Record.bIsFastIo;
			Event.bPagingIo = Record.bIsPagingIo;
			Event.bGenerated = Record.bIsMinifilterGeneratedIo;
			Event.bReissued = Record.bIsReissued;
			Event.ReadId = Record.OperationReadId;
			Event.ObservedReadCount = Record.InternalObservedReadCount;
			Event.bCompleted = Record.bIsCompletionRead;
			Event.CompletionAt = Record.CompletionObservedAt;
			Event.CompletionStatus = Record.CompletionStatus;
			Event.CompletionInformation = Record.CompletionInformation;
			Binary->Append(ELogEventType::FileRead, Record.ObservedAt, Event);
			return;
		}
		const std::string CompletionAt = Record.bIsCompletionRead ? FormatTime(Record.CompletionObservedAt) : "<none>";
		Log(stdout, Record.ObservedAt, "AUDIT", "file.read",
			"pid=%u tid=%u mode=%u handle_context=%llu read_id=%llu offset=%lld requested=%u fast_io=%u paging=%u "
			"generated=%u reissued=%u observed_count=%u completed=%u completion_at=%s status=0x%08X information=%llu",
			Record.RequestorPid, Record.RequestorTid, static_cast<unsigned>(Record.ProcessorMode),
			static_cast<unsigned long long>(Record.OperationId), static_cast<unsigned long long>(Record.OperationReadId),
			static_cast<long long>(Record.ByteOffset),
			Record.RequestedBytes, static_cast<unsigned>(Record.bIsFastIo), static_cast<unsigned>(Record.bIsPagingIo),
			static_cast<unsigned>(Record.bIsMinifilterGeneratedIo), static_cast<unsigned>(Record.bIsReissued),
			Record.InternalObservedReadCount, static_cast<unsigned>(Record.bIsCompletionRead), CompletionAt.c_str(),
			Record.CompletionStatus, static_cast<unsigned long long>(Record.CompletionInformation));
	}

	void LogFltWriteRecord(const Argus::DeviceControl::FFltIrpWriteOperationRecord& Record)
	{
		if (auto* Binary = FReplyLogBatch::GetBinary())
		{
			FFileIoLogRecord Event{};
			Event.OperationId = Record.OperationId;
			Event.ProcessId = Record.RequestorPid;
			Event.ThreadId = Record.RequestorTid;
			Event.ProcessorMode = static_cast<uint8>(Record.ProcessorMode);
			Event.ByteOffset = Record.ByteOffset;
			Event.RequestedBytes = Record.RequestedBytes;
			Event.bFastIo = Record.bIsFastIo;
			Event.bPagingIo = Record.bIsPagingIo;
			Event.bGenerated = Record.bIsMinifilterGeneratedIo;
			Event.bReissued = Record.bIsReissued;
			Event.bWriteThrough = Record.bIsWriteThrough;
			Event.bCompleted = Record.bIsCompletionWrite;
			Event.CompletionAt = Record.CompletionObservedAt;
			Event.CompletionStatus = Record.CompletionStatus;
			Event.CompletionInformation = Record.CompletionInformation;
			Binary->Append(ELogEventType::FileWrite, Record.ObservedAt, Event);
			return;
		}
		const std::string CompletionAt = Record.bIsCompletionWrite ? FormatTime(Record.CompletionObservedAt) : "<none>";
		Log(stdout, Record.ObservedAt, "AUDIT", "file.write",
			"pid=%u tid=%u mode=%u handle_context=%llu offset=%lld requested=%u fast_io=%u paging=%u "
			"generated=%u reissued=%u write_through=%u completed=%u completion_at=%s status=0x%08X information=%llu",
			Record.RequestorPid, Record.RequestorTid, static_cast<unsigned>(Record.ProcessorMode),
			static_cast<unsigned long long>(Record.OperationId),
			static_cast<long long>(Record.ByteOffset),
			Record.RequestedBytes, static_cast<unsigned>(Record.bIsFastIo), static_cast<unsigned>(Record.bIsPagingIo),
			static_cast<unsigned>(Record.bIsMinifilterGeneratedIo), static_cast<unsigned>(Record.bIsReissued),
			static_cast<unsigned>(Record.bIsWriteThrough), static_cast<unsigned>(Record.bIsCompletionWrite), CompletionAt.c_str(),
			Record.CompletionStatus, static_cast<unsigned long long>(Record.CompletionInformation));
	}
}
