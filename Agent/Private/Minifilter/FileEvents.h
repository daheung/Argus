#pragma once

#include <Windows.h>
#include "Core/Public/DeviceControl/Protocols/FltGetIrpOperationProtocol.h"
#include <vector>

namespace Argus::Agent
{
	bool ParseFltOperationBatch(const uint8* Buffer, size_t BytesReturned,
	                            const Argus::DeviceControl::FFltIrpOperationRP& Request,
	                            Argus::DeviceControl::FFltIrpOperationHeader& Header,
	                            std::vector<Argus::DeviceControl::FFltIrpCreateOperationRecord>& Records,
	                            std::vector<Argus::DeviceControl::FFltIrpReadOperationRecord>& Reads,
	                            std::vector<Argus::DeviceControl::FFltIrpWriteOperationRecord>& Writes,
	                            std::vector<Argus::DeviceControl::FFltIrpCleanupOperationRecord>& Cleanups,
	                            std::vector<Argus::DeviceControl::FFltIrpCloseOperationRecord>& Closes);
	void LogFltCreateRecord(const uint8* Buffer, const Argus::DeviceControl::FFltIrpCreateOperationRecord& Record);
	void LogFltReadRecord(const Argus::DeviceControl::FFltIrpReadOperationRecord& Record);
	void LogFltWriteRecord(const Argus::DeviceControl::FFltIrpWriteOperationRecord& Record);
}
