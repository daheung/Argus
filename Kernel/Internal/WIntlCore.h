#pragma once
#include "Core/Public/Templates/Template.h"
#include "Core/Public/Math/NumericLimits.h"
#include "Kernel/Internal/WIntlTypes.h"
#include "Kernel/Internal/WIntlUtils.h"
#include "Kernel/Public/Containers/KrnlArray.h"
#include "Kernel/Public/Containers/KrnlContainerForward.h"

struct FWIntlDynamicDataDescriptor
{
public:
    // The configuration table reserves 0xFFFF for unsupported fields. Zero is a valid field value.
    static constexpr uint16 UnsupportedField = TNumericLimits<uint16>::Max();

public:
    NTSTATUS Status = STATUS_NOT_FOUND;
    uint16 EgeGuid = UnsupportedField;                      // dt nt!_ETW_GUID_ENTRY Guid
    uint16 EpObjectTable = UnsupportedField;                // dt nt!_EPROCESS ObjectTable
    uint16 EreGuidEntry = UnsupportedField;                 // dt nt!_ETW_REG_ENTRY GuidEntry
    uint16 HtHandleContentionEvent = UnsupportedField;      // dt nt!_HANDLE_TABLE HandleContentionEvent
    uint16 OtName = UnsupportedField;                       // dt nt!_OBJECT_TYPE Name
    uint16 OtIndex = UnsupportedField;                      // dt nt!_OBJECT_TYPE Index
    uint16 ObDecodeShift = UnsupportedField;                // dt nt!_HANDLE_TABLE_ENTRY ObjectPointerBits
    uint16 ObAttributesShift = UnsupportedField;            // dt nt!_HANDLE_TABLE_ENTRY Attributes
    uint16 AlpcCommunicationInfo = UnsupportedField;        // dt nt!_ALPC_PORT CommunicationInfo
    uint16 AlpcOwnerProcess = UnsupportedField;             // dt nt!_ALPC_PORT OwnerProcess
    uint16 AlpcConnectionPort = UnsupportedField;           // dt nt!_ALPC_COMMUNICATION_INFO ConnectionPort
    uint16 AlpcServerCommunicationPort = UnsupportedField;  // dt nt!_ALPC_COMMUNICATION_INFO ServerCommunicationPort
    uint16 AlpcClientCommunicationPort = UnsupportedField;  // dt nt!_ALPC_COMMUNICATION_INFO ClientCommunicationPort
    uint16 AlpcHandleTable = UnsupportedField;              // dt nt!_ALPC_COMMUNICATION_INFO HandleTable
    uint16 AlpcHandleTableLock = UnsupportedField;          // dt nt!_ALPC_HANDLE_TABLE Lock
    uint16 AlpcAttributes = UnsupportedField;               // dt nt!_ALPC_PORT PortAttributes
    uint16 AlpcAttributesFlags = UnsupportedField;          // dt nt!_ALPC_PORT_ATTRIBUTES Flags
    uint16 AlpcPortContext = UnsupportedField;              // dt nt!_ALPC_PORT PortContext
    uint16 AlpcPortObjectLock = UnsupportedField;           // dt nt!_ALPC_PORT PortObjectLock
    uint16 AlpcSequenceNo = UnsupportedField;               // dt nt!_ALPC_PORT SequenceNo
    uint16 AlpcState = UnsupportedField;                    // dt nt!_ALPC_PORT u1.State
    uint16 KtInitialStack = UnsupportedField;               // dt nt!_KTHREAD InitialStack
    uint16 KtStackLimit = UnsupportedField;                 // dt nt!_KTHREAD StackLimit
    uint16 KtStackBase = UnsupportedField;                  // dt nt!_KTHREAD StackBase
    uint16 KtKernelStack = UnsupportedField;                // dt nt!_KTHREAD KernelStack
    uint16 KtReadOperationCount = UnsupportedField;         // dt nt!_KTHREAD ReadOperationCount
    uint16 KtWriteOperationCount = UnsupportedField;        // dt nt!_KTHREAD WriteOperationCount
    uint16 KtOtherOperationCount = UnsupportedField;        // dt nt!_KTHREAD OtherOperationCount
    uint16 KtReadTransferCount = UnsupportedField;          // dt nt!_KTHREAD ReadTransferCount
    uint16 KtWriteTransferCount = UnsupportedField;         // dt nt!_KTHREAD WriteTransferCount
    uint16 KtOtherTransferCount = UnsupportedField;         // dt nt!_KTHREAD OtherTransferCount
    uint16 MmSectionControlArea = UnsupportedField;         // dt nt!_SECTION u1.ControlArea
    uint16 MmControlAreaListHead = UnsupportedField;        // dt nt!_CONTROL_AREA ListHead
    uint16 MmControlAreaLock = UnsupportedField;            // dt nt!_CONTROL_AREA ControlAreaLock
    uint16 EpSectionObject = UnsupportedField;              // dt nt!_EPROCESS SectionObject
};

