#pragma once

#include <Windows.h>
#include "Core/Public/DeviceControl/Protocols/ProcessNotifyProtocol.h"
#include <vector>
#include <unordered_map>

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
	void LogProcessNotify(const uint8* Buffer, const Argus::DeviceControl::FProcessNotifyRecord& Record,
	                      FProtectedProcessMap& ProtectedProcesses);
}
