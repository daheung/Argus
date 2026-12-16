#include "Kernel/Private/Minifilter/Volume/Volume.h"
#include "Kernel/Public/Logging/KernelLog.h"
#include <mountmgr.h>
#include <ioevent.h>
#include <ntstrsafe.h>

namespace
{
	constexpr ULONG VolumeGuidTag	 = 'gVrA';
	constexpr ULONG VolumeNameTag	 = 'nVrA';
	constexpr ULONG MountQueryTag    = 'mVrA';
	constexpr USHORT GuidTextChars = 38; // {xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}

	// Views borrow the IOCTL buffer and never escape the worker.
	struct FMountPoints
	{
		TPageArray<uint8> Buffer;
		FStringView Devices[26];

	public:
		FMountPoints() noexcept
			: Buffer(MountQueryTag)
			, Devices()
		{
		}
	};

	/**
	 * @brief Captures the NT device name of a volume and appends a trailing backslash if needed.
	 * @param Volume Filter Manager volume whose device name to query.
	 * @param OutDeviceRoot Receives an owned copy of the device root on success. Unchanged on failure.
	 * @return STATUS_SUCCESS on capture, STATUS_INVALID_PARAMETER for a null volume,
	 *         STATUS_INVALID_DEVICE_STATE for invalid IRQL, STATUS_INVALID_BUFFER_SIZE for an invalid name size,
	 *         STATUS_INSUFFICIENT_RESOURCES on allocation failure, or the error returned by FltGetVolumeName.
	 * @pre Call at IRQL <= APC_LEVEL.
	 * @note Check the return status before using OutDeviceRoot. A failed capture preserves its previous value.
	 */
	_IRQL_requires_max_(APC_LEVEL)
	NODISCARD NTSTATUS CaptureDeviceRoot(PFLT_VOLUME Volume, FString<EPoolType::NonPaged>& OutDeviceRoot) noexcept
	{
		if (Volume == nullptr)
		{
			return STATUS_INVALID_PARAMETER;
		}
		if (KeGetCurrentIrql() > APC_LEVEL)
		{
			return STATUS_INVALID_DEVICE_STATE;
		}

		ULONG RequiredBytes = 0;
		const NTSTATUS FirstStatus = FltGetVolumeName(Volume, nullptr, &RequiredBytes);
		if (FirstStatus != STATUS_BUFFER_TOO_SMALL)
		{
			return NT_SUCCESS(FirstStatus) 
				? STATUS_INVALID_BUFFER_SIZE : FirstStatus;
		}
		if (RequiredBytes == 0 || RequiredBytes > TNumericLimits<uint16>::Max() || RequiredBytes % sizeof(WCHAR) != 0)
		{
			return STATUS_INVALID_BUFFER_SIZE;
		}

		PWCH Buffer = static_cast<PWCH>(ExAllocatePool2(POOL_FLAG_PAGED, static_cast<size_t>(RequiredBytes) + sizeof(WCHAR), VolumeNameTag));
		if (Buffer == nullptr)
		{
			return STATUS_INSUFFICIENT_RESOURCES;
		}

		UNICODE_STRING Name{};
		Name.Buffer		   = Buffer;
		Name.MaximumLength = static_cast<USHORT>(RequiredBytes);

		const NTSTATUS SecondStatus = FltGetVolumeName(Volume, &Name, nullptr);
		if (!NT_SUCCESS(SecondStatus))
		{
			ExFreePoolWithTag(Buffer, VolumeNameTag);
			return SecondStatus;
		}

		if (Name.Length == 0 || Name.Length > Name.MaximumLength || Name.Length % sizeof(WCHAR) != 0)
		{
			ExFreePoolWithTag(Buffer, VolumeNameTag);
			return STATUS_INVALID_BUFFER_SIZE;
		}

		int32 CharacterCount = Name.Length / sizeof(WCHAR);
		if (Buffer[CharacterCount - 1] != L'\\')
		{
			Buffer[CharacterCount++] = L'\\';
		}

		const bool bInitSucceed = OutDeviceRoot.InitializeWithLength(Buffer, CharacterCount);
		if (!bInitSucceed)
		{
			ExFreePoolWithTag(Buffer, VolumeNameTag);
			return STATUS_INSUFFICIENT_RESOURCES;
		}

		ExFreePoolWithTag(Buffer, VolumeNameTag);
		return STATUS_SUCCESS;
	}

