#pragma once

#include "Kernel/Private/Minifilter/Container/OperationContainer.h"
#include "Kernel/Public/Containers/KrnlSpscCircularQueue.h"
#include "Kernel/Public/Containers/KrnlString.h"
#include "Kernel/Public/Misc/KernelTypes.h"

namespace Argus::Minifilter
{
	struct FCleanupOperationDescriptor
	{
		static constexpr const char* OperationName = "cleanup";

		uint64 OperationId = 0;

		uint32 RequestorPid = 0;
		uint32 RequestorTid = 0;
		EProcessorMode ProcessorMode = EProcessorMode::Unknown;

		LARGE_INTEGER ObservedAt{};
		LARGE_INTEGER CompletionObservedAt{};

		bool bIsCompletionCleanup;
		NTSTATUS CompletionStatus;
		uint64 CompletionInformation;
	};
}

using FCleanupOperationContainer = TConfiguredOperationContainer<
	Argus::Minifilter::FCleanupOperationDescriptor,
	EPoolType::NonPaged,
	EContainerLockType::Spinlock,
	/* bMeasureLockTime */ true>;
