#pragma once

#include <Windows.h>
#include "Core/Public/Misc/Types.h"
#include "Agent/Private/Logging/LogSerializer.h"
#include <cstdio>
#include <cstdarg>
#include <string>

namespace Argus::Agent
{
	// All log helpers invoked while handling one reply share its ordered output.
	class FReplyLogBatch
	{
	public:
		FReplyLogBatch() noexcept;
		FReplyLogBatch(const FReplyLogBatch&) = delete;
		FReplyLogBatch& operator=(const FReplyLogBatch&) = delete;
		~FReplyLogBatch();
		void Flush();
		static FLogSerializer* GetBinary();
		bool Append(FILE* Stream, const std::string& Time, const char* Level, const char* Event, const char* Format,
		            va_list Args);

	private:
		FILE* Output = nullptr;
		std::string Text;
		FLogSerializer Binary;
	};

	void Log(FILE* Stream, int64 TimeTicks, const char* Level, const char* Event, const char* Format, ...);

	std::string FormatTime(int64 TimeTicks);
	std::string EscapeForLog(const std::string& Text);
	std::string FormatProcessText(const uint8* Buffer, uint64 Offset, uint64 ByteCount, const char* EmptyText);
	bool OpenServiceLog();
	bool OpenServiceLogAt(const std::wstring& Directory);
	bool HasServiceLogFailed();
	void CloseServiceLog();
}
