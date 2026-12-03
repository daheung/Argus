#pragma once

#include "Kernel/Private/Minifilter/Container/OperationContainer.h"
#include "Kernel/Public/Containers/KrnlSpscCircularQueue.h"
#include "Kernel/Public/Containers/KrnlString.h"
#include "Kernel/Public/Misc/KernelTypes.h"

namespace Argus::Minifilter
{
	struct FCloseOperationDescriptor
	{
		static constexpr const char* OperationName = "close";

		uint64 OperationId = 0;

		uint32 RequestorPid = 0;
		uint32 RequestorTid = 0;
		EProcessorMode ProcessorMode = EProcessorMode::Unknown;

		LARGE_INTEGER ObservedAt{};
	};
}

using FCloseOperationContainer = TConfiguredOperationContainer<
	Argus::Minifilter::FCloseOperationDescriptor,
	EPoolType::Paged,
	EContainerLockType::Wait>;
