#include "ImageNotifyQueue.h"
#include "Kernel/Private/Security/SecurityManager.h"

void FImageNotifyQueue::OnImageNotify(PUNICODE_STRING FullImageName, HANDLE ProcessId, PIMAGE_INFO InImageInfo)
{
	constexpr uint32 KernelModeImage = 0x01;
	if (InImageInfo->SystemModeImage == KernelModeImage)
	{
		return;
	}
	if (!this->TryRestore())
	{
		return;
	}

	Argus::Notify::FImageNotifyInfo ImageInfo{};
	KeQuerySystemTimePrecise(&ImageInfo.LoadedAt);

	ImageInfo.ProcessId = HandleToULong(ProcessId);
	ImageInfo.ImageSize = InImageInfo->ImageSize;
	ImageInfo.ImageBaseAddress = static_cast<uint64>((size_t)InImageInfo->ImageBase);

	if (FullImageName != nullptr && FullImageName->Length > 0)
	{
		const int32 PathLength = static_cast<int32>(FullImageName->Length / sizeof(WCHAR));
		(void)ImageInfo.ImageFile.InitializeWithLength(FullImageName->Buffer, PathLength);
	}

	KeEnterCriticalRegion();
	ExAcquirePushLockExclusive(&this->ImageNotifyInfosLock);

	const bool bWasFull = this->ImageNotifyInfos.IsFull();
	const bool bPushSucceed = this->ImageNotifyInfos.PushDropOldestIfFull(MoveTemp(ImageInfo)) != INDEX_NONE;
	if (!bPushSucceed || bWasFull)
	{
		++this->DroppedImageNotifyCount;
	}

	ExReleasePushLockExclusive(&this->ImageNotifyInfosLock);
	KeLeaveCriticalRegion();
}
