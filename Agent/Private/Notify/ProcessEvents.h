#pragma once

#include "Agent/Public/Misc/Defines.h"
#include "Agent/Public/Logging/Records/NotifyLogRecords.h"
#include "Core/Public/DeviceControl/Protocols/ProcessNotifyProtocol.h"

namespace Argus::Agent
{
	struct FTrackedProtectedProcess
	{
		int64 CreatedAt;
		uint32 ParentProcessId;
	};

	using FProtectedProcessMap = std::unordered_map<uint32, FTrackedProtectedProcess>;

	bool ParseProcessBatch(const uint8* Buffer, size_t BytesReturned,
	                       Argus::DeviceControl::FProcessNotifyHeader& Header,
	                       std::vector<Argus::DeviceControl::FProcessNotifyRecord>& Records);
	void LogProcessDetection(const uint8* Buffer, const Argus::DeviceControl::FProcessNotifyRecord& Record);
	// Owned by the polling thread across replies. Each entry owns its UTF-16 data.
	class FProcessEventLog
	{
	public:
		FProcessEventLog() = default;
		FProcessEventLog(const FProcessEventLog&) = delete;
		FProcessEventLog& operator=(const FProcessEventLog&) = delete;
		~FProcessEventLog();
		void LogProcessNotify(const uint8* Buffer, const Argus::DeviceControl::FProcessNotifyRecord& Record,
		                      FProtectedProcessMap& ProtectedProcesses);
		void FlushPending();
		void ResetNameIndex() { Named.clear(); }
		void RecordName(uint32 Pid, int64 CreatedAt, const uint8* Image, uint64 Bytes);

	private:
		struct FPending
		{
			Argus::DeviceControl::FProcessNotifyRecord Record;
			ELogProcessRole CreatorRole;
			std::vector<uint8> Text;
		};
		// Creation time first so the oldest entry can be flushed under pressure.
		using FKey = std::pair<int64, uint32>;
		using FPendingMap = std::map<FKey, FPending>;
		void Emit(FPendingMap::iterator It, const Argus::DeviceControl::FProcessNotifyRecord* Exit);
		FPendingMap Pending;
		std::unordered_map<uint32, int64> Named;
		size_t TextBytes = 0;
	};
}
