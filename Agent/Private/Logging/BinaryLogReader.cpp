#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/Logging/BinaryLogReader.h"
#include "Agent/Public/Logging/Records/FileLogRecords.h"
#include "Agent/Public/Logging/Records/NotifyLogRecords.h"

namespace Argus::Agent
{
	namespace
	{
		bool IsValidSize(uint32 Size)
		{
			return Size >= sizeof(FLogRecordHeader) + sizeof(FLogRecordFooter) &&
				Size <= MaxLogRecordBytes && Size % 8 == 0;
		}

		template<typename T>
		bool ValidatePayload(const uint8* Data, uint32 End,
			std::initializer_list<FLogStringDescriptor T::*> Fields = {})
		{
			uint32 Offset = sizeof(FLogRecordHeader) + sizeof(T);
			if (Offset > End)
			{
				return false;
			}
			T Payload{};
			std::memcpy(&Payload, Data + sizeof(FLogRecordHeader), sizeof(T));
			for (auto Field : Fields)
			{
				const auto String = Payload.*Field;
				if (!String.Bytes && !String.Offset)
				{
					continue;
				}
				if (String.Offset != Offset || String.Bytes % 2 || String.Bytes > End - Offset)
				{
					return false;
				}
				Offset += String.Bytes;
			}
			if (End - Offset >= 8)
			{
				return false;
			}
			while (Offset < End)
			{
				if (Data[Offset++] != 0)
				{
					return false;
				}
			}
			return true;
		}

		bool ValidateRecord(const FLogRecordHeader& Header, const uint8* Data)
		{
			const uint32 End = Header.RecordBytes - sizeof(FLogRecordFooter);
			FLogRecordFooter Footer{};
			std::memcpy(&Footer, Data + End, sizeof(Footer));
			if (Footer.Magic != LogMagic || Footer.RecordBytes != Header.RecordBytes)
			{
				return false;
			}
			using E = ELogEventType;
			switch (Header.EventType)
			{
			case E::ImageLoad:
				return ValidatePayload<FImageLoadLogRecord>(Data, End, {&FImageLoadLogRecord::Image});
			case E::ThreadCreate:
			case E::ThreadExit:
				return ValidatePayload<FThreadLogRecord>(Data, End);
			case E::ProcessInfo:
				return ValidatePayload<FProcessInfoLogRecord>(Data, End, {&FProcessInfoLogRecord::Image});
			case E::ProcessCreate:
			case E::ProcessLifecycle:
			case E::ProcessDenied:
			case E::ProcessFailed:
			case E::ProcessExit:
			case E::ProcessDetect:
			case E::ProcessUnregister:
				return ValidatePayload<FProcessLogRecord>(Data, End,
					{&FProcessLogRecord::Image, &FProcessLogRecord::CommandLine});
			case E::RegistryOperation:
			case E::RegistryBlock:
				return ValidatePayload<FRegistryLogRecord>(Data, End,
					{&FRegistryLogRecord::Key, &FRegistryLogRecord::Value});
			case E::ObjectHandle:
				return ValidatePayload<FObjectLogRecord>(Data, End);
			case E::FileCreate:
				return ValidatePayload<FFileCreateLogRecord>(Data, End, {&FFileCreateLogRecord::Volume,
					&FFileCreateLogRecord::Path, &FFileCreateLogRecord::CompletionVolume,
					&FFileCreateLogRecord::CompletionPath});
			case E::FileRead:
			case E::FileWrite:
			case E::FileCleanup:
			case E::FileClose:
				return ValidatePayload<FFileIoLogRecord>(Data, End);
			default:
				return true; // Unknown v1 event, skip by RecordBytes.
			}
		}
	}

	bool FBinaryLogReader::Open(FILE* Stream)
	{
		File = Stream;
		Sequence = 0;
		Position = sizeof(FLogFileHeader);
		Record.clear();
		if (_fseeki64(File, 0, SEEK_END) != 0 || (Length = _ftelli64(File)) < Position ||
			_fseeki64(File, 0, SEEK_SET) != 0)
		{
			return false;
		}
		FLogFileHeader Header{};
		if (std::fread(&Header, 1, sizeof(Header), File) != sizeof(Header)) return false;
		CreatedAt = Header.CreatedAt;
		return Header.Magic == LogMagic && Header.MajorVersion == 1 && Header.MinorVersion == 0 &&
			Header.HeaderBytes == sizeof(Header) && Header.Flags == 0;
	}

	ELogReadResult FBinaryLogReader::Next()
	{
		const int64 Remaining = Length - Position;
		if (Remaining == 0)
		{
			return ELogReadResult::End;
		}
		FLogRecordHeader Header{};
		if (Remaining < static_cast<int64>(sizeof(Header)))
		{
			return ELogReadResult::Incomplete;
		}
		if (std::fread(&Header, 1, sizeof(Header), File) != sizeof(Header) ||
			!IsValidSize(Header.RecordBytes) || Header.InvertedBytes != ~Header.RecordBytes ||
			Header.HeaderBytes != sizeof(Header) || Header.Version != 1 || Header.Reserved ||
			!Header.Sequence || (Sequence && Header.Sequence != Sequence + 1) ||
			(Position == sizeof(FLogFileHeader) && Header.Sequence != 1))
		{
			return ELogReadResult::Invalid;
		}
		if (Header.RecordBytes > Remaining)
		{
			return ELogReadResult::Incomplete;
		}
		Record.resize(Header.RecordBytes);
		std::memcpy(Record.data(), &Header, sizeof(Header));
		const size_t Bytes = Record.size() - sizeof(Header);
		if (std::fread(Record.data() + sizeof(Header), 1, Bytes, File) != Bytes ||
			!ValidateRecord(Header, Record.data()))
		{
			return ELogReadResult::Invalid;
		}
		Position += Header.RecordBytes;
		Sequence = Header.Sequence;
		return ELogReadResult::Record;
	}

	bool FBinaryLogReader::FindAppendPosition()
	{
		// A valid final frame avoids rescanning a potentially large log at every service start.
		if (Length == Position)
		{
			return true;
		}
		FLogRecordFooter Footer{};
		if (Length % 8 == 0 && _fseeki64(File, Length - sizeof(Footer), SEEK_SET) == 0 &&
			std::fread(&Footer, 1, sizeof(Footer), File) == sizeof(Footer) &&
			Footer.Magic == LogMagic && IsValidSize(Footer.RecordBytes) && Footer.RecordBytes <= Length - Position)
		{
			Position = Length - Footer.RecordBytes;
			if (_fseeki64(File, Position, SEEK_SET) == 0 && Next() == ELogReadResult::Record && Position == Length)
			{
				return true;
			}
		}

		// Only an incomplete final frame can be removed. Reject malformed complete records.
		if (!Open(File))
		{
			return false;
		}
		ELogReadResult Result;
		do
		{
			Result = Next();
		} while (Result == ELogReadResult::Record);
		return Result == ELogReadResult::End || Result == ELogReadResult::Incomplete;
	}
}
