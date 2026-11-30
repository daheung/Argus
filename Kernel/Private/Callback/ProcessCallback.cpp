#include "Kernel/Private/Callback/ProcessCallback.h"
#include "Kernel/Private/DriverContext.h"
#include "Kernel/Private/Logging.h"

extern "C" UCHAR* PsGetProcessImageFileName(PEPROCESS Process);

void FProcessCallback::OnProcessCreateNotify(PEPROCESS Process, HANDLE ProcessId, PPS_CREATE_NOTIFY_INFO CreateInfo, Argus::Notify::FProcessNotifyPolicy& OutProcessPolicy)
{
	CORE_CHECK(GDriverContext != nullptr);
	this->ApplyRule(*GDriverContext, Process, ProcessId, CreateInfo, OutProcessPolicy);
}

void FProcessCallback::OnProcessExitNotify(PEPROCESS Process, HANDLE ProcessId)
{
	CORE_UNREFERENCED_PARAMETER(Process);
	CORE_UNREFERENCED_PARAMETER(ProcessId);
}

void FProcessCallback::ApplyRule(
	FDriverContext& Context, 
	PEPROCESS Process, 
	HANDLE ProcessId, 
	PPS_CREATE_NOTIFY_INFO CreateInfo, 
	Argus::Notify::FProcessNotifyPolicy& ProcessPolicy) noexcept
{
	const PCUNICODE_STRING ImageFileName = CreateInfo->FileOpenNameAvailable ? CreateInfo->ImageFileName : nullptr;
	const PCUNICODE_STRING CommandLine = CreateInfo->CommandLine;

	const FSecurityManager& SecurityManager = Context.GetSecurityManager();
	const uint32 RuleIndex = SecurityManager.Evaluate<Argus::Policy::EEventType::ProcessCreate>(ImageFileName, CommandLine);

	const bool bMatchRules = RuleIndex != static_cast<uint32>(INDEX_NONE);
	if (bMatchRules)
	{
		Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "info", "fastpath_match",
			"pid=%u rule_index=%u\n", HandleToULong(ProcessId), RuleIndex);

		ProcessPolicy.PolicyRole   = Argus::Policy::EPolicyRole::None;
		ProcessPolicy.PolicyStatus = Argus::Policy::EPolicyStatus::AccessBlocked;
		return;
	}

	FProcessCreateRules::ApplyRule(Context, Process, ProcessId, CreateInfo, ProcessPolicy);
}

void FProcessCallback::FProcessCreateRules::ApplyRule(
	FDriverContext& Context, 
	PEPROCESS Process, 
	HANDLE ProcessId, 
	PPS_CREATE_NOTIFY_INFO CreateInfo, 
	Argus::Notify::FProcessNotifyPolicy& ProcessPolicy) noexcept
{
	CORE_UNREFERENCED_PARAMETER(Process);

	PEPROCESS CreatorProcess = nullptr;
	const NTSTATUS LookupStatus = PsLookupProcessByProcessId(CreateInfo->CreatingThreadId.UniqueProcess, &CreatorProcess);
	if (!NT_SUCCESS(LookupStatus))
	{
		return;
	}

	auto& IsoProcessRegistry = Context.GetIsolationProcessRegistry();
	const bool bIsIsolationProcess = IsoProcessRegistry.IsIsolatedProcess(CreatorProcess);
	if (bIsIsolationProcess)
	{
		Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "AUDIT", "process.create_detect",
			"role=isolation creator_image=\"%.15s\" creator_pid=%lu child_pid=%lu\n",
			reinterpret_cast<const char*>(PsGetProcessImageFileName(CreatorProcess)),
			HandleToULong(PsGetProcessId(CreatorProcess)),
			HandleToULong(ProcessId)
		);

		ApplyIsolationProcessRule(Context, CreatorProcess, ProcessId, CreateInfo, ProcessPolicy);
	}

	ObDereferenceObject(CreatorProcess);
}

void FProcessCallback::FProcessCreateRules::ApplyIsolationProcessRule(
	FDriverContext& Context, 
	PEPROCESS CreatorProcess, 
	HANDLE ProcessId, 
	PPS_CREATE_NOTIFY_INFO CreateInfo,
	Argus::Notify::FProcessNotifyPolicy& ProcessPolicy) noexcept
{
	CORE_UNREFERENCED_PARAMETER(ProcessId);
	
	ProcessPolicy.PolicyRole = Argus::Policy::EPolicyRole::IsolatedProcess;

	EIsolationFlags Flags = EIsolationFlags::None;
	const bool bGetFlagsSucceed = Context.GetIsolationProcessRegistry().GetProcessFlags(CreatorProcess, Flags);
	if (bGetFlagsSucceed)
	{
		const uint32 CurrentFlags = static_cast<uint32>(Flags);
		const uint32 TargetFlags  = static_cast<uint32>(EIsolationFlags::DenyChildProcessCreation);
		const bool bIsDenyIsoProcess = (CurrentFlags & TargetFlags) != 0;
		if (bIsDenyIsoProcess)
		{
			ProcessPolicy.PolicyStatus = Argus::Policy::EPolicyStatus::AccessBlocked;
			CreateInfo->CreationStatus = STATUS_ACCESS_DENIED;
		}
	}
}

void FProcessCallback::FProcessCreateRules::ApplyProtectedProcessRule(FDriverContext& Context, PEPROCESS CreatorProcess, HANDLE ProcessId, PPS_CREATE_NOTIFY_INFO CreateInfo) noexcept
{
	CORE_UNREFERENCED_PARAMETER(Context);
	CORE_UNREFERENCED_PARAMETER(CreatorProcess);
	CORE_UNREFERENCED_PARAMETER(ProcessId);
	CORE_UNREFERENCED_PARAMETER(CreateInfo);
}
