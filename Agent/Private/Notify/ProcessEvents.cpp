#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/Notify/ProcessEvents.h"
#include "Agent/Private/Logging/AgentLog.h"

namespace Argus::Agent
{
	static ELogProcessRole GetKnownProcessRole(uint32 ProcessId, const FProtectedProcessMap& ProtectedProcesses) noexcept
	{
		if (ProcessId == GetCurrentProcessId())
		{
			return ELogProcessRole::Agent;
		}
		return ProtectedProcesses.find(ProcessId) != ProtectedProcesses.end() ? ELogProcessRole::Protected : ELogProcessRole::Unknown;
	}

	bool ParseProcessBatch(const uint8* Buffer, size_t BytesReturned,
		Argus::DeviceControl::FProcessNotifyHeader& Header,
		std::vector<Argus::DeviceControl::FProcessNotifyRecord>& Records)
	{
		using FHeader = Argus::DeviceControl::FProcessNotifyHeader;
		using FRecord = Argus::DeviceControl::FProcessNotifyRecord;
		if (BytesReturned < sizeof(FHeader))
		{
			return false;
		}
		std::memcpy(&Header, Buffer, sizeof(Header));
		if (Header.Version != FHeader::HeaderVersion ||
			Header.HeaderBytes != sizeof(FHeader) ||
			Header.TotalBytes != BytesReturned || Header.Reserved != 0 ||
			(Header.NextRecordCount == 0) != (Header.NextRecordBytes == 0) ||
			Header.NextRecordBytes < static_cast<uint64>(Header.NextRecordCount) * sizeof(FRecord))
		{
			return false;
		}

		size_t Offset = sizeof(FHeader);
		while (Offset < BytesReturned)
		{
			const size_t Remaining = BytesReturned - Offset;
			if (Remaining < sizeof(FRecord))
			{
				return false;
			}
			FRecord Record{};
			std::memcpy(&Record, Buffer + Offset, sizeof(Record));
			if (Record.RecordHeaderBytes != sizeof(FRecord) ||
				Record.CommandLineBytes % sizeof(WCHAR) != 0 ||
				Record.ImageFileNameBytes % sizeof(WCHAR) != 0 ||
				Record.PaddingBytes >= FRecord::RecordAlignment)
			{
				return false;
			}
			const size_t PayloadBytes = Remaining - sizeof(FRecord);
			if (Record.CommandLineBytes > PayloadBytes ||
				Record.ImageFileNameBytes > PayloadBytes - static_cast<size_t>(Record.CommandLineBytes) ||
				Record.PaddingBytes > PayloadBytes - static_cast<size_t>(Record.CommandLineBytes) -
					static_cast<size_t>(Record.ImageFileNameBytes))
			{
				return false;
			}
			const size_t CommandOffset = Offset + sizeof(FRecord);
			const size_t ImageOffset = CommandOffset + static_cast<size_t>(Record.CommandLineBytes);
			const size_t PaddingOffset = ImageOffset + static_cast<size_t>(Record.ImageFileNameBytes);
			const size_t RecordBytes = PaddingOffset + static_cast<size_t>(Record.PaddingBytes) - Offset;
			if (Record.CommandLineOffset != CommandOffset ||
				Record.ImageFileNameOffset != ImageOffset ||
				RecordBytes % FRecord::RecordAlignment != 0)
			{
				return false;
			}
			for (size_t Index = 0; Index < Record.PaddingBytes; ++Index)
			{
				if (Buffer[PaddingOffset + Index] != 0)
				{
					return false;
				}
			}
			Records.push_back(Record);
			Offset += RecordBytes;
		}
		return Records.size() == Header.TotalCount;
	}

	const char* ProcessPolicyRoleName(Argus::Policy::EPolicyRole Role) noexcept
	{
		switch (Role)
		{
		case Argus::Policy::EPolicyRole::None: return "none";
		case Argus::Policy::EPolicyRole::AgentProcess: return "agent";
		case Argus::Policy::EPolicyRole::IsolatedProcess: return "isolated";
		case Argus::Policy::EPolicyRole::ProtectedProcess: return "protected";
		default: return "unknown";
		}
	}

