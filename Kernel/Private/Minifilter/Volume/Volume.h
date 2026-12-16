#pragma once

#include "Core/Public/Policy/FilePolicyTypes.h"
#include "Core/Public/Templates/Atomic.h"
#include "Kernel/Public/Containers/KrnlArray.h"
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Misc/KernelDefines.h"
#include "Kernel/Private/Minifilter/Descriptor/ObjectDescriptor.h"

namespace Argus::Minifilter::Volume
{
	constexpr ULONG DriveRootWorkTag = 'wVrA';

	// Called at PASSIVE_LEVEL during instance setup. The GUID field remains invalid
	// when the volume has no mount-manager GUID name.
	_IRQL_requires_max_(PASSIVE_LEVEL)
	NTSTATUS CaptureGuid(PFLT_VOLUME Volume, Argus::Policy::FVolumeDescriptor& OutDescriptor) noexcept;
}

class FMinifilterVolumeContext;

// Array growth must never move a PnP callback context. The array and the
// worker each own a reference; callbacks are drained before the last free.
struct FMinifilterVolumeInternal :
	public FMinifilterVolumeDescriptor
{
	enum class EState : uint8
	{
		Setup,
		InitialLookup,
		IndividualLookup,
		Ready
	};

public:
	/* Volume context that owns this entry and schedules drive root queries. */
	FMinifilterVolumeContext* Owner;

	/* PnP target device notification registration, or null if not registered. */
	PVOID Notification;

	/* Atomic reference count held by the volume array and the active worker. */
	TKernelAtomicCounter<int32> ReferenceCount;

	/* Cleared on removal to prevent further callbacks and workers from updating this entry. */
	bool bAttached;

	/* Current stage for this volume, protected by VolumesLock. */
	EState State;

	/* Set when a volume name change requires another drive root lookup. */
	bool bRefreshPending;

public:
	FMinifilterVolumeInternal() noexcept
		: FMinifilterVolumeDescriptor()
		, Owner(nullptr)
		, Notification(nullptr)
		, ReferenceCount(1)
		, bAttached(true)
		, State(EState::Setup)
		, bRefreshPending(false)
	{
	}

public:
	_IRQL_requires_max_(PASSIVE_LEVEL)
	NODISCARD static FORCEINLINE FMinifilterVolumeInternal* Create(FMinifilterVolumeContext* OwnerContext) noexcept
	{
		using namespace Argus::Minifilter::Volume;
		auto* Entry = static_cast<FMinifilterVolumeInternal*>(ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(FMinifilterVolumeInternal), DriveRootWorkTag));
		if (Entry)
		{
			ConstructItem(Entry);
			Entry->Owner = OwnerContext;
		}
		return Entry;
	}
};

class FMinifilterVolumeContext
{
private:
	using FVolumeArray = TArray<EPoolType::NonPaged, FMinifilterVolumeInternal*>;

public:
	_IRQL_requires_max_(DISPATCH_LEVEL) 
	FMinifilterVolumeContext() noexcept
		: Volumes('lVrA')
		, VolumesLock()
		, ActiveFilter(nullptr)
		, NotificationDriver(nullptr)
		, bWorkerQueued(false)
		, bInitialQueryPending(true)
	{
		ExInitializePushLock(&VolumesLock);
	}

	FMinifilterVolumeContext(const FMinifilterVolumeContext&) = delete;
	FMinifilterVolumeContext& operator=(const FMinifilterVolumeContext&) = delete;

public:
	/**
	 * @brief Enables the shared worker and schedules setup for volumes registered during filter startup.
	 * @param Filter Active minifilter used to queue the work item.
	 * @param DriverObject Driver object used to register PnP target device notifications.
	 * @pre Call at PASSIVE_LEVEL after FltStartFiltering succeeds.
	 */
	_IRQL_requires_max_(PASSIVE_LEVEL)
	void StartDriveRootQueries(PFLT_FILTER Filter, PDRIVER_OBJECT DriverObject) noexcept;

	/**
	 * @brief Prevents new work items from being queued and stops the worker from selecting more volumes.
	 * @pre Call at IRQL <= APC_LEVEL before unregistering the filter.
	 * @note This call does not wait for an in-flight query or unregister individual notifications.
	 */
	_IRQL_requires_max_(APC_LEVEL)
	void StopDriveRootQueries() noexcept;

	/**
	 * @brief Captures basic volume metadata and adds the volume to the registry for asynchronous setup.
	 * @param Volume Filter Manager volume supplied during instance setup.
	 * @param VolumeDeviceType Device type reported for the volume.
	 * @param FileSystemType File system type reported for the volume.
	 * @return STATUS_SUCCESS on insertion, STATUS_OBJECT_NAME_COLLISION for a duplicate volume,
	 *         STATUS_INVALID_PARAMETER for a null volume, STATUS_INVALID_DEVICE_STATE for invalid IRQL,
	 *         or STATUS_INSUFFICIENT_RESOURCES if entry allocation or insertion fails.
	 * @pre Call at PASSIVE_LEVEL.
	 * @note Successful registration does not guarantee that partition or drive root data is available.
	 */
	_IRQL_requires_max_(PASSIVE_LEVEL)
	NTSTATUS RegisterVolume(PFLT_VOLUME Volume, DEVICE_TYPE VolumeDeviceType, FLT_FILESYSTEM_TYPE FileSystemType) noexcept;

