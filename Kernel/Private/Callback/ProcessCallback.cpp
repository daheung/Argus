#include "Kernel/Private/Callback/ProcessCallback.h"
#include "Kernel/Private/DriverContext.h"
#include "Kernel/Private/Logging.h"

extern "C" UCHAR* PsGetProcessImageFileName(PEPROCESS Process);

void FProcessCallback::OnProcessCreateNotify(PEPROCESS Process, HANDLE ProcessId, PPS_CREATE_NOTIFY_INFO CreateInfo, Argus::Notify::FProcessNotifyPolicy& OutProcessPolicy)
{
	CORE_CHECK(GDriverContext != nullptr);
	PEPROCESS Creator = nullptr;
	const NTSTATUS Status = PsLookupProcessByProcessId(CreateInfo->CreatingThreadId.UniqueProcess, &Creator);
	FSecurityProcessCreateView View{};
	View.Initiator = FSecurityProcessView::FromObject(NT_SUCCESS(Status) ? Creator : nullptr);
	View.Initiator.ProcessId = HandleToULong(CreateInfo->CreatingThreadId.UniqueProcess);
	View.Child = FSecurityProcessView::FromObject(Process);
	View.ImagePath = CreateInfo->ImageFileName;
	View.bExactImagePathAvailable = CreateInfo->FileOpenNameAvailable && View.ImagePath != nullptr;
	View.CommandLine = CreateInfo->CommandLine;
	const auto Decision = GDriverContext->GetSecurityManager().Execute(View);

	if (Decision.DetectionRuleIndex != static_cast<uint32>(INDEX_NONE))
	{
		Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "info", "detection_rule_match",
			"pid=%u rule_index=%u\n", HandleToULong(ProcessId), Decision.DetectionRuleIndex);

		OutProcessPolicy.PolicyRole   = Argus::Policy::EPolicyRole::None;
		OutProcessPolicy.PolicyStatus = Argus::Policy::EPolicyStatus::AccessBlocked;
	}
	else if (Decision.HasActorRule)
	{
		Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "AUDIT", "process.create_detect",
			"role=isolation creator_image=\"%.15s\" creator_pid=%lu child_pid=%lu\n",
			reinterpret_cast<const char*>(PsGetProcessImageFileName(Creator)),
			HandleToULong(PsGetProcessId(Creator)),
			HandleToULong(ProcessId)
		);

		OutProcessPolicy.PolicyRole = Argus::Policy::EPolicyRole::IsolatedProcess;
		if (Decision.BlockCreation)
		{
			OutProcessPolicy.PolicyStatus = Argus::Policy::EPolicyStatus::AccessBlocked;
			CreateInfo->CreationStatus = STATUS_ACCESS_DENIED;
		}
	}

	if (NT_SUCCESS(Status))
		ObDereferenceObject(Creator);
}

void FProcessCallback::OnProcessExitNotify(PEPROCESS Process, HANDLE ProcessId)
{
	FSecurityProcessExitView View{FSecurityProcessView::FromObject(Process)};
	View.Exiting.ProcessId = HandleToULong(ProcessId);
	GDriverContext->GetSecurityManager().Execute(View);
}
