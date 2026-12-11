#include "Kernel/Private/Callback/ProcessCallback.h"
#include "Kernel/Private/DriverContext.h"

void FProcessCallback::OnProcessCreateNotify(PEPROCESS Process, HANDLE ProcessId, PPS_CREATE_NOTIFY_INFO CreateInfo, Argus::Notify::FProcessNotifyPolicy& OutProcessPolicy)
{
	CORE_CHECK(GDriverContext != nullptr);
	PEPROCESS Creator = nullptr;
	const NTSTATUS Status = PsLookupProcessByProcessId(CreateInfo->CreatingThreadId.UniqueProcess, &Creator);

	FSecurityProcessCreateView View{};
	View.Actor				  = FSecurityProcessView::FromObject(NT_SUCCESS(Status) ? Creator : nullptr);
	View.Actor.ProcessId	  = HandleToULong(CreateInfo->CreatingThreadId.UniqueProcess);
	View.Child					  = FSecurityProcessView::FromObject(Process);
	View.Child.ProcessId		  = HandleToULong(ProcessId);
	View.ImagePath				  = CreateInfo->ImageFileName;
	View.bExactImagePathAvailable = CreateInfo->FileOpenNameAvailable && View.ImagePath != nullptr;
	View.CommandLine			  = CreateInfo->CommandLine;

	GDriverContext->GetSecurityManager().Execute(View, CreateInfo->CreationStatus, OutProcessPolicy);

	if (NT_SUCCESS(Status))
	{
		ObDereferenceObject(Creator);
	}
}

void FProcessCallback::OnProcessExitNotify(PEPROCESS Process, HANDLE ProcessId)
{
	FSecurityProcessExitView View{FSecurityProcessView::FromObject(Process)};
	View.Exiting.ProcessId = HandleToULong(ProcessId);
	GDriverContext->GetSecurityManager().Execute(View);
}