	/**
	 * @brief Parses a Mount Manager response and indexes device names by drive letter (A through Z).
	 * @param Result Contains the response in Buffer and receives device name views in Devices, starting at index 0 for A.
	 * @param ReturnedBytes Number of bytes returned by IOCTL_MOUNTMGR_QUERY_POINTS.
	 * @return STATUS_SUCCESS even if no drive letters are present, or STATUS_INVALID_BUFFER_SIZE
	 *         if the header, entry count, or a referenced string fails validation.
	 * @pre Call at IRQL <= APC_LEVEL with an empty Devices array and at least ReturnedBytes of data in Buffer.
	 * @note The views borrow Result.Buffer. Keep it alive and unchanged while using them.
	 *       Discard the index on failure because some slots may already have been written.
	 */
	_IRQL_requires_max_(APC_LEVEL)
	NTSTATUS IndexDriveLetters(FMountPoints& Result, ULONG ReturnedBytes) noexcept
	{
		auto* Points = reinterpret_cast<PMOUNTMGR_MOUNT_POINTS>(Result.Buffer.GetData());
		const ULONG HeaderBytes = FIELD_OFFSET(MOUNTMGR_MOUNT_POINTS, MountPoints);
		if (ReturnedBytes < HeaderBytes || Points->Size < HeaderBytes || Points->Size > ReturnedBytes ||
			Points->NumberOfMountPoints > (Points->Size - HeaderBytes) / sizeof(MOUNTMGR_MOUNT_POINT))
		{
			return STATUS_INVALID_BUFFER_SIZE;
		}

		const ULONG NamesOffset = HeaderBytes + Points->NumberOfMountPoints * sizeof(MOUNTMGR_MOUNT_POINT);
		for (ULONG Index = 0; Index < Points->NumberOfMountPoints; ++Index)
		{
			const auto& Point = Points->MountPoints[Index];
			const ULONG Offset  = Point.SymbolicLinkNameOffset;
			const USHORT Length = Point.SymbolicLinkNameLength;
			if (Length == 0)
			{
				continue;
			}
			if (Offset < NamesOffset || Offset > Points->Size || Length > Points->Size - Offset ||
				Offset % sizeof(WCHAR) != 0 || Length % sizeof(WCHAR) != 0)
			{
				return STATUS_INVALID_BUFFER_SIZE;
			}

			UNICODE_STRING SymbolicLinkName{};
			SymbolicLinkName.Buffer = reinterpret_cast<PWCH>(reinterpret_cast<PUCHAR>(Points) + Offset);
			SymbolicLinkName.Length = Length;
			SymbolicLinkName.MaximumLength = Length;

			const bool bIsDriveLetter = MOUNTMGR_IS_DRIVE_LETTER(&SymbolicLinkName);
			if (bIsDriveLetter)
			{
				const ULONG DeviceOffset = Point.DeviceNameOffset;
				const USHORT DeviceLength = Point.DeviceNameLength;
				if (DeviceLength == 0 || DeviceOffset < NamesOffset || DeviceOffset > Points->Size ||
					DeviceLength > Points->Size - DeviceOffset || DeviceOffset % sizeof(WCHAR) != 0 ||
					DeviceLength % sizeof(WCHAR) != 0)
				{
					return STATUS_INVALID_BUFFER_SIZE;
				}

				const auto* Name = reinterpret_cast<const WCHAR*>(reinterpret_cast<const UCHAR*>(Points) + DeviceOffset);
				const ULONG IndexOfLetter = SymbolicLinkName.Buffer[12] - L'A';
				Result.Devices[IndexOfLetter] = FStringView(Name, DeviceLength / sizeof(WCHAR));
			}
		}
		return STATUS_SUCCESS;
	}

	/**
	 * @brief Selects the alphabetically first drive letter matching the device name, ignoring case.
	 * @param Points Drive-letter index backed by a valid Mount Manager response buffer.
	 * @param DeviceName NT device name without a trailing backslash.
	 * @param OutDriveRoot Receives the DOS drive root on success. Unchanged on failure.
	 * @return STATUS_SUCCESS on a match, STATUS_NOT_FOUND if no letter matches,
	 *         STATUS_INVALID_PARAMETER for an empty name, or STATUS_INSUFFICIENT_RESOURCES if copying fails.
	 * @pre Call at IRQL <= APC_LEVEL.
	 */
	_IRQL_requires_max_(APC_LEVEL)
	NTSTATUS SelectMountManagerDriveRoot(const FMountPoints& Points, FStringView DeviceName, FString<EPoolType::NonPaged>& OutDriveRoot) noexcept
	{
		if (DeviceName.IsEmpty())
		{
			return STATUS_INVALID_PARAMETER;
		}

		// Keep the first letter alphabetically for this device only.
		for (ULONG Index = 0; Index < RTL_NUMBER_OF(Points.Devices); ++Index)
		{
			if (Points.Devices[Index].Equals(DeviceName, ESearchCase::IgnoreCase))
			{
				const WCHAR Root[]{ static_cast<WCHAR>(L'A' + Index), L':', L'\\', L'\0' };
				return OutDriveRoot.InitializeWithLength(Root, 3) 
					? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
			}
		}
		return STATUS_NOT_FOUND;
	}

	/**
	 * @brief Queries Mount Manager and indexes device names by drive letter (A through Z).
	 * @param DeviceName NT device name without a trailing backslash, or an empty view to query all mounted devices.
	 * @param Result Receives the response buffer and drive-letter index. Ignore its contents on failure.
	 * @return STATUS_SUCCESS even if no drive letter is assigned, or an error from validation,
	 *         memory allocation, or the Mount Manager request.
	 * @pre Call at PASSIVE_LEVEL outside critical and guarded regions with special kernel APCs enabled.
	 * @pre Pass a freshly initialized Result. The query only writes slots for returned drive letters.
	 * @note Result.Devices contains views into Result.Buffer. Keep the buffer alive and unchanged while using them.
	 */
	_IRQL_requires_max_(PASSIVE_LEVEL)
	_Requires_lock_not_held_(_Global_critical_region_)
	NTSTATUS QueryMountPoints(FStringView DeviceName, FMountPoints& Result) noexcept
	{
		auto& Output = Result.Buffer;
		if (DeviceName.Len() > MAXUSHORT / sizeof(WCHAR))
		{
			return STATUS_INVALID_BUFFER_SIZE;
		}
		if (KeGetCurrentIrql() != PASSIVE_LEVEL)
		{
			return STATUS_INVALID_DEVICE_STATE;
		}
		if (KeAreAllApcsDisabled())
		{
			return STATUS_INVALID_DEVICE_STATE;
		}

		const USHORT NameBytes = static_cast<USHORT>(DeviceName.Len() * sizeof(WCHAR));
		const ULONG InputBytes = sizeof(MOUNTMGR_MOUNT_POINT) + NameBytes;
		TPageArray<uint8> Input{ MountQueryTag };
		if (!Input.SetNumUninitialized(static_cast<int32>(InputBytes)))
		{
			return STATUS_INSUFFICIENT_RESOURCES;
		}

		auto* Request = reinterpret_cast<PMOUNTMGR_MOUNT_POINT>(Input.GetData());
		ConstructItem<MOUNTMGR_MOUNT_POINT>(Request);

		if (NameBytes != 0)
		{
			Request->DeviceNameOffset = sizeof(MOUNTMGR_MOUNT_POINT);
			Request->DeviceNameLength = NameBytes;
			RtlCopyMemory(Input.GetData() + Request->DeviceNameOffset, DeviceName.GetData(), NameBytes);
		}

		UNICODE_STRING ManagerName = RTL_CONSTANT_STRING(MOUNTMGR_DEVICE_NAME);
		OBJECT_ATTRIBUTES Attributes{};
		InitializeObjectAttributes(&Attributes, &ManagerName, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, nullptr, nullptr);

		HANDLE Manager = nullptr;
		IO_STATUS_BLOCK IoStatus{};
		NTSTATUS Status = ZwOpenFile(&Manager, SYNCHRONIZE, &Attributes, &IoStatus, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_SYNCHRONOUS_IO_NONALERT);
		if (!NT_SUCCESS(Status))
		{
			return Status;
		}

		constexpr ULONG MaxOutputBytes = 1024 * 1024;
		ULONG OutputBytes = DeviceName.IsEmpty() ? 4096 : 1024;
		for (ULONG Attempt = 0; Attempt < 4; ++Attempt)
		{
			if (!Output.SetNumUninitialized(static_cast<int32>(OutputBytes)))
			{
				Status = STATUS_INSUFFICIENT_RESOURCES;
				break;
			}

			IoStatus = {};
			Status = ZwDeviceIoControlFile(Manager, nullptr, nullptr, nullptr, &IoStatus, IOCTL_MOUNTMGR_QUERY_POINTS, Request, InputBytes, Output.GetData(), OutputBytes);
			if (Status != STATUS_SUCCESS && Status != STATUS_BUFFER_OVERFLOW)
			{
				break;
			}

			auto* Points = reinterpret_cast<PMOUNTMGR_MOUNT_POINTS>(Output.GetData());
			if (IoStatus.Information > OutputBytes || IoStatus.Information < sizeof(Points->Size))
			{
				Status = STATUS_INVALID_BUFFER_SIZE;
				break;
			}
			if (Status == STATUS_SUCCESS)
			{
				Status = IndexDriveLetters(Result, static_cast<ULONG>(IoStatus.Information));
				break;
			}

			// A mount point can be added between the sizing request and the retry.
			if (Points->Size <= OutputBytes || Points->Size > MaxOutputBytes)
			{
				Status = STATUS_INVALID_BUFFER_SIZE;
				break;
			}
			OutputBytes = Points->Size;
		}

		ZwClose(Manager);
		return Status;
	}

