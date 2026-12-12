#pragma once

#include "Agent/Public/Logging/LogFormat.h"

namespace Argus::Agent
{
#pragma pack(push, 1)
	struct FFileCreateLogRecord
	{
		uint64 OperationId;
		uint32 ProcessId;
		uint32 ThreadId;
		uint32 DesiredAccess;
		uint32 Disposition;
		uint32 CompletionStatus;
		uint16 SharedAccess;
		uint16 Attributes;
		uint8 ProcessorMode;
		uint8 VolumeStatus;
		uint8 PathStatus;
		uint8 CompletionVolumeStatus;
		uint8 CompletionPathStatus;
		uint8 Reserved[3];
		FLogStringDescriptor Volume;
		FLogStringDescriptor Path;
		FLogStringDescriptor CompletionVolume;
		FLogStringDescriptor CompletionPath;
	};

	// Shared by read, write, cleanup and close. Non-applicable fields are zero.
	struct FFileIoLogRecord
	{
		uint64 OperationId;
		uint64 ReadId;
		int64 ByteOffset;
		int64 CompletionAt;
		uint64 CompletionInformation;
		uint32 ProcessId;
		uint32 ThreadId;
		uint32 RequestedBytes;
		uint32 ObservedReadCount;
		uint32 CompletionStatus;
		uint8 ProcessorMode;
		uint8 bFastIo;
		uint8 bPagingIo;
		uint8 bGenerated;
		uint8 bReissued;
		uint8 bWriteThrough;
		uint8 bCompleted;
		uint8 Reserved[5];
	};
#pragma pack(pop)
	static_assert(sizeof(FFileCreateLogRecord) == 72);
	static_assert(sizeof(FFileIoLogRecord) == 72);
}
