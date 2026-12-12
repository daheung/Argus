#pragma once

#include "Agent/Private/Logging/LogSerializer.h"
#include <atomic>
#include <cstdio>
#include <mutex>

namespace Argus::Agent
{
	class FBinaryLogWriter
	{
	public:
		~FBinaryLogWriter();
		bool Open(const wchar_t* Path, int64& RecoveredBytes);
		bool Write(FLogSerializer& Batch);
		bool HasFailed() const { return bFailed.load(); }
		void Close();

	private:
		FILE* File = nullptr;
		uint64 Sequence = 0;
		std::mutex Mutex;
		std::atomic<bool> bFailed{false};
	};
}