	/**
	 * @brief Resolves a device's drive root using the initial index or a device-specific Mount Manager query.
	 * @param DeviceName NT device name without a trailing backslash.
	 * @param InitialPoints Optional initial drive-letter index. Pass null to query this device.
	 * @param OutDriveRoot Receives the DOS drive root on success. Pass an empty string to represent an unassigned letter.
	 * @param bResolved True if the lookup found a letter or confirmed that none matched. False on query or copy failure.
	 * @return STATUS_SUCCESS for a match, STATUS_NOT_FOUND for no match, STATUS_OBJECT_NAME_NOT_FOUND
	 *         for an empty device name, or the error returned by the query or string copy.
	 * @pre Call at PASSIVE_LEVEL. When InitialPoints is null, call outside critical and guarded regions with special kernel APCs enabled.
	 * @note Replace the cached root only when bResolved is true. A failed query can also return STATUS_NOT_FOUND.
	 */
	_IRQL_requires_max_(PASSIVE_LEVEL)
	NTSTATUS ResolveDriveRoot(FStringView DeviceName, const FMountPoints* InitialPoints, FString<EPoolType::NonPaged>& OutDriveRoot, bool& bResolved) noexcept
	{
		bResolved = false;
		if (DeviceName.IsEmpty())
		{
			return STATUS_OBJECT_NAME_NOT_FOUND;
		}

		FMountPoints LocalPoints{};
		if (!InitialPoints)
		{
			const NTSTATUS Status = QueryMountPoints(DeviceName, LocalPoints);
			if (!NT_SUCCESS(Status))
			{
				return Status;
			}
			InitialPoints = &LocalPoints;
		}

		const NTSTATUS Status = SelectMountManagerDriveRoot(*InitialPoints, DeviceName, OutDriveRoot);
		// Only a completed lookup can establish that the previous letter is gone.
		bResolved = NT_SUCCESS(Status) || Status == STATUS_NOT_FOUND;
		return Status;
	}