	const char* ProcessPolicyStatusName(Argus::Policy::EPolicyStatus Status) noexcept
	{
		switch (Status)
		{
		case Argus::Policy::EPolicyStatus::AccessNone: return "none";
		case Argus::Policy::EPolicyStatus::AccessPass: return "pass";
		case Argus::Policy::EPolicyStatus::AccessAllowed: return "allowed";
		case Argus::Policy::EPolicyStatus::AccessBlocked: return "blocked";
		case Argus::Policy::EPolicyStatus::AccessReduced: return "reduced";
		default: return "unknown";
		}
	}

	void LogProcessDetection(const uint8* Buffer, const Argus::DeviceControl::FProcessNotifyRecord& Record)
	{
		if (auto* Binary = FReplyLogBatch::GetBinary())
		{
			FProcessLogRecord Event{};
			Event.ProcessId = Record.ProcessId;
			Event.ParentProcessId = Record.ParentProcessId;
			Event.CreatedAt = Record.CreatedAt;
			Binary->Append(ELogEventType::ProcessDetect, Record.CreatedAt, Event,
				{{Event.Image, Buffer + Record.ImageFileNameOffset, Record.ImageFileNameBytes}});
			return;
		}
		const std::string Image = FormatProcessText(Buffer, Record.ImageFileNameOffset, Record.ImageFileNameBytes, "<unavailable>");
		Log(stdout, Record.CreatedAt, "AUDIT", "process.detect", "role=protected pid=%u parent=%u image=\"%s\"",
			Record.ProcessId, Record.ParentProcessId, Image.c_str());
	}

	static void WriteCreate(const uint8* Buffer, const Argus::DeviceControl::FProcessNotifyRecord& Record,
		ELogProcessRole Role)
	{
		const bool bBlocked = Record.PolicyStatus == Argus::Policy::EPolicyStatus::AccessBlocked;
		const bool bFailed = static_cast<int32>(Record.CreationStatus) < 0;
		const bool bBoth = Record.NotifyType == Argus::Notify::EProcessNotifyType::Both;
		if (auto* Binary = FReplyLogBatch::GetBinary())
		{
			const auto Type = bBlocked ? ELogEventType::ProcessDenied : bFailed ? ELogEventType::ProcessFailed :
				bBoth ? ELogEventType::ProcessLifecycle : ELogEventType::ProcessCreate;
			FProcessLogRecord Event{};
			Event.CreatedAt = Record.CreatedAt;
			Event.ExitedAt = Record.ExitedAt;
			Event.ProcessId = Record.ProcessId;
			Event.ParentProcessId = Record.ParentProcessId;
			Event.CreatingProcessId = Record.CreatingProcessId;
			Event.CreatingThreadId = Record.CreatingThreadId;
			Event.CreationStatus = Record.CreationStatus;
			Event.ExitCode = Record.ExitCode;
			Event.PolicyRole = static_cast<uint32>(Record.PolicyRole);
			Event.PolicyStatus = static_cast<uint8>(Record.PolicyStatus);
			Event.CreatorRole = Role;
			Event.bHasExit = bBoth;
			Binary->Append(Type, Record.CreatedAt, Event,
				{{Event.Image, Buffer + Record.ImageFileNameOffset, Record.ImageFileNameBytes},
				 {Event.CommandLine, Buffer + Record.CommandLineOffset, Record.CommandLineBytes}},
				bBlocked ? ELogLevel::Block : ELogLevel::Audit);
			return;
		}
		const std::string Image = FormatProcessText(Buffer, Record.ImageFileNameOffset,
			Record.ImageFileNameBytes, "<unavailable>");
		const std::string CommandLine = FormatProcessText(Buffer, Record.CommandLineOffset,
			Record.CommandLineBytes, "");
		const std::string ExitedAt = bBoth ? FormatTime(Record.ExitedAt) : "<unavailable>";
		Log(stdout, Record.CreatedAt, bBlocked ? "BLOCK" : "AUDIT",
			bBlocked ? "process.create_denied" : bFailed ? "process.create_failed" :
			bBoth ? "process.lifecycle" : "process.create",
			"pid=%u parent=%u creator_pid=%u creator_tid=%u creator_role=%s "
			"policy_role=%s policy_status=%s status=0x%08X image=\"%s\" command=\"%s\" "
			"has_exit=%u exited=%s exit_code=0x%08X",
			Record.ProcessId, Record.ParentProcessId,
			Record.CreatingProcessId, Record.CreatingThreadId,
			Role == ELogProcessRole::Agent ? "agent" : Role == ELogProcessRole::Protected ? "protected" : "unknown",
			ProcessPolicyRoleName(Record.PolicyRole), ProcessPolicyStatusName(Record.PolicyStatus),
			Record.CreationStatus, Image.c_str(), CommandLine.c_str(),
			bBoth ? 1u : 0u, ExitedAt.c_str(), Record.ExitCode);
	}

