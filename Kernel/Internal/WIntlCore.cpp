#include "Kernel/Internal/WIntlCore.h"
#include "Kernel/Internal/WIntlTypes.h"
#include "Kernel/Internal/Native/NtPlatform.h"
#include "Kernel/Public/Logging/KernelLog.h"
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
        ARGUS_LOG(LogWIntl, Error,
            "Module list lock failed Resource=PsLoadedModuleResource");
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
                    ARGUS_LOG(LogWIntl, Warning,
                        "Image header query failed Module=\"%wZ\" Status=0x%08X", &GInitialDynamicModules[Index].Name, static_cast<ULONG>(Status));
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
                    ARGUS_LOG(LogWIntl, Log, "Module added Name=\"%wZ\"", &ModuleRef.Name);
                    ARGUS_LOG(LogWIntl, Log, "  Index=%d Valid=%s Machine=0x%04X",
                        ModuleIndex, ModuleRef.Valid ? "True" : "False", static_cast<unsigned>(ModuleRef.Machine));
                    ARGUS_LOG(LogWIntl, Log, "  Timestamp=0x%08lX Size=%lu", ModuleRef.TimeDateStamp, ModuleRef.SizeOfImage);
                }
                else
                {
                    ARGUS_LOG(LogWIntl, Warning,
                        "Module insertion failed Module=\"%wZ\" Count=%d", &GInitialDynamicModules[Index].Name, DynamicModules.Num());
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                ARGUS_LOG(LogWIntl, Warning,
                    "Module inspection exception Module=\"%wZ\" Code=0x%08X", &GInitialDynamicModules[Index].Name, static_cast<ULONG>(GetExceptionCode()));
            }

            break;
        }
        if (Link == PsLoadedModuleList)
        {
            ARGUS_LOG(LogWIntl, Log,
                "Module not found Name=\"%wZ\"", &GInitialDynamicModules[Index].Name);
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
        ARGUS_LOG(LogWIntl, Log,
            "Record lookup Module=\"%wZ\" Matched=%s", &Module.Name, NT_SUCCESS(Result.Status) ? "True" : "False");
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
    ARGUS_LOG(LogWIntl, Log, "Dynamic descriptor %s", NT_SUCCESS(Result.Status) ? "initialized" : "unavailable");
    ARGUS_LOG(LogWIntl, Log, "  Status=0x%08lX Supported=%u Total=%u",
        static_cast<ULONG>(Result.Status), Supported, static_cast<unsigned>(ARRAYSIZE(KernelConfig)));
    ARGUS_LOG(LogWIntl, Log, "  OperationCount Read=0x%04X Write=0x%04X Other=0x%04X",
        static_cast<unsigned>(Result.KtReadOperationCount), static_cast<unsigned>(Result.KtWriteOperationCount),
        static_cast<unsigned>(Result.KtOtherOperationCount));
    ARGUS_LOG(LogWIntl, Log, "  TransferCount Read=0x%04X Write=0x%04X Other=0x%04X",
        static_cast<unsigned>(Result.KtReadTransferCount), static_cast<unsigned>(Result.KtWriteTransferCount),
        static_cast<unsigned>(Result.KtOtherTransferCount));
}

NTSTATUS FWIntlDynamic::ReferenceProcessHandleTableFrom(PEPROCESS InProcess, PHANDLE_TABLE* OutHandleTable) noexcept
{
    *OutHandleTable = nullptr;
    if (DynamicDataDescriptor.EpObjectTable == FWIntlDynamicDataDescriptor::UnsupportedField)
    {
        return STATUS_NOINTERFACE;
    }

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
