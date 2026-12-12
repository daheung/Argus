#pragma once

#include "Agent/Public/Logging/Records/FileLogRecords.h"
#include "Agent/Public/Logging/Records/NotifyLogRecords.h"
#include <cstring>
#include <initializer_list>
#include <type_traits>
#include <vector>

namespace Argus::Agent
{
	// Sources refer to ranges already checked by the reply parsers. Copy them
	// before the reply buffer can be reused by the next poll.
	struct FLogStringSource
	{
		FLogStringDescriptor& Descriptor;
		const uint8* Data;
		uint64 Bytes;
	};

	class FLogSerializer
	{
	public:
		template<typename T>
		void Append(ELogEventType Type, int64 Timestamp, const T& Payload,
			std::initializer_list<FLogStringSource> Strings = {}, ELogLevel Level = ELogLevel::Audit)
		{
			static_assert(std::is_trivially_copyable_v<T> && alignof(T) == 1);
			AppendRecord(Type, Timestamp, Level, &Payload, sizeof(T), Strings);
		}

	private:
		friend class FBinaryLogWriter;
		void AppendRecord(ELogEventType Type, int64 Timestamp, ELogLevel Level, const void* Payload,
			uint32 PayloadBytes, std::initializer_list<FLogStringSource> Strings);

		std::vector<uint8> Bytes;
		bool bInvalid = false;
	};
}
