#pragma once

#include "Agent/Private/Notify/ProcessEvents.h"

namespace Argus::Agent
{
	bool MatchesProtectedExecutable(const uint8* Buffer, const Argus::DeviceControl::FProcessNotifyRecord& Record);
	void RegisterTestImageRule(HANDLE Device);
	void RegisterAndTrackProtectedProcess(HANDLE Device, FProtectedProcessMap& Processes, uint32 Pid, int64 CreatedAt,
	                                      uint32 ParentPid);
	void SnapshotRunningProcesses(FProcessEventLog& ProcessLog, HANDLE Device, FProtectedProcessMap* RegisterTargets);
}