	/**
	 * @brief Queries the volume's disk device for partition information using IOCTL_DISK_GET_PARTITION_INFO_EX.
	 * @param Volume Filter Manager volume whose underlying disk device to query.
	 * @param Info Receives the partition information on success. Ignore its contents on failure.
	 * @return STATUS_SUCCESS on success, STATUS_INVALID_DEVICE_STATE for an invalid IRQL or APC state,
	 *         STATUS_INSUFFICIENT_RESOURCES if IRP allocation fails, STATUS_INVALID_BUFFER_SIZE for a short response,
	 *         or the failure status from the device lookup or I/O request.
	 * @pre Call at PASSIVE_LEVEL outside critical and guarded regions with special kernel APCs enabled.
	 * @note Waits for completion if the device returns STATUS_PENDING.
	 */
	_IRQL_requires_max_(PASSIVE_LEVEL)
	_Requires_lock_not_held_(_Global_critical_region_)
	NTSTATUS QueryPartitionInformation(PFLT_VOLUME Volume, PARTITION_INFORMATION_EX& Info) noexcept
	{
		if (KeGetCurrentIrql() != PASSIVE_LEVEL)
		{
			return STATUS_INVALID_DEVICE_STATE;
		}
		if (KeAreAllApcsDisabled())
		{
			return STATUS_INVALID_DEVICE_STATE;
		}

		PDEVICE_OBJECT Device = nullptr;
		NTSTATUS Status = FltGetDiskDeviceObject(Volume, &Device);
		if (!NT_SUCCESS(Status))
		{
			return Status;
		}

		KEVENT Event;
		KeInitializeEvent(&Event, NotificationEvent, FALSE);
		IO_STATUS_BLOCK IoStatus{};
		PIRP Irp = IoBuildDeviceIoControlRequest(IOCTL_DISK_GET_PARTITION_INFO_EX, Device, nullptr, 0, &Info, sizeof(Info), FALSE, &Event, &IoStatus);
		if (Irp == nullptr)
		{
			ObDereferenceObject(Device);
			return STATUS_INSUFFICIENT_RESOURCES;
		}

		Status = IoCallDriver(Device, Irp);
		if (Status == STATUS_PENDING)
		{
			KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, nullptr);
			Status = IoStatus.Status;
		}
		ObDereferenceObject(Device);
		if (NT_SUCCESS(Status) && IoStatus.Information < sizeof(Info))
		{
			return STATUS_INVALID_BUFFER_SIZE;
		}
		return Status;
	}

	_IRQL_requires_max_(HIGH_LEVEL)
	EVolumePartitionType ClassifyPartition(const PARTITION_INFORMATION_EX& Info) noexcept
	{
		if (Info.PartitionStyle == PARTITION_STYLE_GPT)
		{
			const GUID& Type = Info.Gpt.PartitionType;
			if (IsEqualGUID(Type, PARTITION_BASIC_DATA_GUID))    return EVolumePartitionType::BasicData;
			if (IsEqualGUID(Type, PARTITION_SYSTEM_GUID))        return EVolumePartitionType::EfiSystem;
			if (IsEqualGUID(Type, PARTITION_MSFT_RECOVERY_GUID)) return EVolumePartitionType::Recovery;
			if (IsEqualGUID(Type, PARTITION_MSFT_RESERVED_GUID)) return EVolumePartitionType::Msr;
			return EVolumePartitionType::Other;
		}
		if (Info.PartitionStyle == PARTITION_STYLE_MBR)
		{
			switch (Info.Mbr.PartitionType)
			{
			case PARTITION_MSFT_RECOVERY:
				return EVolumePartitionType::Recovery;
			case PARTITION_SYSTEM:
				return EVolumePartitionType::EfiSystem;
			case PARTITION_IFS:
			case PARTITION_FAT_12:
			case PARTITION_FAT_16:
			case PARTITION_HUGE:
			case PARTITION_FAT32:
			case PARTITION_FAT32_XINT13:
			case PARTITION_XINT13:
				return EVolumePartitionType::BasicData;
			default:
				return EVolumePartitionType::Other;
			}
		}
		return EVolumePartitionType::Unknown;
	}

	_IRQL_requires_max_(DISPATCH_LEVEL)
	bool CloneVolumeDescriptor(const FMinifilterVolumeDescriptor& Source, FMinifilterVolumeDescriptor& Destination) noexcept
	{
		FMinifilterVolumeDescriptor Temp{};

		if (Source.DeviceRoot.Len() != 0)
		{
			const bool bDeviceRootInitSucceed = Temp.DeviceRoot.InitializeWithLength(*Source.DeviceRoot, Source.DeviceRoot.Len());
			if (!bDeviceRootInitSucceed)
			{
				return false;
			}
		}

		if (Source.DriveRoot.Len() != 0)
		{
			const bool bDriveRootInitSucceed = Temp.DriveRoot.InitializeWithLength(*Source.DriveRoot, Source.DriveRoot.Len());
			if (!bDriveRootInitSucceed)
			{
				return false;
			}
		}

		Temp.VolumeContext		   = Source.VolumeContext;
		Temp.Identity			   = Source.Identity;
		Temp.FileSystemType		   = Source.FileSystemType;
		Temp.VolumeDeviceType	   = Source.VolumeDeviceType;
		Temp.DeviceCharacteristics = Source.DeviceCharacteristics;
		Temp.SectorSize			   = Source.SectorSize;
		Temp.bPropertiesAvailable  = Source.bPropertiesAvailable;
		Temp.PartitionStyle        = Source.PartitionStyle;
		Temp.PartitionType         = Source.PartitionType;
		Temp.bPartitionAvailable   = Source.bPartitionAvailable;
		Temp.bSnapshotAvailable    = Source.bSnapshotAvailable;
		Temp.bIsSnapshot           = Source.bIsSnapshot;

		Destination = MoveTemp(Temp);

		return true;
	}

	_IRQL_requires_max_(HIGH_LEVEL)
	constexpr const char* PartitionTypeName(EVolumePartitionType Type) noexcept
	{
		switch (Type)
		{
		case EVolumePartitionType::BasicData: return "BasicData";
		case EVolumePartitionType::EfiSystem: return "EfiSystem";
		case EVolumePartitionType::Recovery:  return "Recovery";
		case EVolumePartitionType::Msr:       return "Msr";
		case EVolumePartitionType::Other:     return "Other";
		default:                              return "Unknown";
		}
	}

	_IRQL_requires_max_(PASSIVE_LEVEL)
	void LogVolumeEvent(const char* Event, const FMinifilterVolumeDescriptor& Descriptor) noexcept
	{
		char GuidText[37]{};
		const char* VolumeGuid = "<unavailable>";
		if ((Descriptor.Identity.ValidFields &
			static_cast<uint32>(Argus::Policy::EVolumeDescriptorFields::Guid)) != 0)
		{
			GUID Guid{};
			RtlCopyMemory(&Guid, Descriptor.Identity.VolumeGuid, sizeof(Guid));
			if (NT_SUCCESS(RtlStringCchPrintfA(GuidText, RTL_NUMBER_OF(GuidText),
				"%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
				Guid.Data1	 , Guid.Data2	, Guid.Data3,
				Guid.Data4[0], Guid.Data4[1], Guid.Data4[2], Guid.Data4[3],
				Guid.Data4[4], Guid.Data4[5], Guid.Data4[6], Guid.Data4[7])))
			{
				VolumeGuid = GuidText;
			}
		}

		const char* Style = "<unavailable>";
		if (Descriptor.bPartitionAvailable)
		{
			switch (Descriptor.PartitionStyle)
			{
			case PARTITION_STYLE_GPT: Style = "GPT"; break;
			case PARTITION_STYLE_MBR: Style = "MBR"; break;
			case PARTITION_STYLE_RAW: Style = "RAW"; break;
			default:				  Style = "Unknown"; break;
			}
		}
		const char* Snapshot = Descriptor.bSnapshotAvailable
			? (Descriptor.bIsSnapshot ? "True" : "False") : "<unavailable>";

		const char* FileSystem = Descriptor.FileSystemType == FLT_FSTYPE_NTFS ? "NTFS" : "Other";
		const char* Device = Descriptor.VolumeDeviceType == FILE_DEVICE_DISK_FILE_SYSTEM ? "DISK_FILE_SYSTEM" : "Other";
		ARGUS_LOG(LogVolume, Log, "Volume %s Volume=%p VolumeGuid=%s",
			Event, Descriptor.VolumeContext, VolumeGuid);
		ARGUS_LOG(LogVolume, Log, "  Partition Style=%s Type=%s Snapshot=%s",
			Style, Descriptor.bPartitionAvailable ? PartitionTypeName(Descriptor.PartitionType) : "<unavailable>", Snapshot);
		ARGUS_LOG(LogVolume, Log, "  FileSystem=%s DeviceType=%s SectorSize=%u PropertiesAvailable=%s",
			FileSystem, Device, static_cast<unsigned int>(Descriptor.SectorSize), Descriptor.bPropertiesAvailable ? "True" : "False");
		ARGUS_LOG(LogVolume, Log, "  DeviceRoot=\"%.256ws\" DriveRoot=\"%ws\"",
			Descriptor.DeviceRoot.Len() != 0 ? *Descriptor.DeviceRoot : L"<unavailable>",
			Descriptor.DriveRoot.Len() != 0 ? *Descriptor.DriveRoot : L"<unavailable>");
	}
}

