#pragma once

#include "Agent/Public/Misc/Defines.h"
#include "Agent/Public/Logging/LogFormat.h"

namespace Argus::Agent
{
	enum class ELogReadResult
	{
		Record,
		End,
		Incomplete,
		Invalid
	};

	// Non-owning stream. Open snapshots its length so a live writer cannot extend a scan.
	class FBinaryLogReader
	{
	public:
		bool Open(FILE* Stream);
		ELogReadResult Next();
		bool FindAppendPosition();

		int64 GetCreatedAt() const { return CreatedAt; }
		int64 GetPosition() const { return Position; }
		uint64 GetSequence() const { return Sequence; }
		const std::vector<uint8>& GetRecord() const { return Record; }

	private:
		FILE* File = nullptr;
		int64 CreatedAt = 0;
		int64 Length = 0;
		int64 Position = 0;
		uint64 Sequence = 0;
		std::vector<uint8> Record;
	};
}
