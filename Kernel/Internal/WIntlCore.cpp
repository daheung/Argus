#include "Kernel/Internal/WIntlCore.h"
#include "Kernel/Internal/WIntlTypes.h"
#include "Kernel/Internal/Native/NtPlatform.h"
#include "Kernel/Private/Logging.h"
#include <stdint.h>

namespace
{
    #include "Kernel/Internal/WIntlModuleData.inl"

    constexpr FWIntlDynamicModuleDescriptor GInitialDynamicModules[] =
    {
        { 0, RTL_CONSTANT_STRING(L"ntoskrnl.exe"), false, 0, 0, 0 },
        { 1, RTL_CONSTANT_STRING(L"ntkrla57.exe"), false, 0, 0, 0 },
    };
}

void FWIntlDynamic::Init()
{
    FWIntlDynamicDataDescriptor Result{};
    KeEnterCriticalRegion();
    if (!ExAcquireResourceSharedLite(PsLoadedModuleResource, TRUE))
    {
        KeLeaveCriticalRegion();
        Argus::KernelLogging::Write(DPFLTR_ERROR_LEVEL, "ERROR", "wintl.module_list_lock_failed",
            "resource=PsLoadedModuleResource\n");
        return;
    }

    (void)DynamicModules.Empty();
    for (uint32 Index = 0; Index < ARRAYSIZE(GInitialDynamicModules); ++Index)
    {
        FWIntlDynamicModuleDescriptor DynamicModule = GInitialDynamicModules[Index];

        PLIST_ENTRY Link = PsLoadedModuleList->Flink;
        for (; Link != PsLoadedModuleList; Link = Link->Flink)
        {
            PKLDR_DATA_TABLE_ENTRY Entry = CONTAINING_RECORD(Link, KLDR_DATA_TABLE_ENTRY, InLoadOrderLinks);
            if (!RtlEqualUnicodeString(&Entry->BaseDllName, &DynamicModule.Name, TRUE))
            {
                continue;
            }

            __try
            {
                UWIntlImageNtHeaders ImageHeader;
                NTSTATUS Status = Argus::WIntl::ImageNtHeader(Entry->DllBase, Entry->SizeOfImage, &ImageHeader);
                if (!NT_SUCCESS(Status))
                {
                    Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "wintl.image_header_failed",
                        "module=%wZ status=0x%08X\n", &GInitialDynamicModules[Index].Name, static_cast<ULONG>(Status));
                    break;
                }

                DynamicModule.Machine       = ImageHeader.Headers->FileHeader.Machine;
                DynamicModule.TimeDateStamp = ImageHeader.Headers->FileHeader.TimeDateStamp;
                if (RTL_CONTAINS_FIELD(&ImageHeader.Headers->OptionalHeader, ImageHeader.Headers->FileHeader.SizeOfOptionalHeader, SizeOfImage))
                {
                    DynamicModule.SizeOfImage = ImageHeader.Headers->OptionalHeader.SizeOfImage;
                    DynamicModule.Valid       = TRUE;
                }

                const auto ModuleIndex = DynamicModules.Push(MoveTempIfPossible(DynamicModule));
                if (ModuleIndex != INDEX_NONE)
                {
                    const auto& ModuleRef = DynamicModules[ModuleIndex];
                    Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "INFO", "wintl.module_added",
                        "module=%wZ index=%d valid=%u machine=0x%04X timestamp=0x%08lX size=%lu\n",
                        &ModuleRef.Name, ModuleIndex, static_cast<unsigned>(ModuleRef.Valid),
                        static_cast<unsigned>(ModuleRef.Machine), ModuleRef.TimeDateStamp, ModuleRef.SizeOfImage);
                }
                else
                {
                    Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "wintl.module_push_failed",
                        "module=%wZ count=%d\n", &GInitialDynamicModules[Index].Name, DynamicModules.Num());
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                Argus::KernelLogging::Write(DPFLTR_WARNING_LEVEL, "WARN", "wintl.module_inspection_exception",
                    "module=%wZ code=0x%08X\n", &GInitialDynamicModules[Index].Name, static_cast<ULONG>(GetExceptionCode()));
            }

            break;
        }
        if (Link == PsLoadedModuleList)
        {
            Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "INFO", "wintl.module_not_found",
                "module=%wZ\n", &GInitialDynamicModules[Index].Name);
        }
    }

    ExReleaseResourceLite(PsLoadedModuleResource);
    KeLeaveCriticalRegion();

    for (int32 Index = 0; Index < DynamicModules.Num(); ++Index)
    {
        const auto& Module = DynamicModules[Index];
        if (!Module.Valid)
        {
            Result.Status = STATUS_INVALID_IMAGE_FORMAT;
            continue;
        }

        // The candidates are collected in preference order. Resolve only the active image.
        Result.Status = STATUS_REVISION_MISMATCH;
        for (const auto& Record : ModuleRecords)
        {
            // Require an exact match on module class, machine, PE timestamp, and image size before applying build-specific field offsets.
            if (Record.Class == Module.Class && Record.Machine == Module.Machine &&
                Record.TimeDateStamp == Module.TimeDateStamp && Record.SizeOfImage == Module.SizeOfImage)
            {
                for (const auto& Field : KernelConfig)
                {
                    Result.*Field.Member = Field.Values[Record.ConfigIndex];
                }
                Result.Status = STATUS_SUCCESS;
                break;
            }
        }
        Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "INFO", "wintl.record_lookup",
            "module=%wZ matched=%u\n", &Module.Name, static_cast<unsigned>(NT_SUCCESS(Result.Status)));
        break;
    }
    DynamicDataDescriptor = Result;

    unsigned Supported = 0;
    for (const auto& Field : KernelConfig)
    {
        if (Result.*Field.Member != FWIntlDynamicDataDescriptor::UnsupportedField)
        {
            ++Supported;
        }
    }
    Argus::KernelLogging::Write(DPFLTR_INFO_LEVEL, "INFO", "wintl.descriptor",
        "status=0x%08lX supported=%u total=%u "
        "KtReadOperationCount=0x%04X KtWriteOperationCount=0x%04X KtOtherOperationCount=0x%04X "
        "KtReadTransferCount=0x%04X KtWriteTransferCount=0x%04X KtOtherTransferCount=0x%04X\n",
        static_cast<ULONG>(Result.Status), Supported, static_cast<unsigned>(ARRAYSIZE(KernelConfig)),
        static_cast<unsigned>(Result.KtReadOperationCount), static_cast<unsigned>(Result.KtWriteOperationCount),
        static_cast<unsigned>(Result.KtOtherOperationCount), static_cast<unsigned>(Result.KtReadTransferCount),
        static_cast<unsigned>(Result.KtWriteTransferCount), static_cast<unsigned>(Result.KtOtherTransferCount));
}

NTSTATUS FWIntlDynamic::ReferenceProcessHandleTableFrom(PEPROCESS InProcess, PHANDLE_TABLE* OutHandleTable) noexcept
{
    *OutHandleTable = nullptr;

    NTSTATUS Status = PsAcquireProcessExitSynchronization(InProcess);
    if (!NT_SUCCESS(Status))
    {
        return Status;
    }

    PHANDLE_TABLE HandleTable = *(PHANDLE_TABLE*)Add2Ptr(InProcess, DynamicDataDescriptor.EpObjectTable);
    if (HandleTable == nullptr)
    {
        PsReleaseProcessExitSynchronization(InProcess);
        return STATUS_NOT_FOUND;
    }

    *OutHandleTable = HandleTable;
    return STATUS_SUCCESS;
}

void FWIntlDynamic::DereferenceProcessHandleTableFrom(PEPROCESS InProcess) noexcept
{
    PsReleaseProcessExitSynchronization(InProcess);
}