_IRQL_requires_max_(PASSIVE_LEVEL)
NTSTATUS Argus::Minifilter::Volume::CaptureGuid(PFLT_VOLUME Volume, Argus::Policy::FVolumeDescriptor& OutDescriptor) noexcept
{
	if (Volume == nullptr)
	{
		return STATUS_INVALID_PARAMETER;
	}
	if (KeGetCurrentIrql() != PASSIVE_LEVEL)
	{
		return STATUS_INVALID_DEVICE_STATE;
	}

	ULONG RequiredBytes = 0;
	NTSTATUS Status = FltGetVolumeGuidName(Volume, nullptr, &RequiredBytes);
	if (Status != STATUS_BUFFER_TOO_SMALL)
	{
		return Status;
	}
	if (RequiredBytes < GuidTextChars * sizeof(WCHAR) || RequiredBytes > MAXUSHORT)
	{
		return STATUS_INVALID_BUFFER_SIZE;
	}

	auto* Buffer = static_cast<PWCH>(ExAllocatePool2(POOL_FLAG_PAGED, RequiredBytes, VolumeGuidTag));
	if (Buffer == nullptr)
	{
		return STATUS_INSUFFICIENT_RESOURCES;
	}

	UNICODE_STRING Name{};
	Name.Buffer		   = Buffer;
	Name.MaximumLength = static_cast<USHORT>(RequiredBytes);

	Status = FltGetVolumeGuidName(Volume, &Name, nullptr);
	if (NT_SUCCESS(Status))
	{
		const FStringView NameView(&Name);
		int64 StartIndex = INDEX_NONE;
		int64 EndIndex   = INDEX_NONE;
		const bool bStartFound  = NameView.FindChar(L'{', StartIndex);
		const bool bEndFound    = NameView.FindLastChar(L'}', EndIndex);
		const bool bIsValidGuid = bStartFound && bEndFound && (EndIndex - StartIndex + 1 == GuidTextChars);

		Status = STATUS_INVALID_PARAMETER;
		if (bIsValidGuid)
		{
			UNICODE_STRING GuidText{};
			GuidText.Buffer = Buffer + StartIndex;
			GuidText.Length = GuidTextChars * sizeof(WCHAR);
			GuidText.MaximumLength = GuidText.Length;

			GUID Guid{};
			Status = RtlGUIDFromString(&GuidText, &Guid);
			if (NT_SUCCESS(Status))
			{
				static_assert(sizeof(Guid) == sizeof(OutDescriptor.VolumeGuid));
				RtlCopyMemory(OutDescriptor.VolumeGuid, &Guid, sizeof(Guid));
				OutDescriptor.ValidFields |= static_cast<uint32>(Argus::Policy::EVolumeDescriptorFields::Guid);
			}
		}
	}

	ExFreePoolWithTag(Buffer, VolumeGuidTag);
	return Status;
}

_IRQL_requires_max_(PASSIVE_LEVEL)
NTSTATUS FMinifilterVolumeContext::RegisterVolume(PFLT_VOLUME Volume, DEVICE_TYPE VolumeDeviceType, FLT_FILESYSTEM_TYPE FileSystemType) noexcept
{
	if (KeGetCurrentIrql() != PASSIVE_LEVEL)
	{
		return STATUS_INVALID_DEVICE_STATE;
	}
	if (Volume == nullptr)
	{
		return STATUS_INVALID_PARAMETER;
	}

	auto* Entry = FMinifilterVolumeInternal::Create(this);
	if (!Entry)
	{
		return STATUS_INSUFFICIENT_RESOURCES;
	}
	auto& VolumeDescriptor = *Entry;
	VolumeDescriptor.VolumeContext	  = Volume;
	VolumeDescriptor.FileSystemType   = FileSystemType;
	VolumeDescriptor.VolumeDeviceType = VolumeDeviceType;

	BOOLEAN IsSnapshot = FALSE;
	const NTSTATUS SnapshotStatus = FltIsVolumeSnapshot(Volume, &IsSnapshot);
	VolumeDescriptor.bSnapshotAvailable = NT_SUCCESS(SnapshotStatus);
	VolumeDescriptor.bIsSnapshot = VolumeDescriptor.bSnapshotAvailable && IsSnapshot != FALSE;
	
	if (!VolumeDescriptor.bSnapshotAvailable)
	{
		ARGUS_LOG(LogVolume, Warning,
			"Snapshot query failed Volume=%p Status=0x%08X", Volume, static_cast<unsigned int>(SnapshotStatus));
	}
	Argus::Minifilter::Volume::CaptureGuid(Volume, VolumeDescriptor.Identity);

	const NTSTATUS DeviceRootStatus = CaptureDeviceRoot(Volume, VolumeDescriptor.DeviceRoot);
	if (!NT_SUCCESS(DeviceRootStatus))
	{
		ARGUS_LOG(LogVolume, Warning, "Device root capture failed Volume=%p Stage=RegisterVolume Status=0x%08X",
			Volume, static_cast<unsigned int>(DeviceRootStatus));
	}

	FLT_VOLUME_PROPERTIES Properties{};
	ULONG PropertiesBytes = 0;
	const NTSTATUS PropertiesStatus = FltGetVolumeProperties(Volume, &Properties, sizeof(Properties), &PropertiesBytes);
	if (PropertiesStatus == STATUS_SUCCESS || PropertiesStatus == STATUS_BUFFER_OVERFLOW)
	{
		VolumeDescriptor.DeviceCharacteristics = Properties.DeviceCharacteristics;
		VolumeDescriptor.SectorSize			   = Properties.SectorSize;
		VolumeDescriptor.bPropertiesAvailable  = true;
	}
	
	NTSTATUS Status = STATUS_SUCCESS;

	KeEnterCriticalRegion();
	ExAcquirePushLockExclusive(&VolumesLock);

	for (int32 Index = 0; Index < Volumes.Num(); ++Index)
	{
		if (Volumes[Index]->VolumeContext == Volume)
		{
			Status = STATUS_OBJECT_NAME_COLLISION;
			break;
		}
	}
	if (NT_SUCCESS(Status) && Volumes.Push(Entry) == INDEX_NONE)
	{
		Status = STATUS_INSUFFICIENT_RESOURCES;
	}

	if (NT_SUCCESS(Status))
	{
		QueueDriveRootQueryLocked();
	}

	ExReleasePushLockExclusive(&VolumesLock);
	KeLeaveCriticalRegion();

	if (!NT_SUCCESS(Status))
	{
		ReleaseVolumeInternal(Entry);
		ARGUS_LOG(LogVolume, Error,
			"Volume registration failed Volume=%p Status=0x%08X", Volume, static_cast<unsigned int>(Status));
	}

	return Status;
}