	void FProcessEventLog::Emit(FPendingMap::iterator It, const Argus::DeviceControl::FProcessNotifyRecord* Exit)
	{
		auto& Entry = It->second;
		if (Exit)
		{
			Entry.Record.NotifyType = Argus::Notify::EProcessNotifyType::Both;
			Entry.Record.ExitedAt = Exit->ExitedAt;
			Entry.Record.ExitCode = Exit->ExitCode;
		}
		static constexpr uint8 Empty = 0;
		WriteCreate(Entry.Text.empty() ? &Empty : Entry.Text.data(), Entry.Record, Entry.CreatorRole);
		TextBytes -= Entry.Text.size();
		Pending.erase(It);
	}

	FProcessEventLog::~FProcessEventLog()
	{
		// Early returns from the polling loop also preserve unmatched creates.
		FlushPending();
	}

	void FProcessEventLog::FlushPending()
	{
		while (!Pending.empty())
		{
			FReplyLogBatch Batch;
			for (size_t Index = 0; Index < 64 && !Pending.empty(); ++Index)
			{
				Emit(Pending.begin(), nullptr);
			}
		}
	}

	void FProcessEventLog::RecordName(uint32 Pid, int64 CreatedAt, const uint8* Image, uint64 Bytes)
	{
		auto* Binary = FReplyLogBatch::GetBinary();
		if (!Binary || !Pid || CreatedAt <= 0 || !Bytes)
			return;
		const auto It = Named.find(Pid);
		if (It != Named.end() && It->second == CreatedAt)
			return;
		FProcessInfoLogRecord Info{Pid, {}};
		Binary->Append(ELogEventType::ProcessInfo, CreatedAt, Info, {{Info.Image, Image, Bytes}});
		Named[Pid] = CreatedAt;
	}

