#pragma once

#include "Core/Public/Notify/ImageNotifyTypes.h"
#include "Core/Public/Templates/IsTriviallyRelocatable.h"
#include "Kernel/Public/Misc/KernelDefines.h"
#include "Kernel/Public/Containers/KrnlString.h"
#include "Kernel/Public/Containers/KrnlContainerForward.h"

namespace Argus::Notify
{
	struct FImageNotifyInfo
	{
	public:
		/** System time when the image load notification was received, in 100 ns intervals since January 1, 1601 UTC. */
		LARGE_INTEGER LoadedAt{};

		/** ID of the process into which the image was mapped. */
		uint32 ProcessId = 0;

		/** Size of the mapped image in bytes. */
		uint64 ImageSize = 0;

		/** Base virtual address of the image in the target process. */
		uint64 ImageBaseAddress = 0;

		/** Paged string for the image file path. */
		FPageString ImageFile;

	public:
		FORCEINLINE bool operator==(const FImageNotifyInfo& Other) const noexcept
		{
			return ProcessId == Other.ProcessId;
		}

		FImageNotifyInfo() = default;
		FImageNotifyInfo(const FImageNotifyInfo&) = delete;
		FImageNotifyInfo& operator=(const FImageNotifyInfo&) = delete;

		FImageNotifyInfo(FImageNotifyInfo&&) noexcept = default;

		FImageNotifyInfo& operator=(FImageNotifyInfo&& Other) noexcept
		{
			if (this != &Other)
			{
				LoadedAt = Other.LoadedAt;
				ProcessId = Other.ProcessId;
				ImageSize = Other.ImageSize;
				ImageBaseAddress = Other.ImageBaseAddress;
				FPageString::Swap(ImageFile, Other.ImageFile);
			}

			return *this;
		}
	};
}

// ImageFile owns a separate pool allocation that moves with the record.
template <>
struct TIsTriviallyRelocatable<Argus::Notify::FImageNotifyInfo>
{
	static constexpr bool Value = true;
};

