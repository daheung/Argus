#include "Agent/Private/Logging/LogSerializer.h"

namespace Argus::Agent
{
	void FLogSerializer::AppendRecord(ELogEventType Type, int64 Timestamp, ELogLevel Level,
		const void* Payload, uint32 PayloadBytes, std::initializer_list<FLogStringSource> Strings)
	{
		uint32 Size = sizeof(FLogRecordHeader) + PayloadBytes;
		for (const auto& String : Strings)
		{
			if (Size > MaxLogRecordBytes || String.Bytes > MaxLogRecordBytes - Size || (String.Bytes & 1))
			{
				bInvalid = true;
				return;
			}
			if (String.Bytes)
			{
				String.Descriptor = {Size, static_cast<uint32>(String.Bytes)};
				Size += String.Descriptor.Bytes;
			}
		}

		const uint32 RecordBytes = ((Size + 7u) & ~7u) + sizeof(FLogRecordFooter);
		if (RecordBytes > MaxLogRecordBytes)
		{
			bInvalid = true;
			return;
		}

		FLogRecordHeader Header{};
		Header.RecordBytes = RecordBytes;
		Header.InvertedBytes = ~RecordBytes;
		Header.EventType = Type;
		Header.Timestamp = Timestamp;
		Header.Level = Level;

		const size_t Start = Bytes.size();
		Bytes.resize(Start + RecordBytes, 0);
		uint8* Record = Bytes.data() + Start;
		std::memcpy(Record, &Header, sizeof(Header));
		std::memcpy(Record + sizeof(Header), Payload, PayloadBytes);
		for (const auto& String : Strings)
		{
			if (String.Bytes)
			{
				std::memcpy(Record + String.Descriptor.Offset, String.Data, String.Descriptor.Bytes);
			}
		}
		const FLogRecordFooter Footer{RecordBytes};
		std::memcpy(Record + RecordBytes - sizeof(Footer), &Footer, sizeof(Footer));
	}
}
