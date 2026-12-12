#pragma once

#include "Agent/Private/Minifilter/FileEvents.h"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace Argus::Agent
{
	struct FFileLogBatch
	{
		uint64 RequestId = 0;
		uint64 DropCount = 0;
		bool bCombined = false;
		std::vector<uint8> Payload;
		std::vector<Argus::DeviceControl::FFltIrpCreateOperationRecord> Records;
		std::vector<Argus::DeviceControl::FFltIrpReadOperationRecord> Reads;
		std::vector<Argus::DeviceControl::FFltIrpWriteOperationRecord> Writes;
		std::vector<Argus::DeviceControl::FFltIrpCleanupOperationRecord> Cleanups;
		std::vector<Argus::DeviceControl::FFltIrpCloseOperationRecord> Closes;
	};

	class FFileLogWorker
	{
	public:
		void Start();
		~FFileLogWorker();
		void Finish();
		void Enqueue(FFileLogBatch&& Batch);

	private:
		void Run();
		void Write(const FFileLogBatch& Batch);

		static constexpr size_t MaxQueuedBatches = 32;
		std::mutex Mutex;
		std::condition_variable Ready;
		std::condition_variable Space;
		std::deque<FFileLogBatch> Queue;
		bool bStopping = false;
		uint64 LastFltDropCount = 0;
		bool bHasFltDropCount = false;
		std::thread Worker;
	};
}