class FWIntlDynamic
{
public:
	void Init();

    const FWIntlDynamicDataDescriptor& GetDynamicDataDescriptor() const noexcept
    {
        return DynamicDataDescriptor;
    }

private:
    NTSTATUS ReferenceProcessHandleTableFrom(PEPROCESS InProcess, PHANDLE_TABLE* OutHandleTable) noexcept;

    void DereferenceProcessHandleTableFrom(PEPROCESS InProcess) noexcept;

public:
    /**
     * @brief Enumerates handles owned by InProcess and invokes Callback for each handle visited.
     * @param InProcess Process whose handle table is enumerated.
     * @param Callback Called as Callback(PHANDLE_TABLE_ENTRY, PHANDLE_TABLE, HANDLE, Args...). Return TRUE to stop or FALSE to continue.
     * @param Args Additional arguments passed to each callback invocation.
     * @return Status from referencing the process handle table. An early stop preserves that status.
     */
    template <typename CallbackType, typename... ArgsType>
    NTSTATUS EnumerateProcessHandles(PEPROCESS InProcess, CallbackType&& Callback, ArgsType&&... Args) noexcept
    {
        if (DynamicDataDescriptor.EpObjectTable == FWIntlDynamicDataDescriptor::UnsupportedField ||
            DynamicDataDescriptor.HtHandleContentionEvent == FWIntlDynamicDataDescriptor::UnsupportedField ||
            DynamicDataDescriptor.ObDecodeShift == FWIntlDynamicDataDescriptor::UnsupportedField)
        {
            return STATUS_NOT_SUPPORTED;
        }

        PHANDLE_TABLE HandleTable = nullptr;
        NTSTATUS Status = this->ReferenceProcessHandleTableFrom(InProcess, &HandleTable);
        if (!NT_SUCCESS(Status))
        {
            return Status;
        }

        auto VisitHandle = [&](PHANDLE_TABLE InHandleTable, PHANDLE_TABLE_ENTRY InOutHandleTableEntry, HANDLE InHandle) -> BOOLEAN
        {
            const BOOLEAN Stop = ::Invoke(Callback, InOutHandleTableEntry, InHandleTable, InHandle, Args...);

            // ExEnumHandleTable passes a locked entry, including on the final callback.
            InterlockedExchangeAdd64(reinterpret_cast<volatile LONG64*>(&InOutHandleTableEntry->Value), 1);
            
            auto* ContentionEvent = static_cast<PEX_PUSH_LOCK>(Add2Ptr(InHandleTable, DynamicDataDescriptor.HtHandleContentionEvent));
            if (*reinterpret_cast<volatile ULONG_PTR*>(ContentionEvent))
            {
                ExfUnblockPushLock(ContentionEvent, nullptr);
            }

            return Stop;
        };

        PEX_ENUM_HANDLE_CALLBACK EnumCallback = [](PHANDLE_TABLE Table, PHANDLE_TABLE_ENTRY Entry, HANDLE Handle, PVOID Context) -> BOOLEAN
        {
            return (*static_cast<decltype(VisitHandle)*>(Context))(Table, Entry, Handle);
        };
        ExEnumHandleTable(HandleTable, EnumCallback, &VisitHandle, nullptr);

        DereferenceProcessHandleTableFrom(InProcess);
        return Status;
    }

private:
	TInlinePageArray<2, FWIntlDynamicModuleDescriptor> DynamicModules;
    FWIntlDynamicDataDescriptor DynamicDataDescriptor;
};