_IRQL_requires_max_(PASSIVE_LEVEL)
void FMinifilterVolumeContext::StartDriveRootQueries(PFLT_FILTER Filter, PDRIVER_OBJECT DriverObject) noexcept
{
	KeEnterCriticalRegion();
	ExAcquirePushLockExclusive(&VolumesLock);
	
	NotificationDriver = DriverObject;
	ActiveFilter = Filter;
	QueueDriveRootQueryLocked();

	ExReleasePushLockExclusive(&VolumesLock);
	KeLeaveCriticalRegion();
}

_IRQL_requires_max_(APC_LEVEL)
void FMinifilterVolumeContext::StopDriveRootQueries() noexcept
{
	KeEnterCriticalRegion();
	ExAcquirePushLockExclusive(&VolumesLock);
	
	ActiveFilter = nullptr;

	ExReleasePushLockExclusive(&VolumesLock);
	KeLeaveCriticalRegion();
}

_IRQL_requires_max_(APC_LEVEL)
_Requires_lock_held_(VolumesLock)
void FMinifilterVolumeContext::QueueDriveRootQueryLocked() noexcept
{
	// Instance setup can run before FltStartFiltering returns. Batch those
	// registrations and serialize refreshes with a single filter-scoped worker.
	if (!ActiveFilter || bWorkerQueued || Volumes.Num() == 0)
	{
		return;
	}

	PFLT_GENERIC_WORKITEM WorkItem = FltAllocateGenericWorkItem();
	const NTSTATUS Status = WorkItem
		? FltQueueGenericWorkItem(WorkItem, ActiveFilter, DriveRootQueryWorker, DelayedWorkQueue, this)
		: STATUS_INSUFFICIENT_RESOURCES;
	if (NT_SUCCESS(Status))
	{
		bWorkerQueued = true;
	}
	else
	{
		if (WorkItem)
		{
			FltFreeGenericWorkItem(WorkItem);
		}
		ARGUS_LOG(LogVolume, Warning, "Drive root query enqueue failed Status=0x%08X", static_cast<unsigned int>(Status));
	}
}

_IRQL_requires_max_(PASSIVE_LEVEL)
_Function_class_(DRIVER_NOTIFICATION_CALLBACK_ROUTINE)
NTSTATUS NTAPI FMinifilterVolumeContext::VolumeNameChanged(PVOID Notification, PVOID Context) noexcept
{
	const auto* Event = static_cast<const PLUGPLAY_NOTIFICATION_HEADER*>(Notification);
	if (!IsEqualGUID(Event->Event, GUID_IO_VOLUME_NAME_CHANGE))
	{
		return STATUS_SUCCESS;
	}

	auto* Entry = static_cast<FMinifilterVolumeInternal*>(Context);
	auto* Owner = Entry->Owner;

	KeEnterCriticalRegion();
	ExAcquirePushLockExclusive(&Owner->VolumesLock);
	
	if (Entry->bAttached)
	{
		Entry->bRefreshPending = true;
		Owner->QueueDriveRootQueryLocked();
	}

	ExReleasePushLockExclusive(&Owner->VolumesLock);
	KeLeaveCriticalRegion();

	return STATUS_SUCCESS;
}

_IRQL_requires_max_(PASSIVE_LEVEL)
void FMinifilterVolumeContext::ReleaseVolumeInternal(FMinifilterVolumeInternal* Volume) noexcept
{
	using namespace Argus::Minifilter::Volume;
	if (Volume->ReferenceCount.fetch_sub(1, Atomic::EMemoryOrder::AcqRel) == 1)
	{
		// Never wait for an in-flight callback while holding VolumesLock.
		if (Volume->Notification)
		{
			IoUnregisterPlugPlayNotificationEx(Volume->Notification);
		}

		DestructItem(Volume);
		ExFreePoolWithTag(Volume, DriveRootWorkTag);
	}
}

