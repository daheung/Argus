#pragma once

#include "Core/Public/DeviceControl/Protocols/ImageNotifyProtorol.h"
#include "Core/Public/DeviceControl/Protocols/ThreadNotifyProtocol.h"

namespace Argus::Agent
{
	void LogThreadNotify(const DeviceControl::FThreadNotifyRecord& Record);
	void LogImageNotify(const DeviceControl::FImageNotifySlot& Slot);
}
