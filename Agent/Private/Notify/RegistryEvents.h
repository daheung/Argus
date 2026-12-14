#pragma once

#include "Agent/Public/Misc/Defines.h"
#include "Core/Public/DeviceControl/Protocols/RegistryNotifyProtocol.h"

namespace Argus::Agent
{
	bool ParseRegistryBatch(const uint8* Buffer, size_t BytesReturned,
	                        Argus::DeviceControl::FRegistryNotifyHeader& Header,
	                        std::vector<Argus::DeviceControl::FRegistryNotifyRecord>& Records);
	void LogRegistryRecord(const uint8* Buffer, const Argus::DeviceControl::FRegistryNotifyRecord& Record);
}
