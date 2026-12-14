#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/Launch/AgentRuntime.h"
#include "Agent/Private/Logging/AgentLog.h"
#include "Agent/Private/Launch/AgentService.h"
#include "Agent/Private/Logging/AgentTrace.h"
#include "Agent/Private/Minifilter/FileLogWorker.h"
#include "Agent/Private/Notify/ObjectEvents.h"
#include "Agent/Private/Notify/ImageThreadEvents.h"
#include "Agent/Private/Notify/ProcessEvents.h"
#include "Agent/Private/Protection/ProcessRegistration.h"
#include "Agent/Private/Notify/RegistryEvents.h"
#include "Agent/Private/DeviceControl/RuleRegistration.h"
#include "Core/Public/DeviceControl/DeviceControlDefines.h"
#include "Core/Public/DeviceControl/Protocols/RegisterAgentProtocol.h"

TRACELOGGING_DEFINE_PROVIDER(GArgusAgentTrace, "Argus.Agent",
	(0xca079dd5, 0xcb28, 0x4484, 0xae, 0x27, 0x0c, 0x1b, 0x8a, 0xc0, 0x6b, 0xf5));

namespace Argus::Agent
{
	struct FAgentTraceRegistration
	{
		FAgentTraceRegistration() noexcept
		{
			TraceLoggingRegister(GArgusAgentTrace);
		}

		~FAgentTraceRegistration()
		{
			TraceLoggingUnregister(GArgusAgentTrace);
		}
	};

	constexpr DWORD PollIntervalMs = 1000;
	constexpr DWORD ActiveFilePollMs = 10;

	constexpr DWORD NextFilePollDelayMs(DWORD PreviousMs, bool bHadFileRecords) noexcept
	{
		if (bHadFileRecords || PreviousMs == 0)
		{
			return ActiveFilePollMs;
		}
		return PreviousMs >= PollIntervalMs / 2 ? PollIntervalMs : PreviousMs * 2;
	}
	constexpr int32 SlotsPerRequest = 64;
	constexpr uint32 FltRecordsPerRequest = 256;
	constexpr int32 MaxBatchesPerPoll = 16;
	constexpr size_t ProcessInitialBufferBytes = 64u * 1024u;
	// The callback supplies at most two UNICODE_STRING payloads per record.
	constexpr size_t ProcessMaxBufferBytes = 1024u * 1024u;
	constexpr size_t RegistryInitialBufferBytes = 64u * 1024u;
	// A record holds at most two UNICODE_STRING names, each with a 16-bit byte length.
	constexpr size_t RegistryMaxBufferBytes = 256u * 1024u;
	constexpr size_t FltInitialBufferBytes = 256u * 1024u;
	constexpr size_t FltMaxBufferBytes = 1024u * 1024u;
	constexpr uint32 AgentMajorVersion = 1;
	constexpr uint32 AgentMinorVersion = 6;
	constexpr uint32 AgentPatchVersion = 10;
	bool IsStopRequested(HANDLE StopEvent) noexcept
	{
		return HasServiceLogFailed() || (StopEvent != nullptr && WaitForSingleObject(StopEvent, 0) == WAIT_OBJECT_0);
	}