_IRQL_requires_max_(PASSIVE_LEVEL)
void FMinifilterVolumeContext::SetupVolume(FMinifilterVolumeInternal& Entry) noexcept
{
	// Retry a failed name capture outside InstanceSetup.
	if (Entry.DeviceRoot.Len() == 0)
	{
		FString<EPoolType::NonPaged> Root{};
		const NTSTATUS DeviceRootStatus = CaptureDeviceRoot(Entry.VolumeContext, Root);
		if (NT_SUCCESS(DeviceRootStatus))
		{
			KeEnterCriticalRegion();
			ExAcquirePushLockExclusive(&VolumesLock);

			if (Entry.bAttached)
			{
				FString<EPoolType::NonPaged>::Swap(Entry.DeviceRoot, Root);
			}
			
			ExReleasePushLockExclusive(&VolumesLock);
			KeLeaveCriticalRegion();
		}
		else
		{
			ARGUS_LOG(LogVolume, Warning, "Device root capture failed Volume=%p Stage=SetupVolume Status=0x%08X",
				Entry.VolumeContext, static_cast<unsigned int>(DeviceRootStatus));
		}
	}

	if (Entry.DeviceRoot.Len() > 1)
	{
		// Open the volume device, not its root directory.
		UNICODE_STRING Name{};
		Name.Buffer = const_cast<PWCH>(*Entry.DeviceRoot);
		Name.Length = static_cast<USHORT>((Entry.DeviceRoot.Len() - 1) * sizeof(WCHAR));
		Name.MaximumLength = Name.Length;

		PFILE_OBJECT File = nullptr;
		PDEVICE_OBJECT Device = nullptr;
		NTSTATUS Status = IoGetDeviceObjectPointer(&Name, FILE_READ_ATTRIBUTES, &File, &Device);
		if (NT_SUCCESS(Status))
		{
			PVOID Registration = nullptr;
			Status = IoRegisterPlugPlayNotification(EventCategoryTargetDeviceChange, 0, File, NotificationDriver, VolumeNameChanged, &Entry, &Registration);

			// The callback only uses its stable context, never the file object.
			ObDereferenceObject(File);

			if (NT_SUCCESS(Status))
			{
				Entry.Notification = Registration;
			}
		}
		if (!NT_SUCCESS(Status))
		{
			ARGUS_LOG(LogVolume, Warning, "Volume name notification registration failed Volume=%p Status=0x%08X",
				Entry.VolumeContext, static_cast<unsigned int>(Status));
		}
	}

	PARTITION_INFORMATION_EX Partition{};
	const NTSTATUS Status = QueryPartitionInformation(Entry.VolumeContext, Partition);
	if (NT_SUCCESS(Status))
	{
		KeEnterCriticalRegion();
		ExAcquirePushLockExclusive(&VolumesLock);
		
		if (Entry.bAttached)
		{
			Entry.PartitionStyle = Partition.PartitionStyle;
			Entry.PartitionType = ClassifyPartition(Partition);
			Entry.bPartitionAvailable = true;
		}

		ExReleasePushLockExclusive(&VolumesLock);
		KeLeaveCriticalRegion();
	}
	else if (Status != STATUS_INVALID_DEVICE_REQUEST && Status != STATUS_NOT_SUPPORTED)
	{
		ARGUS_LOG(LogVolume, Warning, "Partition query failed Volume=%p Status=0x%08X",
			Entry.VolumeContext, static_cast<unsigned int>(Status));
	}
}

_IRQL_requires_max_(PASSIVE_LEVEL)
VOID FLTAPI FMinifilterVolumeContext::DriveRootQueryWorker(PFLT_GENERIC_WORKITEM WorkItem, PVOID FltObject, PVOID Context) noexcept
{
	CORE_UNREFERENCED_PARAMETER(FltObject);

	auto* Owner = static_cast<FMinifilterVolumeContext*>(Context);
	using EState = FMinifilterVolumeInternal::EState;
	FMountPoints InitialPoints{};
	bool bInitialValid = false;
	for (;;)
	{
		FMinifilterVolumeInternal* Entry = nullptr;
		bool bSetup		 = false;
		bool bReadAll	 = false;
		bool bUseInitial = false;
		bool bRegistered = false;

		KeEnterCriticalRegion();
		ExAcquirePushLockExclusive(&Owner->VolumesLock);

		if (Owner->ActiveFilter)
		{
			for (int32 Index = 0; Index < Owner->Volumes.Num(); ++Index)
			{
				auto* Candidate = Owner->Volumes[Index];
				if (Candidate->State == EState::Setup)
				{
					Entry  = Candidate;
					bSetup = true;
					Entry->State = Owner->bInitialQueryPending ? EState::InitialLookup : EState::IndividualLookup;
					break;
				}
				if (!Owner->bInitialQueryPending && (Candidate->State != EState::Ready || Candidate->bRefreshPending))
				{
					Entry = Candidate;
					bRegistered = Entry->State != EState::Ready;
					bUseInitial = Entry->State == EState::InitialLookup;
					Entry->State = EState::Ready;
					// Preserve changes that could have occurred after the initial read.
					if (!bUseInitial)
					{
						Entry->bRefreshPending = false;
					}
					break;
				}
			}
			if (!Entry && Owner->bInitialQueryPending && Owner->Volumes.Num() != 0)
			{
				Owner->bInitialQueryPending = false;
				bReadAll = true;
			}
		}

		NTSTATUS ReferenceStatus = STATUS_SUCCESS;
		if (Entry)
		{
			ReferenceStatus = FltObjectReference(Entry->VolumeContext);
			if (NT_SUCCESS(ReferenceStatus))
			{
				Entry->ReferenceCount.fetch_add(1, Atomic::EMemoryOrder::Relaxed);
			}
		}
		else if (!bReadAll)
		{
			Owner->bWorkerQueued = false;
		}

		ExReleasePushLockExclusive(&Owner->VolumesLock);
		KeLeaveCriticalRegion();

		if (bReadAll)
		{
			const NTSTATUS Status = QueryMountPoints(FStringView{}, InitialPoints);
			bInitialValid = NT_SUCCESS(Status);
			if (!NT_SUCCESS(Status))
			{
				ARGUS_LOG(LogVolume, Warning, "Initial mount point query failed Status=0x%08X", static_cast<unsigned int>(Status));
			}
			continue;
		}
		if (!Entry)
		{
			break;
		}
		if (!NT_SUCCESS(ReferenceStatus))
		{
			continue;
		}

		if (bSetup)
		{
			Owner->SetupVolume(*Entry);
		}
		else
		{
			const FStringView DeviceName = Entry->DeviceRoot.AsView().LeftChop(1);
			FString<EPoolType::NonPaged> DriveRoot{};
			bool bResolved = false;
			// SetupVolume already logged the capture failure if no device name is available.
			NTSTATUS Status = STATUS_SUCCESS;
			if (!DeviceName.IsEmpty())
			{
				Status = ResolveDriveRoot(DeviceName, bUseInitial && bInitialValid ? &InitialPoints : nullptr,
					DriveRoot, bResolved);
			}

			FMinifilterVolumeDescriptor Snapshot{};
			bool bLog	   = false;
			bool bAttached = false;

			KeEnterCriticalRegion();
			ExAcquirePushLockExclusive(&Owner->VolumesLock);

			bAttached = Entry->bAttached;
			if (bAttached)
			{
				if (bResolved)
				{
					// A successful enumeration without a letter clears the old root.
					FString<EPoolType::NonPaged>::Swap(Entry->DriveRoot, DriveRoot);
				}
				bLog = CloneVolumeDescriptor(*Entry, Snapshot);
			}

			ExReleasePushLockExclusive(&Owner->VolumesLock);
			KeLeaveCriticalRegion();
			
			if (!NT_SUCCESS(Status) && !bResolved && bAttached)
			{
				ARGUS_LOG(LogVolume, Warning, "Drive root query failed Volume=%p Status=0x%08X",
					Entry->VolumeContext, static_cast<unsigned int>(Status));
			}
			if (bLog)
			{
				LogVolumeEvent(bRegistered ? "registered" : "updated", Snapshot);
			}
			else if (bAttached)
			{
				ARGUS_LOG(LogVolume, Warning, "Log snapshot incomplete Volume=%p Status=0x%08X",
					Entry->VolumeContext, static_cast<unsigned int>(STATUS_INSUFFICIENT_RESOURCES));
			}
		}

		FltObjectDereference(Entry->VolumeContext);
		ReleaseVolumeInternal(Entry);
	}

	FltFreeGenericWorkItem(WorkItem);
}

