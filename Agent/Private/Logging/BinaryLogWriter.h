#pragma once

#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/Logging/LogSerializer.h"

namespace Argus::Agent
{
	class FBinaryLogWriter
	{
	public:
		explicit FBinaryLogWriter(uint64 Limit = 256ull * 1024 * 1024) : MaxBytes(Limit) {}
		~FBinaryLogWriter();
		bool Open(const wchar_t* Path, int64& RecoveredBytes);
		bool Write(FLogSerializer& Batch);
		bool HasFailed() const { return bFailed.load(); }
		uint64 Generation() const { return FileGeneration.load(); }
		void Close();

	private:
		bool OpenStream(int64& RecoveredBytes, bool Fresh);
		bool MaintainArchives(bool Rotate, int64 Now);
		bool RotateFile(int64 Now);

		const uint64 MaxBytes;
		std::wstring ActivePath;
		uint64 LengthBytes = 0;
		int64 CreatedAt = 0;
		int64 NextCleanup = 0;
		FILE* File = nullptr;
		uint64 Sequence = 0;
		std::mutex Mutex;
		std::atomic<bool> bFailed{false};
		std::atomic<uint64> FileGeneration{0};
	};
}
