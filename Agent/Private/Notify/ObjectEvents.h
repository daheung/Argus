#pragma once

#include <Windows.h>
#include "Core/Public/DeviceControl/Protocols/ObjectOperationNotifyProtocol.h"
#include <vector>

namespace Argus::Agent
{
	bool ParseObjectOperationBatch(const uint8* Buffer, size_t BytesReturned,
	                               const Argus::DeviceControl::FObjectOperationRP& Request,
	                               Argus::DeviceControl::FObjectOperationNotifyHeader& Header,
	                               std::vector<Argus::DeviceControl::FObjectOperationNotifyRecord>& Records);
	void LogObjectOperationRecord(const Argus::DeviceControl::FObjectOperationNotifyRecord& Record);
}
