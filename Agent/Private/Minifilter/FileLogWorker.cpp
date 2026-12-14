#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/Minifilter/FileLogWorker.h"
#include "Agent/Private/Logging/AgentLog.h"
#include "Agent/Private/Logging/AgentTrace.h"

namespace Argus::Agent
{
	void FFileLogWorker::Start()
	{
		Worker = std::thread(&FFileLogWorker::Run, this);
	}
	FFileLogWorker::~FFileLogWorker()
	{
		Finish();
	}

	void FFileLogWorker::Finish()
	{
		if (Worker.joinable())
		{
			{
				std::lock_guard<std::mutex> Guard(Mutex);
				bStopping = true;
			}
			Ready.notify_one();
			Worker.join();
		}
	}

	void FFileLogWorker::Enqueue(FFileLogBatch&& Batch)
	{
		std::unique_lock<std::mutex> Guard(Mutex);
		if (Queue.size() == MaxQueuedBatches)
		{
			TraceLoggingWrite(GArgusAgentTrace, "FileLogQueueFull", TraceLoggingLevel(4), TraceLoggingKeyword(0x1),
			                  TraceLoggingUInt64(Batch.RequestId, "RequestId"));
			Space.wait(Guard,
			           [this]
			           {
				           return Queue.size() < MaxQueuedBatches;
			           });
		}
		const uint64 RequestId = Batch.RequestId;
		Queue.push_back(std::move(Batch));
		const auto Depth = static_cast<uint32>(Queue.size());
		Guard.unlock();
		Ready.notify_one();
		TraceLoggingWrite(GArgusAgentTrace, "FileLogQueued", TraceLoggingLevel(4), TraceLoggingKeyword(0x1),
		                  TraceLoggingUInt64(RequestId, "RequestId"), TraceLoggingUInt32(Depth, "QueueDepth"));
	}

	void FFileLogWorker::Run()
	{
		for (;;)
		{
			FFileLogBatch Batch;
			{
				std::unique_lock<std::mutex> Guard(Mutex);
				Ready.wait(Guard,
				           [this]
				           {
					           return bStopping || !Queue.empty();
				           });
				if (Queue.empty())
				{
					return;
				}
				Batch = std::move(Queue.front());
				Queue.pop_front();
			}
			Space.notify_one();
			FFileLogWorker::Write(Batch);
			TraceLoggingWrite(
			    GArgusAgentTrace, "FileLogBatchComplete", TraceLoggingLevel(4), TraceLoggingKeyword(0x1),
			    TraceLoggingUInt64(Batch.RequestId, "RequestId"),
			    TraceLoggingUInt32(static_cast<uint32>(Batch.Records.size() + Batch.Reads.size() + Batch.Writes.size() +
			                                           Batch.Cleanups.size() + Batch.Closes.size()),
			                       "Records"));
		}
	}

	void FFileLogWorker::Write(const FFileLogBatch& Batch)
	{
		FReplyLogBatch ReplyLogs;
		for (const auto& Record : Batch.Records)
		{
			LogFltCreateRecord(Batch.Payload.data(), Record);
		}
		for (const auto& Read : Batch.Reads)
		{
			LogFltReadRecord(Read);
		}
		for (const auto& Write : Batch.Writes)
		{
			LogFltWriteRecord(Write);
		}
		for (const auto& Record : Batch.Cleanups)
		{
			if (auto* Binary = FReplyLogBatch::GetBinary())
			{
				FFileIoLogRecord Event{};
				Event.ProcessId = Record.RequestorPid;
				Event.ThreadId = Record.RequestorTid;
				Event.OperationId = Record.OperationId;
				Event.ProcessorMode = static_cast<uint8>(Record.ProcessorMode);
				Event.bCompleted = Record.HasCompletion;
				Event.CompletionAt = Record.CompletionObservedAt;
				Event.CompletionStatus = Record.CompletionStatus;
				Event.CompletionInformation = Record.CompletionInformation;
				Binary->Append(ELogEventType::FileCleanup, Record.ObservedAt, Event);
				continue;
			}
			const auto CompletionAt = Record.HasCompletion ? FormatTime(Record.CompletionObservedAt) : "<none>";
			Log(stdout, Record.ObservedAt, "AUDIT", "file.cleanup",
			    "pid=%u tid=%u handle_context=%llu completion_at=%s status=0x%08X information=%llu",
			    Record.RequestorPid, Record.RequestorTid, static_cast<unsigned long long>(Record.OperationId),
			    CompletionAt.c_str(), Record.CompletionStatus,
			    static_cast<unsigned long long>(Record.CompletionInformation));
		}
		for (const auto& Record : Batch.Closes)
		{
			if (auto* Binary = FReplyLogBatch::GetBinary())
			{
				FFileIoLogRecord Event{};
				Event.ProcessId = Record.RequestorPid;
				Event.ThreadId = Record.RequestorTid;
				Event.OperationId = Record.OperationId;
				Event.ProcessorMode = static_cast<uint8>(Record.ProcessorMode);
				Binary->Append(ELogEventType::FileClose, Record.ObservedAt, Event);
				continue;
			}
			Log(stdout, Record.ObservedAt, "AUDIT", "file.close", "pid=%u tid=%u handle_context=%llu",
			    Record.RequestorPid, Record.RequestorTid, static_cast<unsigned long long>(Record.OperationId));
		}
		// Only the combined reply contains the aggregate drop count and backlog.
		if (!Batch.bCombined)
		{
			return;
		}
		if (!bHasFltDropCount)
		{
			if (Batch.DropCount != 0)
			{
				Log(stderr, 0, "WARN", "file.drop", "total=%llu", static_cast<unsigned long long>(Batch.DropCount));
			}
			bHasFltDropCount = true;
		}
		else if (Batch.DropCount > LastFltDropCount)
		{
			Log(stderr, 0, "WARN", "file.drop", "delta=%llu total=%llu",
			    static_cast<unsigned long long>(Batch.DropCount - LastFltDropCount),
			    static_cast<unsigned long long>(Batch.DropCount));
		}
		else if (Batch.DropCount < LastFltDropCount)
		{
			Log(stderr, 0, "WARN", "file.drop_counter_reset", "previous_total=%llu current_total=%llu",
			    static_cast<unsigned long long>(LastFltDropCount), static_cast<unsigned long long>(Batch.DropCount));
		}
		LastFltDropCount = Batch.DropCount;
	}
}