_IRQL_requires_max_(PASSIVE_LEVEL)
void FMinifilterVolumeContext::UnregisterVolume(PFLT_VOLUME Volume) noexcept
{
	FMinifilterVolumeInternal* Removed = nullptr;
	KeEnterCriticalRegion();
	ExAcquirePushLockExclusive(&VolumesLock);
	
	for (int32 Index = 0; Index < Volumes.Num(); ++Index)
	{
		if (Volumes[Index]->VolumeContext == Volume)
		{
			Removed = Volumes[Index];
			Removed->bAttached = false;
			Volumes.RemoveAt(Index, 1, false);
			break;
		}
	}

	ExReleasePushLockExclusive(&VolumesLock);
	KeLeaveCriticalRegion();

	if (Removed)
	{
		LogVolumeEvent("unregistered", *Removed);
		ReleaseVolumeInternal(Removed);
	}
}

_IRQL_requires_max_(APC_LEVEL)
void FMinifilterVolumeContext::RecordSetVolumeInformation(PCFLT_RELATED_OBJECTS FltObjects, FS_INFORMATION_CLASS InformationClass) noexcept
{
	// The settable information classes do not map to fields currently cached here.
	CORE_UNREFERENCED_PARAMETER(InformationClass);

	if (FltObjects == nullptr || FltObjects->Instance == nullptr)
	{
		return;
	}
	if (KeGetCurrentIrql() > APC_LEVEL)
	{
		return;
	}

	PFLT_VOLUME Volume = nullptr;
	if (!NT_SUCCESS(FltGetVolumeFromInstance(FltObjects->Instance, &Volume)))
	{
		return;
	}

	FLT_VOLUME_PROPERTIES Properties{};
	ULONG PropertiesBytes = 0;
	const NTSTATUS PropertiesStatus = FltGetVolumeProperties(Volume, &Properties, sizeof(Properties), &PropertiesBytes);
	if (PropertiesStatus == STATUS_SUCCESS || 
		PropertiesStatus == STATUS_BUFFER_OVERFLOW)
	{
		KeEnterCriticalRegion();
		ExAcquirePushLockExclusive(&VolumesLock);

		for (int32 Index = 0; Index < Volumes.Num(); ++Index)
		{
			if (Volumes[Index]->VolumeContext == Volume)
			{
				Volumes[Index]->DeviceCharacteristics = Properties.DeviceCharacteristics;
				Volumes[Index]->SectorSize = Properties.SectorSize;
				Volumes[Index]->bPropertiesAvailable = true;
				break;
			}
		}

		ExReleasePushLockExclusive(&VolumesLock);
		KeLeaveCriticalRegion();
	}

	FltObjectDereference(Volume);
}

_IRQL_requires_max_(APC_LEVEL)
NTSTATUS FMinifilterVolumeContext::GetVolumeDescriptor(PFLT_VOLUME Volume, FMinifilterVolumeDescriptor& OutDescriptor) noexcept
{
	if (Volume == nullptr)
	{
		return STATUS_INVALID_PARAMETER;
	}
	if (KeGetCurrentIrql() > APC_LEVEL)
	{
		return STATUS_INVALID_DEVICE_STATE;
	}

	NTSTATUS Status = STATUS_NOT_FOUND;
	FMinifilterVolumeDescriptor Snapshot{};

	KeEnterCriticalRegion();
	ExAcquirePushLockShared(&VolumesLock);

	for (int32 Index = 0; Index < Volumes.Num(); ++Index)
	{
		if (Volumes[Index]->VolumeContext == Volume)
		{
			Status = CloneVolumeDescriptor(*Volumes[Index], Snapshot)
				? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
			break;
		}
	}

	ExReleasePushLockShared(&VolumesLock);
	KeLeaveCriticalRegion();
	
	if (NT_SUCCESS(Status))
	{
		OutDescriptor = MoveTemp(Snapshot);
	}

	return Status;
}

