#pragma once

#include "Kernel/Public/Misc/KernelDefines.h"

namespace Argus::Notify
{
	struct FProcessNotifyPolicy;
}

class FProcessCallback
{
public:
	// Inspect a process creation request and apply the creation policy.
	void OnProcessCreateNotify(PEPROCESS Process, HANDLE ProcessId, PPS_CREATE_NOTIFY_INFO CreateInfo, Argus::Notify::FProcessNotifyPolicy& OutProcessPolicy);

	// Check the policy for an exiting process and apply its cleanup actions.
	void OnProcessExitNotify(PEPROCESS Process, HANDLE ProcessId);

};
