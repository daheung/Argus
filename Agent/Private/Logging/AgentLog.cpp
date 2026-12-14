#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/Logging/AgentLog.h"
#include "Agent/Private/Logging/BinaryLogWriter.h"

namespace Argus::Agent
{
	static thread_local FReplyLogBatch* GReplyLogBatch = nullptr;
	static FILE* GServiceLog = nullptr;
	static FBinaryLogWriter GBinaryLog;

	FLogSerializer* FReplyLogBatch::GetBinary()
	{
		return GServiceLog && GReplyLogBatch ? &GReplyLogBatch->Binary : nullptr;
	}

	uint64 ServiceLogGeneration()
	{
		return GBinaryLog.Generation();
	}

	bool HasServiceLogFailed()
	{
		return GBinaryLog.HasFailed();
	}

	std::string FormatTime(int64 TimeTicks)
	{
		if (TimeTicks <= 0)
		{
			FILETIME CurrentTime{};
			GetSystemTimePreciseAsFileTime(&CurrentTime);
			TimeTicks =
			    static_cast<int64>((static_cast<uint64>(CurrentTime.dwHighDateTime) << 32) | CurrentTime.dwLowDateTime);
		}

		const uint64 Ticks = static_cast<uint64>(TimeTicks);
		FILETIME FileTime{};
		FileTime.dwLowDateTime = static_cast<DWORD>(Ticks);
		FileTime.dwHighDateTime = static_cast<DWORD>(Ticks >> 32);

		SYSTEMTIME Utc{};
		if (!FileTimeToSystemTime(&FileTime, &Utc))
		{
			return "<invalid-time>";
		}

		char Buffer[48]{};
		std::snprintf(Buffer, sizeof(Buffer), "%04u-%02u-%02uT%02u:%02u:%02u.%03lluZ", static_cast<unsigned>(Utc.wYear),
		              static_cast<unsigned>(Utc.wMonth), static_cast<unsigned>(Utc.wDay),
		              static_cast<unsigned>(Utc.wHour), static_cast<unsigned>(Utc.wMinute),
		              static_cast<unsigned>(Utc.wSecond),
		              static_cast<unsigned long long>((Ticks % 10000000ULL) / 10000ULL));
		return Buffer;
	}

	FReplyLogBatch::FReplyLogBatch() noexcept
	{
		GReplyLogBatch = this;
	}
	FReplyLogBatch::~FReplyLogBatch()
	{
		Flush();
		GReplyLogBatch = nullptr;
	}

	void FReplyLogBatch::Flush()
	{
		if (GServiceLog && !GBinaryLog.Write(Binary))
		{
			std::fprintf(GServiceLog, "[Argus] ERROR agent binary.write_failed\n");
		}
		if (!Text.empty())
		{
			std::fwrite(Text.data(), 1, Text.size(), Output);
			Text.clear();
		}
	}

	bool FReplyLogBatch::Append(FILE* Stream, const std::string& Time, const char* Level, const char* Event,
	                            const char* Format, va_list Args)
	{
		if (Stream != Output)
		{
			Flush();
			Output = Stream;
		}

		char Body[1024];
		va_list Copy;
		va_copy(Copy, Args);
		const int Length = std::vsnprintf(Body, sizeof(Body), Format, Copy);
		va_end(Copy);
		if (Length < 0)
		{
			return false;
		}

		const size_t LineStart = Text.size();
		Text.append("[Argus] ").append(Time).append(" ").append(Level).append(" agent ").append(Event).append(" ");
		if (static_cast<size_t>(Length) < sizeof(Body))
		{
			Text.append(Body, Length);
		}
		else
		{
			const size_t BodyStart = Text.size();
			Text.resize(BodyStart + Length + 1);
			va_copy(Copy, Args);
			const int Written = std::vsnprintf(Text.data() + BodyStart, Length + 1ull, Format, Copy);
			va_end(Copy);
			if (Written != Length)
			{
				Text.resize(LineStart);
				return false;
			}
			Text.pop_back();
		}
		Text.push_back('\n');
		return true;
	}

