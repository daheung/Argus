#pragma once

#include "Core/Public/Policy/FilePolicyTypes.h"
#include "Core/Public/Templates/IsTriviallyRelocatable.h"
#include "Kernel/Public/Containers/KrnlString.h"
#include "Kernel/Public/Misc/KernelDefines.h"
#include <ntdddisk.h>

enum class EVolumePartitionType : uint8
{
	Unknown = 0,
	BasicData,
	EfiSystem,
	Recovery,
	Msr,
	Other
};

struct FMinifilterVolumeDescriptor
{
public:
	/* Borrowed Filter Manager volume pointer used to identify the volume. */
	PFLT_VOLUME VolumeContext;

	/* Volume identity for policy evaluation. ValidFields identifies the captured fields. */
	Argus::Policy::FVolumeDescriptor Identity;

	/* NT device path with a trailing backslash, or empty if unavailable. */
	FString<EPoolType::NonPaged> DeviceRoot;

	/* DOS root for the alphabetically first drive letter, or empty if unassigned or unavailable. */
	FString<EPoolType::NonPaged> DriveRoot;

	/* File system type reported during instance setup. */
	FLT_FILESYSTEM_TYPE FileSystemType;

	/* File system device type reported during instance setup. */
	DEVICE_TYPE VolumeDeviceType;

	/* Disk partition style, valid only when bPartitionAvailable is true. */
	PARTITION_STYLE PartitionStyle;

	/* Partition classification derived from the GPT type GUID or MBR type code. */
	EVolumePartitionType PartitionType;

	/* Device characteristic flags reported by FltGetVolumeProperties. */
	uint32 DeviceCharacteristics;

	/* Volume sector size in bytes, valid only when bPropertiesAvailable is true. */
	uint16 SectorSize;

	/* Whether DeviceCharacteristics and SectorSize were captured. */
	bool bPropertiesAvailable;

	/* Whether PartitionStyle and PartitionType were captured. */
	bool bPartitionAvailable;

	/* Whether FltIsVolumeSnapshot returned a valid result. */
	bool bSnapshotAvailable;

	/* Whether the volume is a shadow copy, valid only when bSnapshotAvailable is true. */
	bool bIsSnapshot;

public:
	FMinifilterVolumeDescriptor() noexcept
		: VolumeContext(nullptr)
		, Identity()
		, DeviceRoot()
		, DriveRoot()
		, FileSystemType()
		, VolumeDeviceType()
		, PartitionStyle(PARTITION_STYLE_RAW)
		, PartitionType(EVolumePartitionType::Unknown)
		, DeviceCharacteristics(0)
		, SectorSize(0)
		, bPropertiesAvailable(false)
		, bPartitionAvailable(false)
		, bSnapshotAvailable(false)
		, bIsSnapshot(false)
	{
	}

public:
	FMinifilterVolumeDescriptor(const FMinifilterVolumeDescriptor&) = delete;
	FMinifilterVolumeDescriptor& operator=(const FMinifilterVolumeDescriptor&) = delete;
	FMinifilterVolumeDescriptor(FMinifilterVolumeDescriptor&&) noexcept = default;

	FMinifilterVolumeDescriptor& operator=(FMinifilterVolumeDescriptor&& Other) noexcept
	{
		if (this != &Other)
		{
			VolumeContext		  = Other.VolumeContext;
			Identity			  = Other.Identity;
			FileSystemType		  = Other.FileSystemType;
			VolumeDeviceType	  = Other.VolumeDeviceType;
			PartitionStyle        = Other.PartitionStyle;
			PartitionType         = Other.PartitionType;
			DeviceCharacteristics = Other.DeviceCharacteristics;
			SectorSize			  = Other.SectorSize;
			bPropertiesAvailable  = Other.bPropertiesAvailable;
			bPartitionAvailable   = Other.bPartitionAvailable;
			bSnapshotAvailable    = Other.bSnapshotAvailable;
			bIsSnapshot           = Other.bIsSnapshot;
			FString<EPoolType::NonPaged>::Swap(DeviceRoot, Other.DeviceRoot);
			FString<EPoolType::NonPaged>::Swap(DriveRoot , Other.DriveRoot);
		}

		return *this;
	}
};

template <>
struct TIsTriviallyRelocatable<FMinifilterVolumeDescriptor>
{
	static constexpr bool Value = true;
};

class FMinifilterFileDescriptor
{

};