	int RunAgent(HANDLE StopEvent, const std::wstring* RulePath)
	{
		FAgentTraceRegistration TraceRegistration;
		uint64 FltRequestId = 0;
		HANDLE Device = CreateFileW(LR"(\\.\Argus)", GENERIC_READ | GENERIC_WRITE, 0, nullptr,
			OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (Device == INVALID_HANDLE_VALUE)
		{
			Log(stderr, 0, "ERROR", "device.open_failed", "win32=%lu", GetLastError());
			return 1;
		}

		Argus::DeviceControl::FRegisterAgent Registration{
			AgentMajorVersion, AgentMinorVersion, AgentPatchVersion
		};
		DWORD RegistrationBytesReturned = 0;
		if (!DeviceIoControl(Device, Argus::DeviceControl::IoctlCodeRegisterAgent,
			&Registration, static_cast<DWORD>(sizeof(Registration)),
			nullptr, 0,
			&RegistrationBytesReturned, nullptr))
		{
			Log(stderr, 0, "ERROR", "process.register_failed",
				"role=agent pid=%lu reason=ioctl_failed win32=%lu", GetCurrentProcessId(), GetLastError());
			CloseHandle(Device);
			return 1;
		}

		Log(stdout, 0, "INFO", "process.register", "role=agent pid=%lu", GetCurrentProcessId());
		RegisterTestImageRule(Device);
		const std::wstring Path = RulePath == nullptr ? DefaultRulePath() : *RulePath;
		const bool bRulesInstalled = LoadAndRegisterRules(Device, Path, RulePath != nullptr);
		if (!bRulesInstalled && RulePath != nullptr)
		{
			CloseHandle(Device);
			return 1;
		}
		FFileLogWorker FileLogs;
		try
		{
			FileLogs.Start();
		}
		catch (const std::system_error& Error)
		{
			Log(stderr, 0, "ERROR", "file.log_worker_start_failed", "error=%d", Error.code().value());
			CloseHandle(Device);
			return 1;
		}
		ReportServiceRunning();
		static_assert(ProcessMaxBufferBytes <= MAXDWORD, "Process IOCTL output size must fit in DWORD");
		std::vector<uint8> ProcessBuffer(ProcessInitialBufferBytes);
		Argus::DeviceControl::FThreadNotifyRecord ThreadRecords[SlotsPerRequest];
		static_assert(sizeof(ThreadRecords) <= MAXDWORD, "IOCTL output size must fit in DWORD");
		Argus::DeviceControl::FImageNotifySlot ImageSlots[SlotsPerRequest];
		static_assert(sizeof(ImageSlots) <= MAXDWORD, "IOCTL output size must fit in DWORD");
		static_assert(RegistryMaxBufferBytes <= MAXDWORD, "Registry IOCTL output size must fit in DWORD");
		std::vector<uint8> RegistryBuffer(RegistryInitialBufferBytes);
		static_assert(FltMaxBufferBytes <= MAXDWORD, "Minifilter IOCTL output size must fit in DWORD");
		std::vector<uint8> FltBuffer(FltInitialBufferBytes);
		constexpr size_t ObjectBufferBytes = sizeof(Argus::DeviceControl::FObjectOperationNotifyHeader) +
			static_cast<size_t>(SlotsPerRequest) * sizeof(Argus::DeviceControl::FObjectOperationNotifyRecord);
		static_assert(ObjectBufferBytes <= MAXDWORD, "Object operation IOCTL output size must fit in DWORD");
		std::vector<uint8> ObjectBuffer(ObjectBufferBytes);
		FProtectedProcessMap ProtectedProcesses;
		FProcessEventLog ProcessLog;
		uint64 NameGeneration = ServiceLogGeneration();
		SnapshotRunningProcesses(ProcessLog, Device, &ProtectedProcesses);
		uint64 LastProcessDropCount = 0;
		bool bHasProcessDropCount = false;
		uint64 LastRegistryDropCount = 0;
		bool bHasRegistryDropCount = false;
		uint64 LastObjectDropCount = 0;
		bool bHasObjectDropCount = false;

		DWORD FilePollDelayMs = 0;
		while (!IsStopRequested(StopEvent))
		{
			// A new Agent.bin must be readable without its archived predecessor.
			const uint64 CurrentGeneration = ServiceLogGeneration();
			if (NameGeneration != CurrentGeneration)
			{
				NameGeneration = CurrentGeneration;
				ProcessLog.ResetNameIndex();
				SnapshotRunningProcesses(ProcessLog, Device, nullptr);
			}
			for (int32 Batch = 0; Batch < MaxBatchesPerPoll && !IsStopRequested(StopEvent); ++Batch)
			{
				Argus::DeviceControl::FProcessNotifyRP Request{
					Argus::DeviceControl::FProcessNotifyHeader::HeaderVersion,
					static_cast<uint32>(SlotsPerRequest), static_cast<uint32>(SlotsPerRequest)
				};
				DWORD BytesReturned = 0;
				if (!DeviceIoControl(Device, Argus::DeviceControl::IoctlCodeGetProcessNotify,
					&Request, static_cast<DWORD>(sizeof(Request)),
					ProcessBuffer.data(), static_cast<DWORD>(ProcessBuffer.size()),
					&BytesReturned, nullptr))
				{
					const DWORD Error = GetLastError();
					if (Error == ERROR_NO_SYSTEM_RESOURCES)
					{
						Log(stderr, 0, "WARN", "ioctl.get_process_notify_retry", "reason=resources_unavailable");
						break;
					}
					Log(stderr, 0, "ERROR", "ioctl.get_process_notify_failed", "win32=%lu", Error);
					CloseHandle(Device);
					return 1;
				}
				if (BytesReturned > ProcessBuffer.size())
				{
					Log(stderr, 0, "ERROR", "ioctl.get_process_notify_failed",
						"reason=invalid_byte_count bytes=%lu", BytesReturned);
					CloseHandle(Device);
					return 1;
				}

				Argus::DeviceControl::FProcessNotifyHeader Header{};
				std::vector<Argus::DeviceControl::FProcessNotifyRecord> Records;
				if (!ParseProcessBatch(ProcessBuffer.data(), BytesReturned, Header, Records))
				{
					Log(stderr, 0, "ERROR", "ioctl.get_process_notify_failed",
						"reason=invalid_payload bytes=%lu", BytesReturned);
					CloseHandle(Device);
					return 1;
				}
				FReplyLogBatch ReplyLogs;
				for (const auto& Record : Records)
				{
					ProcessLog.LogProcessNotify(ProcessBuffer.data(), Record, ProtectedProcesses);
					if (MatchesProtectedExecutable(ProcessBuffer.data(), Record))
					{
						LogProcessDetection(ProcessBuffer.data(), Record);
						RegisterAndTrackProtectedProcess(Device, ProtectedProcesses, Record.ProcessId,
							Record.CreatedAt, Record.ParentProcessId);
					}
				}
				if (!bHasProcessDropCount)
				{
					if (Header.DropCount != 0)
					{
						Log(stderr, 0, "WARN", "process.drop", "total=%llu",
							static_cast<unsigned long long>(Header.DropCount));
					}
					bHasProcessDropCount = true;
				}
				else if (Header.DropCount > LastProcessDropCount)
				{
					Log(stderr, 0, "WARN", "process.drop", "delta=%llu total=%llu",
						static_cast<unsigned long long>(Header.DropCount - LastProcessDropCount),
						static_cast<unsigned long long>(Header.DropCount));
				}
				else if (Header.DropCount < LastProcessDropCount)
				{
					Log(stderr, 0, "WARN", "process.drop_counter_reset",
						"previous_total=%llu current_total=%llu",
						static_cast<unsigned long long>(LastProcessDropCount),
						static_cast<unsigned long long>(Header.DropCount));
				}
				LastProcessDropCount = Header.DropCount;
				if (Header.NextRecordCount == 0)
				{
					break;
				}
				if (Records.empty())
				{
					if (ProcessBuffer.size() == ProcessMaxBufferBytes)
					{
						Log(stderr, 0, "ERROR", "ioctl.get_process_notify_failed",
							"reason=record_exceeds_buffer buffer_bytes=%zu pending=%u",
							ProcessBuffer.size(), Header.NextRecordCount);
						CloseHandle(Device);
						return 1;
					}
					const size_t DoubledSize = ProcessBuffer.size() * 2;
					ProcessBuffer.resize(DoubledSize < ProcessMaxBufferBytes
						? DoubledSize : ProcessMaxBufferBytes);
				}
			}
			for (int32 Batch = 0; Batch < MaxBatchesPerPoll && !IsStopRequested(StopEvent); ++Batch)
			{
				DWORD BytesReturned = 0;
				if (!DeviceIoControl(Device, Argus::DeviceControl::IoctlCodeGetThreadNotify,
					nullptr, 0, ThreadRecords, static_cast<DWORD>(sizeof(ThreadRecords)), &BytesReturned, nullptr))
				{
					const DWORD Error = GetLastError();
					if (Error == ERROR_NO_SYSTEM_RESOURCES)
					{
						Log(stderr, 0, "WARN", "ioctl.get_thread_notify_retry", "reason=resources_unavailable");
						break;
					}
					Log(stderr, 0, "ERROR", "ioctl.get_thread_notify_failed", "win32=%lu", Error);
					CloseHandle(Device);
					return 1;
				}
				if (BytesReturned > sizeof(ThreadRecords) ||
					BytesReturned % sizeof(Argus::DeviceControl::FThreadNotifyRecord) != 0)
				{
					Log(stderr, 0, "ERROR", "ioctl.get_thread_notify_failed",
						"reason=invalid_byte_count bytes=%lu", BytesReturned);
					CloseHandle(Device);
					return 1;
				}

				const size_t Count = BytesReturned / sizeof(Argus::DeviceControl::FThreadNotifyRecord);
				if (Count)
				{
					FReplyLogBatch ReplyLogs;
					for (size_t Index = 0; Index < Count; ++Index)
					{
						LogThreadNotify(ThreadRecords[Index]);
					}
				}
				if (Count < SlotsPerRequest)
				{
					break;
				}
			}
			for (int32 Batch = 0; Batch < MaxBatchesPerPoll && !IsStopRequested(StopEvent); ++Batch)
			{
				DWORD BytesReturned = 0;
				if (!DeviceIoControl(Device, Argus::DeviceControl::IoctlCodeGetImageNotify,
					nullptr, 0, ImageSlots, static_cast<DWORD>(sizeof(ImageSlots)), &BytesReturned, nullptr))
				{
					const DWORD Error = GetLastError();
					if (Error == ERROR_NO_SYSTEM_RESOURCES)
					{
						Log(stderr, 0, "WARN", "ioctl.get_image_notify_retry", "reason=resources_unavailable");
						break;
					}
					Log(stderr, 0, "ERROR", "ioctl.get_image_notify_failed", "win32=%lu", Error);
					CloseHandle(Device);
					return 1;
				}
				if (BytesReturned > sizeof(ImageSlots) ||
					BytesReturned % sizeof(Argus::DeviceControl::FImageNotifySlot) != 0)
				{
					Log(stderr, 0, "ERROR", "ioctl.get_image_notify_failed",
						"reason=invalid_byte_count bytes=%lu", BytesReturned);
					CloseHandle(Device);
					return 1;
				}

				const size_t Count = BytesReturned / sizeof(Argus::DeviceControl::FImageNotifySlot);
				if (Count)
				{
					FReplyLogBatch ReplyLogs;
					for (size_t Index = 0; Index < Count; ++Index)
					{
						LogImageNotify(ImageSlots[Index]);
					}
				}
				if (Count < SlotsPerRequest)
				{
					break;
				}
			}
			for (int32 Batch = 0; Batch < MaxBatchesPerPoll && !IsStopRequested(StopEvent); ++Batch)
			{
				DWORD BytesReturned = 0;
				if (!DeviceIoControl(Device, Argus::DeviceControl::IoctlCodeGetRegistryNotify,
					nullptr, 0, RegistryBuffer.data(), static_cast<DWORD>(RegistryBuffer.size()),
					&BytesReturned, nullptr))
				{
					const DWORD Error = GetLastError();
					if (Error == ERROR_NO_SYSTEM_RESOURCES)
					{
						Log(stderr, 0, "WARN", "ioctl.get_registry_notify_retry",
							"reason=resources_unavailable");
						break;
					}
					Log(stderr, 0, "ERROR", "ioctl.get_registry_notify_failed", "win32=%lu", Error);
					CloseHandle(Device);
					return 1;
				}
				if (BytesReturned > RegistryBuffer.size())
				{
					Log(stderr, 0, "ERROR", "ioctl.get_registry_notify_failed",
						"reason=invalid_byte_count bytes=%lu", BytesReturned);
					CloseHandle(Device);
					return 1;
				}

				Argus::DeviceControl::FRegistryNotifyHeader Header{};
				std::vector<Argus::DeviceControl::FRegistryNotifyRecord> Records;
				if (!ParseRegistryBatch(RegistryBuffer.data(), BytesReturned, Header, Records))
				{
					Log(stderr, 0, "ERROR", "ioctl.get_registry_notify_failed",
						"reason=invalid_payload bytes=%lu", BytesReturned);
					CloseHandle(Device);
					return 1;
				}
				FReplyLogBatch ReplyLogs;
				for (const auto& Record : Records)
				{
					LogRegistryRecord(RegistryBuffer.data(), Record);
				}
				if (!bHasRegistryDropCount)
				{
					if (Header.DropCount != 0)
					{
						Log(stderr, 0, "WARN", "registry.drop",
							"total=%llu", static_cast<unsigned long long>(Header.DropCount));
					}
					bHasRegistryDropCount = true;
				}
				else if (Header.DropCount > LastRegistryDropCount)
				{
					Log(stderr, 0, "WARN", "registry.drop",
						"delta=%llu total=%llu",
						static_cast<unsigned long long>(Header.DropCount - LastRegistryDropCount),
						static_cast<unsigned long long>(Header.DropCount));
				}
				else if (Header.DropCount < LastRegistryDropCount)
				{
					Log(stderr, 0, "WARN", "registry.drop_counter_reset",
						"previous_total=%llu current_total=%llu",
						static_cast<unsigned long long>(LastRegistryDropCount),
						static_cast<unsigned long long>(Header.DropCount));
				}
				LastRegistryDropCount = Header.DropCount;
				if (Header.NextRecordCount == 0)
				{
					break;
				}
				if (Records.empty())
				{
					if (RegistryBuffer.size() == RegistryMaxBufferBytes)
					{
						Log(stderr, 0, "ERROR", "ioctl.get_registry_notify_failed",
							"reason=record_exceeds_buffer buffer_bytes=%zu pending=%u",
							RegistryBuffer.size(), Header.NextRecordCount);
						CloseHandle(Device);
						return 1;
					}
					const size_t DoubledSize = RegistryBuffer.size() * 2;
					RegistryBuffer.resize(DoubledSize < RegistryMaxBufferBytes
						? DoubledSize : RegistryMaxBufferBytes);
				}
			}
			for (int32 Batch = 0; Batch < MaxBatchesPerPoll && !IsStopRequested(StopEvent); ++Batch)
			{
				Argus::DeviceControl::FObjectOperationRP Request{
					Argus::DeviceControl::FObjectOperationNotifyHeader::HeaderVersion,
					static_cast<uint32>(SlotsPerRequest), static_cast<uint32>(SlotsPerRequest)
				};
				DWORD BytesReturned = 0;
				if (!DeviceIoControl(Device, Argus::DeviceControl::IoctlCodeGetObjectOperationNotify,
					&Request, static_cast<DWORD>(sizeof(Request)),
					ObjectBuffer.data(), static_cast<DWORD>(ObjectBuffer.size()),
					&BytesReturned, nullptr))
				{
					const DWORD Error = GetLastError();
					if (Error == ERROR_NO_SYSTEM_RESOURCES)
					{
						Log(stderr, 0, "WARN", "ioctl.get_object_operation_notify_retry",
							"reason=resources_unavailable");
						break;
					}
					Log(stderr, 0, "ERROR", "ioctl.get_object_operation_notify_failed", "win32=%lu", Error);
					CloseHandle(Device);
					return 1;
				}
				if (BytesReturned > ObjectBuffer.size())
				{
					Log(stderr, 0, "ERROR", "ioctl.get_object_operation_notify_failed",
						"reason=invalid_byte_count bytes=%lu", BytesReturned);
					CloseHandle(Device);
					return 1;
				}

				Argus::DeviceControl::FObjectOperationNotifyHeader Header{};
				std::vector<Argus::DeviceControl::FObjectOperationNotifyRecord> Records;
				if (!ParseObjectOperationBatch(ObjectBuffer.data(), BytesReturned, Request, Header, Records))
				{
					Log(stderr, 0, "ERROR", "ioctl.get_object_operation_notify_failed",
						"reason=invalid_payload bytes=%lu", BytesReturned);
					CloseHandle(Device);
					return 1;
				}
				FReplyLogBatch ReplyLogs;
				for (const auto& Record : Records)
				{
					LogObjectOperationRecord(Record);
				}
				if (!bHasObjectDropCount)
				{
					if (Header.DropCount != 0)
					{
						Log(stderr, 0, "WARN", "object.drop",
							"total=%llu", static_cast<unsigned long long>(Header.DropCount));
					}
					bHasObjectDropCount = true;
				}
				else if (Header.DropCount > LastObjectDropCount)
				{
					Log(stderr, 0, "WARN", "object.drop", "delta=%llu total=%llu",
						static_cast<unsigned long long>(Header.DropCount - LastObjectDropCount),
						static_cast<unsigned long long>(Header.DropCount));
				}
				else if (Header.DropCount < LastObjectDropCount)
				{
					Log(stderr, 0, "WARN", "object.drop_counter_reset",
						"previous_total=%llu current_total=%llu",
						static_cast<unsigned long long>(LastObjectDropCount),
						static_cast<unsigned long long>(Header.DropCount));
				}
				LastObjectDropCount = Header.DropCount;
				if (Header.NextRecordCount == 0)
				{
					break;
				}
			}
			using EFltOperation = Argus::Policy::EMinifilterPolicyOperationFlags;
			constexpr EFltOperation DedicatedRequests[] = { EFltOperation::Read, EFltOperation::Write, EFltOperation::Cleanup, EFltOperation::Close };
			constexpr int32 RequestsPerRound = sizeof(DedicatedRequests) / sizeof(DedicatedRequests[0]) + 1;
			constexpr int32 MaxFileBatchesPerPoll = 4 * RequestsPerRound;
			bool bPollAgainImmediately = false;
			bool bHadFileRecords = false;
			for (int32 Batch = 0; Batch < MaxFileBatchesPerPoll && !IsStopRequested(StopEvent); ++Batch)
			{
				const int32 Slot = Batch % RequestsPerRound;
				const bool bIsCombinedRequest = Slot == RequestsPerRound - 1;
				Argus::DeviceControl::FFltIrpOperationRP Request{
					Argus::DeviceControl::FFltIrpOperationHeader::HeaderVersion,
					FltRecordsPerRequest, static_cast<uint32>(SlotsPerRequest),
					0, bIsCombinedRequest ? EFltOperation::Create : DedicatedRequests[Slot]
				};
				if (bIsCombinedRequest)
				{
					// Keep lifecycle records independent when retrieving CREATE. This reply also reports all pending queues.
					for (const auto Operation : DedicatedRequests)
					{
						Request.OperationFlgs |= Operation;
					}
				}
				DWORD BytesReturned = 0;
				++FltRequestId;
				TraceLoggingWrite(GArgusAgentTrace, "FltIoctlRequest", TraceLoggingLevel(4), TraceLoggingKeyword(0x1),
					TraceLoggingUInt64(FltRequestId, "RequestId"),
					TraceLoggingUInt32(static_cast<uint32>(Request.OperationFlgs), "OperationFlags"),
					TraceLoggingUInt32(Request.CurRecordCount, "RequestedRecords"),
					TraceLoggingUInt32(static_cast<DWORD>(FltBuffer.size()), "BufferBytes"));
				const BOOL Ok = DeviceIoControl(Device, Argus::DeviceControl::IoctlCodeFltGetIRPOperations,
					&Request, static_cast<DWORD>(sizeof(Request)),
					FltBuffer.data(), static_cast<DWORD>(FltBuffer.size()), &BytesReturned, nullptr);
				const DWORD Error = Ok ? ERROR_SUCCESS : GetLastError();
				if (TraceLoggingProviderEnabled(GArgusAgentTrace, 4, 0x1))
				{
					Argus::DeviceControl::FFltIrpOperationHeader Reply{};
					const bool bHasHeader = Ok && BytesReturned >= sizeof(Reply) && BytesReturned <= FltBuffer.size();
					if (bHasHeader)
					{
						std::memcpy(&Reply, FltBuffer.data(), sizeof(Reply));
					}
					TraceLoggingWrite(GArgusAgentTrace, "FltIoctlResponse", TraceLoggingLevel(4), TraceLoggingKeyword(0x1),
						TraceLoggingUInt64(FltRequestId, "RequestId"), TraceLoggingWinError(Error, "Win32Error"),
						TraceLoggingUInt32(BytesReturned, "BytesReturned"), TraceLoggingBool(bHasHeader, "HasHeader"),
						TraceLoggingUInt64(Reply.TotalCount, "ReportedRecords"),
						TraceLoggingUInt32(Reply.NextRecordCount, "NextRecordCount"));
				}
				if (!Ok)
				{
					if (Error == ERROR_NO_SYSTEM_RESOURCES)
					{
						Log(stderr, 0, "WARN", "ioctl.get_flt_irp_retry", "reason=resources_unavailable");
						FilePollDelayMs = PollIntervalMs;
						break;
					}
					Log(stderr, 0, "ERROR", "ioctl.get_flt_irp_failed", "win32=%lu", Error);
					CloseHandle(Device);
					return 1;
				}
				if (BytesReturned > FltBuffer.size())
				{
					Log(stderr, 0, "ERROR", "ioctl.get_flt_irp_failed",
						"reason=invalid_byte_count bytes=%lu", BytesReturned);
					CloseHandle(Device);
					return 1;
				}

				Argus::DeviceControl::FFltIrpOperationHeader Header{};
				FFileLogBatch LogBatch;
				if (!ParseFltOperationBatch(FltBuffer.data(), BytesReturned, Request, Header,
					LogBatch.Records, LogBatch.Reads, LogBatch.Writes, LogBatch.Cleanups, LogBatch.Closes))
				{
					Log(stderr, 0, "ERROR", "ioctl.get_flt_irp_failed",
						"reason=invalid_payload bytes=%lu", BytesReturned);
					CloseHandle(Device);
					return 1;
				}
				LogBatch.RequestId = FltRequestId;
				bHadFileRecords |= Header.TotalCount != 0;
				LogBatch.bCombined = bIsCombinedRequest;
				LogBatch.DropCount = Header.DropCount;
				if (!LogBatch.Records.empty())
				{
					// Create record strings are offsets into this exact reply.
					LogBatch.Payload.assign(FltBuffer.begin(), FltBuffer.begin() + BytesReturned);
				}
				if (Header.TotalCount || bIsCombinedRequest)
				{
					FileLogs.Enqueue(std::move(LogBatch));
				}
				if (!bIsCombinedRequest)
				{
					continue;
				}
				if (Header.NextRecordCount == 0)
				{
					// A dedicated request may already have drained the active queue.
					FilePollDelayMs = NextFilePollDelayMs(FilePollDelayMs, bHadFileRecords);
					break;
				}
				FilePollDelayMs = ActiveFilePollMs;
				bPollAgainImmediately = Batch + 1 == MaxFileBatchesPerPoll;
				if (Header.TotalCount == 0)
				{
					// Producers can enqueue between draining the queues and sampling the pending counts.
					const size_t PayloadCapacity = FltBuffer.size() - Header.HeaderBytes;
					if (Header.NextRecordBytes > PayloadCapacity && FltBuffer.size() < FltMaxBufferBytes)
					{
						const size_t DoubledSize = FltBuffer.size() * 2;
						FltBuffer.resize(DoubledSize < FltMaxBufferBytes ? DoubledSize : FltMaxBufferBytes);
						continue;
					}

					// Retry on the next poll, including when the buffer has reached its limit.
					bPollAgainImmediately = false;
					FilePollDelayMs = Header.NextRecordBytes > PayloadCapacity ? PollIntervalMs : ActiveFilePollMs;
					break;
				}
			}
			if (bPollAgainImmediately)
			{
				continue;
			}
			if (StopEvent != nullptr)
			{
				WaitForSingleObject(StopEvent, FilePollDelayMs);
			}
			else
			{
				Sleep(FilePollDelayMs);
			}
		}
		FileLogs.Finish();
		ProcessLog.FlushPending();
		Log(stdout, 0, "INFO", "service.stop", "role=agent pid=%lu", GetCurrentProcessId());
		CloseHandle(Device);
		return 0;
	}
}
