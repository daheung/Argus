#pragma once

#include "Core/Public/Misc/Types.h"

// v1 is little-endian. Times are UTC FILETIME ticks. Record starts are 8-byte aligned.
namespace Argus::Agent
{
	inline constexpr uint32 LogMagic = 0x42475241; // ARGB
	inline constexpr uint32 MaxLogRecordBytes = 2 * 1024 * 1024;

	enum class ELogLevel : uint8
	{
		Audit = 1,
		Block = 2
	};

	enum class ELogEventType : uint16
	{
		ProcessCreate = 1,
		ProcessLifecycle = 2,
		ProcessDenied = 3,
		ProcessFailed = 4,
		ProcessExit = 5,
		ProcessDetect = 6,
		ProcessUnregister = 7,
		ProcessInfo = 8, // Name index only. Header.Timestamp is the process creation FILETIME.
		RegistryOperation = 10,
		RegistryBlock = 11,
		ObjectHandle = 20,
		FileCreate = 30,
		FileRead = 31,
		FileWrite = 32,
		FileCleanup = 33,
		FileClose = 34,
		ImageLoad = 40,
		ThreadCreate = 41,
		ThreadExit = 42
	};

#pragma pack(push, 1)
	struct FLogFileHeader
	{
		uint32 Magic = LogMagic;
		uint16 MajorVersion = 1;
		uint16 MinorVersion = 0;
		uint32 HeaderBytes = sizeof(FLogFileHeader);
		uint32 Flags = 0;
		int64 CreatedAt = 0;
	};

	struct FLogRecordHeader
	{
		uint32 RecordBytes;
		uint16 HeaderBytes = sizeof(FLogRecordHeader);
		uint16 Version = 1;
		int64 Timestamp;
		uint64 Sequence;
		ELogEventType EventType;
		ELogLevel Level;
		uint8 Reserved;
		uint32 InvertedBytes; // Reject damaged lengths before attempting tail recovery.
	};

	// UTF-16LE without terminator. Offsets are relative to FLogRecordHeader.
	struct FLogStringDescriptor
	{
		uint32 Offset;
		uint32 Bytes;
	};

	// Follows the zero padding. Allows constant-time resume on a clean file.
	struct FLogRecordFooter
	{
		uint32 RecordBytes;
		uint32 Magic = LogMagic;
	};
#pragma pack(pop)
	static_assert(sizeof(FLogFileHeader) == 24);
	static_assert(sizeof(FLogRecordHeader) == 32);
	static_assert(sizeof(FLogStringDescriptor) == 8);
	static_assert(sizeof(FLogRecordFooter) == 8);
}