	/**
	 * @brief Detaches the volume from the registry and releases the registry's reference.
	 * @param Volume Filter Manager volume being torn down. Unknown volumes are ignored.
	 * @pre Call at PASSIVE_LEVEL.
	 * @note A worker holding a reference can finish its query but cannot publish results after detachment.
	 */
	_IRQL_requires_max_(PASSIVE_LEVEL)
	void UnregisterVolume(PFLT_VOLUME Volume) noexcept;

	/**
	 * @brief Refreshes cached device characteristics and sector size after a successful volume information change.
	 * @param FltObjects Related objects identifying the instance that received the operation.
	 * @param InformationClass Requested information class. All classes currently trigger the same refresh.
	 * @pre Call at IRQL <= APC_LEVEL.
	 * @note A failed property query leaves the cached values unchanged.
	 */
	_IRQL_requires_max_(APC_LEVEL)
	void RecordSetVolumeInformation(PCFLT_RELATED_OBJECTS FltObjects, FS_INFORMATION_CLASS InformationClass) noexcept;

	/**
	 * @brief Copies the current metadata for a registered volume under a shared lock.
	 * @param Volume Filter Manager volume to look up.
	 * @param OutDescriptor Receives a snapshot with owned path strings on success. Unchanged on failure.
	 * @return STATUS_SUCCESS on success, STATUS_NOT_FOUND for an unregistered volume,
	 *         STATUS_INVALID_PARAMETER for a null volume, STATUS_INVALID_DEVICE_STATE for invalid IRQL,
	 *         or STATUS_INSUFFICIENT_RESOURCES if a path cannot be copied.
	 * @pre Call at IRQL <= APC_LEVEL.
	 * @note The snapshot borrows VolumeContext and does not extend the Filter Manager volume's lifetime.
	 */
	_IRQL_requires_max_(APC_LEVEL)
	NTSTATUS GetVolumeDescriptor(PFLT_VOLUME Volume, FMinifilterVolumeDescriptor& OutDescriptor) noexcept;

private:
	/**
	 * @brief Queues a shared work item if the filter is active, volumes exist, and no worker is pending.
	 * @pre Call at IRQL <= APC_LEVEL while holding VolumesLock exclusively.
	 * @note A failed enqueue leaves pending work available for a later scheduling attempt.
	 */
	_IRQL_requires_max_(APC_LEVEL)
	_Requires_lock_held_(VolumesLock)
	void QueueDriveRootQueryLocked() noexcept;

	/**
	 * @brief Marks an attached volume for refresh when PnP reports GUID_IO_VOLUME_NAME_CHANGE.
	 * @param Notification PnP notification header identifying the event.
	 * @param Context Stable volume entry supplied during notification registration.
	 * @return STATUS_SUCCESS, including for unrelated events and detached entries.
	 * @pre Called by PnP at PASSIVE_LEVEL.
	 */
	_IRQL_requires_max_(PASSIVE_LEVEL)
	_Function_class_(DRIVER_NOTIFICATION_CALLBACK_ROUTINE)
	static NTSTATUS NTAPI VolumeNameChanged(PVOID Notification, PVOID Context) noexcept;

	/**
	 * @brief Processes volume setup, the shared initial mount point query, and per-volume refreshes.
	 * @param WorkItem Filter Manager work item freed by this callback on exit.
	 * @param FltObject Filter used to queue the work item.
	 * @param Context Volume context that owns the registry and pending work.
	 * @pre Called by Filter Manager at PASSIVE_LEVEL.
	 * @note Device queries run outside VolumesLock. Only attached entries receive the results.
	 */
	_IRQL_requires_max_(PASSIVE_LEVEL)
	static VOID FLTAPI DriveRootQueryWorker(PFLT_GENERIC_WORKITEM WorkItem, PVOID FltObject, PVOID Context) noexcept;

	/**
	 * @brief Retries missing device names, registers for volume name changes, and queries partition information.
	 * @param Entry Referenced volume entry selected by the worker for initial setup.
	 * @pre Call at PASSIVE_LEVEL outside VolumesLock with special kernel APCs enabled.
	 * @note Notification registration and partition lookup failures do not prevent drive root resolution.
	 */
	_IRQL_requires_max_(PASSIVE_LEVEL)
	void SetupVolume(FMinifilterVolumeInternal& Entry) noexcept;

	/**
	 * @brief Drops one entry reference and unregisters PnP notifications before freeing the last reference.
	 * @param Volume Volume entry for which the caller owns a reference.
	 * @pre Call at PASSIVE_LEVEL without holding VolumesLock because notification removal can wait for callbacks.
	 * @note The caller must release any separate Filter Manager volume reference independently.
	 */
	_IRQL_requires_max_(PASSIVE_LEVEL)
	static void ReleaseVolumeInternal(FMinifilterVolumeInternal* Volume) noexcept;

private:
	/* Registered volume entries. The array owns one reference per entry and keeps callback addresses stable. */
	FVolumeArray Volumes;

	/* Protects registry membership, cached descriptors, and worker scheduling state. */
	EX_PUSH_LOCK VolumesLock;

	/* Filter used to queue work, or null before startup and during shutdown. */
	PFLT_FILTER ActiveFilter;

	/* Driver object supplied to PnP when registering volume name notifications. */
	PDRIVER_OBJECT NotificationDriver;

	/* Set while a shared worker is queued or processing pending volume requests. */
	bool bWorkerQueued;

	/* Cleared when the worker selects the initial full mount point query, before it issues the request. */
	bool bInitialQueryPending;
};
