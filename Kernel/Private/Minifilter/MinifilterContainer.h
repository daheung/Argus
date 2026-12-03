#pragma once

#include "Kernel/Private/Minifilter/Container/CreateOperationContainer.h"
#include "Kernel/Private/Minifilter/Container/ReadOperationContainer.h"
#include "Kernel/Private/Minifilter/Container/WriteOperationContainer.h"
#include "Kernel/Private/Minifilter/Container/CleanupOperationContainer.h"
#include "Kernel/Private/Minifilter/Container/CloseOperationContainer.h"

namespace Argus::Minifilter
{
	enum class EOperation : uint8
	{
		Create  = IRP_MJ_CREATE,
		Read    = IRP_MJ_READ,
		Write   = IRP_MJ_WRITE,
		Cleanup = IRP_MJ_CLEANUP,
		Close   = IRP_MJ_CLOSE,
	};
}

namespace Argus::Minifilter::Private
{
	template <EOperation Operation>
	struct TOperationContainerType;

	template <> struct TOperationContainerType<EOperation::Create > { using Type = FCreateOperationContainer; };
	template <> struct TOperationContainerType<EOperation::Read   > { using Type = FReadOperationContainer; };
	template <> struct TOperationContainerType<EOperation::Write  > { using Type = FWriteOperationContainer; };
	template <> struct TOperationContainerType<EOperation::Cleanup> { using Type = FCleanupOperationContainer; };
	template <> struct TOperationContainerType<EOperation::Close  > { using Type = FCloseOperationContainer; };
}

class FMinifilterContainer
{
public:
	FORCEINLINE explicit FMinifilterContainer() noexcept
		: CreateOperationContainer()
		, bInitCreateOperationContainer(false)
		, CleanupOperationContainer()
		, bInitCleanupOperationContainer(false)
		, CloseOperationContainer()
		, bInitCloseOperationContainer(false)
	{}

public:
	NODISCARD bool Initialize() noexcept
	{
		bool bSuccess = ReadOperationContainer.Initialize();
		bSuccess &= WriteOperationContainer.Initialize();

		if (CreateOperationContainer.Initialize())
		{
			bInitCreateOperationContainer = true;
		}
		bSuccess &= bInitCreateOperationContainer;

		if (CleanupOperationContainer.Initialize())
		{
			bInitCleanupOperationContainer = true;
		}
		bSuccess &= bInitCleanupOperationContainer;

		if (CloseOperationContainer.Initialize())
		{
			bInitCloseOperationContainer = true;
		}
		bSuccess &= bInitCloseOperationContainer;

		return bSuccess;
	}

	// auto = typename Argus::Minifilter::Private::TOperationContainerType<Operation>::Type
	template <Argus::Minifilter::EOperation Operation>
	NODISCARD auto& Get() noexcept;

	template <Argus::Minifilter::EOperation Operation, typename Descriptor>
	void PushAgentRecord(Descriptor&& Record) noexcept
	{
		if (!Get<Operation>().Push(Forward<Descriptor>(Record)))
		{
			InterlockedIncrement64(&RecordDrops[static_cast<uint8>(Operation)]);
		}
	}

	uint64 GetAgentRecordDrops(Argus::Minifilter::EOperation Operation) noexcept
	{
		return InterlockedCompareExchange64(&RecordDrops[static_cast<uint8>(Operation)], 0, 0);
	}

private:
	// Indexed by IRP major function.
	alignas(8) volatile LONG64 RecordDrops[IRP_MJ_MAXIMUM_FUNCTION + 1]{};
	FReadOperationContainer ReadOperationContainer;
	FWriteOperationContainer WriteOperationContainer;
	FCreateOperationContainer CreateOperationContainer;
	bool bInitCreateOperationContainer;

	FCleanupOperationContainer CleanupOperationContainer;
	bool bInitCleanupOperationContainer;

	FCloseOperationContainer CloseOperationContainer;
	bool bInitCloseOperationContainer;
};

template <> FORCEINLINE auto& FMinifilterContainer::Get<Argus::Minifilter::EOperation::Create >() noexcept { return this->CreateOperationContainer; }
template <> FORCEINLINE auto& FMinifilterContainer::Get<Argus::Minifilter::EOperation::Read   >() noexcept { return this->ReadOperationContainer; }
template <> FORCEINLINE auto& FMinifilterContainer::Get<Argus::Minifilter::EOperation::Write  >() noexcept { return this->WriteOperationContainer; }
template <> FORCEINLINE auto& FMinifilterContainer::Get<Argus::Minifilter::EOperation::Cleanup>() noexcept { return this->CleanupOperationContainer; }
template <> FORCEINLINE auto& FMinifilterContainer::Get<Argus::Minifilter::EOperation::Close  >() noexcept { return this->CloseOperationContainer; }