	void FProcessEventLog::LogProcessNotify(const uint8* Buffer,
		const Argus::DeviceControl::FProcessNotifyRecord& Record,
		FProtectedProcessMap& ProtectedProcesses)
	{
		using EType = Argus::Notify::EProcessNotifyType;
		const FKey Key{Record.CreatedAt, Record.ProcessId};
		if ((Record.NotifyType == EType::Create || Record.NotifyType == EType::Both) &&
			Record.PolicyStatus != Argus::Policy::EPolicyStatus::AccessBlocked &&
			static_cast<int32>(Record.CreationStatus) >= 0 && Record.ImageFileNameBytes)
		{
			RecordName(Record.ProcessId, Record.CreatedAt, Buffer + Record.ImageFileNameOffset, Record.ImageFileNameBytes);
		}
		if (Record.NotifyType == EType::Exit || Record.NotifyType == EType::Both)
		{
			const auto It = Named.find(Record.ProcessId);
			if (It != Named.end() && It->second == Record.CreatedAt)
				Named.erase(It);
		}
		switch (Record.NotifyType)
		{
		case EType::Create:
		case EType::Both:
		{
			ProtectedProcesses.erase(Record.ProcessId);
			const auto Role = GetKnownProcessRole(Record.CreatingProcessId, ProtectedProcesses);
			if (Record.NotifyType == EType::Both || Record.CreatedAt <= 0 || !Record.ProcessId ||
				Record.PolicyStatus == Argus::Policy::EPolicyStatus::AccessBlocked ||
				static_cast<int32>(Record.CreationStatus) < 0)
			{
				if (Record.NotifyType == EType::Both)
				{
					const auto It = Pending.find(Key);
					if (It != Pending.end())
					{
						TextBytes -= It->second.Text.size();
						Pending.erase(It);
					}
				}
				WriteCreate(Buffer, Record, Role);
				break;
			}

			// Bound memory even if exit notifications are lost. Preserve evicted creates.
			constexpr size_t MaxPending = 16384;
			constexpr size_t MaxTextBytes = 32 * 1024 * 1024;
			const size_t Bytes = Record.CommandLineBytes + Record.ImageFileNameBytes;
			if (Pending.find(Key) != Pending.end())
			{
				break;
			}
			if (Bytes > MaxTextBytes)
			{
				WriteCreate(Buffer, Record, Role);
				break;
			}
			while (Pending.size() >= MaxPending || TextBytes + Bytes > MaxTextBytes)
			{
				Emit(Pending.begin(), nullptr);
			}
			FPending Entry{Record, Role, {}};
			Entry.Text.reserve(Bytes);
			const auto* Command = Buffer + Record.CommandLineOffset;
			const auto* Image = Buffer + Record.ImageFileNameOffset;
			Entry.Text.insert(Entry.Text.end(), Command, Command + Record.CommandLineBytes);
			Entry.Text.insert(Entry.Text.end(), Image, Image + Record.ImageFileNameBytes);
			Entry.Record.CommandLineOffset = 0;
			Entry.Record.ImageFileNameOffset = Record.CommandLineBytes;
			Pending.emplace(Key, std::move(Entry));
			TextBytes += Bytes;
			break;
		}
		case EType::Exit:
		{
			auto* Binary = FReplyLogBatch::GetBinary();
			FProcessLogRecord Event{};
			Event.ProcessId = Record.ProcessId;
			Event.CreatedAt = Record.CreatedAt;
			Event.ExitedAt = Record.ExitedAt;
			Event.ExitCode = Record.ExitCode;
			Event.bHasExit = true;
			const auto Match = Pending.find(Key);
			if (Match != Pending.end())
			{
				Emit(Match, &Record);
			}
			else if (Binary)
			{
				Binary->Append(ELogEventType::ProcessExit, Record.ExitedAt, Event);
			}
			else
			{
				Log(stdout, Record.ExitedAt, "AUDIT", "process.exit",
					"pid=%u exit_code=0x%08X", Record.ProcessId, Record.ExitCode);
			}
			const auto It = ProtectedProcesses.find(Record.ProcessId);
			if (It != ProtectedProcesses.end())
			{
				if ((Record.CreatedAt != 0 && Record.CreatedAt != It->second.CreatedAt) ||
					(Record.ExitedAt != 0 && Record.ExitedAt < It->second.CreatedAt))
				{
					break;
				}
				const FTrackedProtectedProcess Tracked = It->second;
				ProtectedProcesses.erase(It);
				if (Binary)
				{
					Event.CreatedAt = Tracked.CreatedAt;
					Event.ParentProcessId = Tracked.ParentProcessId;
					Binary->Append(ELogEventType::ProcessUnregister, Record.ExitedAt, Event);
					break;
				}
				const std::string CreatedAt = FormatTime(Tracked.CreatedAt);
				Log(stdout, Record.ExitedAt, "AUDIT", "process.unregister",
					"role=protected pid=%u created=%s parent=%u inferred_from=process_exit exit_code=0x%08X",
					Record.ProcessId, CreatedAt.c_str(), Tracked.ParentProcessId, Record.ExitCode);
			}
			break;
		}
		default:
			Log(stderr, 0, "ERROR", "process.unknown_notification", "pid=%u type=%u",
				Record.ProcessId, static_cast<unsigned>(Record.NotifyType));
			break;
		}
	}
}