	void Log(FILE* Stream, int64 TimeTicks, const char* Level, const char* Event, const char* Format, ...)
	{
		FILE* Output = GServiceLog != nullptr ? GServiceLog : Stream;
		const std::string Time = FormatTime(TimeTicks);
		va_list Args;
		va_start(Args, Format);
		if (GReplyLogBatch && GReplyLogBatch->Append(Output, Time, Level, Event, Format, Args))
		{
			va_end(Args);
			return;
		}
		if (GReplyLogBatch)
		{
			GReplyLogBatch->Flush();
		}
		_lock_file(Output);
		std::fprintf(Output, "[Argus] %s %s agent %s ", Time.c_str(), Level, Event);
		std::vfprintf(Output, Format, Args);
		va_end(Args);
		std::fputc('\n', Output);
		_unlock_file(Output);
	}

	std::string EscapeForLog(const std::string& Text)
	{
		constexpr char Hex[] = "0123456789ABCDEF";
		std::string Result;
		Result.reserve(Text.size());
		for (unsigned char Byte : Text)
		{
			switch (Byte)
			{
			case '\\':
				Result += "\\\\";
				break;
			case '"':
				Result += "\\\"";
				break;
			case '\n':
				Result += "\\n";
				break;
			case '\r':
				Result += "\\r";
				break;
			case '\t':
				Result += "\\t";
				break;
			default:
				if (Byte < 0x20 || Byte == 0x7F)
				{
					Result += "\\x";
					Result += Hex[Byte >> 4];
					Result += Hex[Byte & 0x0F];
				}
				else
				{
					Result += static_cast<char>(Byte);
				}
				break;
			}
		}
		return Result;
	}

	std::string FormatProcessText(const uint8* Buffer, uint64 Offset, uint64 ByteCount, const char* EmptyText)
	{
		if (ByteCount == 0)
		{
			return EmptyText;
		}
		const size_t CharCount = static_cast<size_t>(ByteCount / sizeof(WCHAR));
		std::wstring Wide(CharCount, L'\0');
		std::memcpy(Wide.data(), Buffer + static_cast<size_t>(Offset), static_cast<size_t>(ByteCount));
		const int CharacterCount = static_cast<int>(CharCount);
		const int Utf8Bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Wide.data(), CharacterCount, nullptr,
		                                          0, nullptr, nullptr);
		if (Utf8Bytes <= 0)
		{
			return "<invalid-utf16>";
		}
		std::string Utf8(static_cast<size_t>(Utf8Bytes), '\0');
		if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Wide.data(), CharacterCount, Utf8.data(), Utf8Bytes,
		                        nullptr, nullptr) != Utf8Bytes)
		{
			return "<invalid-utf16>";
		}
		return EscapeForLog(Utf8);
	}

	bool OpenServiceLog()
	{
		PWSTR ProgramData = nullptr;
		if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramData, KF_FLAG_DEFAULT, nullptr, &ProgramData)))
		{
			return false;
		}
		std::wstring Path(ProgramData);
		CoTaskMemFree(ProgramData);
		return OpenServiceLogAt(Path + L"\\Argus");
	}

	bool OpenServiceLogAt(const std::wstring& Directory)
	{
		const std::wstring Path = Directory + L"\\Agent.log";
		GServiceLog = _wfsopen(Path.c_str(), L"ab", _SH_DENYWR);
		if (GServiceLog == nullptr)
		{
			return false;
		}
		std::setvbuf(GServiceLog, nullptr, _IONBF, 0);
		int64 RecoveredBytes = 0;
		if (!GBinaryLog.Open((Directory + L"\\Agent.bin").c_str(), RecoveredBytes))
		{
			Log(stderr, 0, "ERROR", "binary.open_failed", "cannot open or validate Agent.bin");
			CloseServiceLog();
			return false;
		}
		if (RecoveredBytes)
		{
			Log(stderr, 0, "WARN", "binary.tail_recovered", "discarded_bytes=%lld", RecoveredBytes);
		}
		return true;
	}

	void CloseServiceLog()
	{
		GBinaryLog.Close();
		if (GBinaryLog.HasFailed())
		{
			Log(stderr, 0, "ERROR", "binary.failed", "event log incomplete");
		}
		std::fclose(GServiceLog);
		GServiceLog = nullptr;
	}
}
