#pragma once

#include "Agent/Public/Logging/LogFormat.h"

namespace Argus::Agent
{
	enum class ELogProcessRole : uint8
	{
		Unknown = 0,
		Agent = 1,
		Protected = 2
	};

#pragma pack(push, 1)
	// Timestamp in FLogRecordHeader is LoadedAt, CreatedAt or ExitedAt respectively.
	struct FImageLoadLogRecord
	{
		uint32 ProcessId;
		uint32 Reserved;
		uint64 ImageSize;
		uint64 ImageBaseAddress;
		FLogStringDescriptor Image;
	};

	struct FThreadLogRecord
	{
		uint32 ProcessId;
		uint32 ThreadId;
	};

	struct FProcessInfoLogRecord
	{
		uint32 ProcessId;
		FLogStringDescriptor Image;
	};

	struct FProcessLogRecord
	{
		int64 CreatedAt;
		int64 ExitedAt;
		uint32 ProcessId;
		uint32 ParentProcessId;
		uint32 CreatingProcessId;
		uint32 CreatingThreadId;
		uint32 CreationStatus;
		uint32 ExitCode;
		uint32 PolicyRole;
		uint8 PolicyStatus;
		ELogProcessRole CreatorRole;
		uint8 bHasExit;
		uint8 Reserved;
		FLogStringDescriptor Image;
		FLogStringDescriptor CommandLine;
	};

	struct FRegistryLogRecord
	{
		uint64 OperationId;
		uint32 ProcessId;
		uint32 ThreadId;
		int32 Status;
		uint32 IsolationFlags;
		uint16 OperationType;
		uint8 Phase;
		uint8 RequesterRoles;
		uint8 Decision;
		uint8 KeyStatus;
		uint8 ValueStatus;
		uint8 Reserved;
		FLogStringDescriptor Key;
		FLogStringDescriptor Value;
	};

	struct FObjectLogRecord
	{
		int64 PreOperationAt;
		uint32 OperationType;
		uint32 TargetType;
		uint32 RequesterProcessId;
		uint32 RequesterThreadId;
		uint32 HandleOwnerProcessId;
		uint32 SourceProcessId;
		uint32 TargetProcessId;
		uint32 TargetThreadId;
		uint32 OriginalDesiredAccess;
		uint32 DesiredAccessBeforePolicy;
		uint32 DesiredAccessAfterPolicy;
		uint32 RemovedAccess;
		uint32 GrantedAccess;
		uint32 ReturnStatus;
	};
#pragma pack(pop)
	static_assert(sizeof(FImageLoadLogRecord) == 32);
	static_assert(sizeof(FThreadLogRecord) == 8);
	static_assert(sizeof(FProcessLogRecord) == 64);
	static_assert(sizeof(FProcessInfoLogRecord) == 12);
	static_assert(sizeof(FRegistryLogRecord) == 48);
	static_assert(sizeof(FObjectLogRecord) == 64);
}
