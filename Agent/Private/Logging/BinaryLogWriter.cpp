#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/Logging/BinaryLogWriter.h"
#include "Agent/Private/Logging/BinaryLogReader.h"

namespace Argus::Agent
{
	FBinaryLogWriter::~FBinaryLogWriter()
	{
		Close();
	}

	static constexpr int64 Hour = 3600LL * 10000000;
	static constexpr int64 Retention = 7 * 24 * Hour;

	static int64 Ticks(FILETIME Time)
	{
		int64 Value;
		std::memcpy(&Value, &Time, sizeof(Value));
		return Value;
	}

	static int64 NowTicks()
	{
		FILETIME Now{};
		GetSystemTimePreciseAsFileTime(&Now);
		return Ticks(Now);
	}

	// Work backwards so a failed move never overwrites a newer generation.
	bool FBinaryLogWriter::MaintainArchives(bool Rotate, int64 Now)
	{
		const auto Base = ActivePath.substr(0, ActivePath.find_last_of(L'.'));
		auto Archive = [&](int Index) { return Base + L".00" + std::to_wstring(Index) + L".bin"; };
		for (int Index = 7; Index >= 1; --Index)
		{
			const auto Path = Archive(Index);
			HANDLE Handle = CreateFileW(Path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
				nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (Handle == INVALID_HANDLE_VALUE)
			{
				if (GetLastError() == ERROR_FILE_NOT_FOUND) continue;
				return false;
			}
			BY_HANDLE_FILE_INFORMATION Info{};
			FLogFileHeader Header{};
			DWORD Read = 0;
			const bool Valid = GetFileInformationByHandle(Handle, &Info) && Info.nNumberOfLinks == 1 &&
				!(Info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
				ReadFile(Handle, &Header, sizeof(Header), &Read, nullptr) && Read == sizeof(Header) &&
				Header.Magic == LogMagic && Header.MajorVersion == 1 && Header.MinorVersion == 0 &&
				Header.HeaderBytes == sizeof(Header) && Header.Flags == 0;
			CloseHandle(Handle);
			if (!Valid) return false;
			if (Ticks(Info.ftLastWriteTime) <= Now - Retention || (Rotate && Index == 7))
			{
				if (!DeleteFileW(Path.c_str())) return false;
			}
			else if (Rotate && !MoveFileW(Path.c_str(), Archive(Index + 1).c_str()))
			{
				return false;
			}
		}
		NextCleanup = Now + Hour;
		return !Rotate || MoveFileW(ActivePath.c_str(), Archive(1).c_str());
	}

	bool FBinaryLogWriter::RotateFile(int64 Now)
	{
		Close();
		int64 Unused = 0;
		if (bFailed || !MaintainArchives(true, Now)) return false;
		// A service returning after a long outage may have just archived an expired file.
		if (CreatedAt <= Now - Retention && !MaintainArchives(false, Now)) return false;
		if (!OpenStream(Unused, true)) return false;
		++FileGeneration;
		return true;
	}

	bool FBinaryLogWriter::Open(const wchar_t* Path, int64& RecoveredBytes)
	{
		if (File) return false;
		ActivePath = Path;
		bFailed = false;
		if (!OpenStream(RecoveredBytes, false)) return false;
		const int64 Now = NowTicks();
		const bool Rotate = LengthBytes >= MaxBytes || CreatedAt <= Now - Retention;
		if (!(Rotate ? RotateFile(Now) : MaintainArchives(false, Now)))
		{
			Close();
			return false;
		}
		return true;
	}

	bool FBinaryLogWriter::OpenStream(int64& RecoveredBytes, bool Fresh)
	{
		RecoveredBytes = 0;
		Sequence = 0;
		const HANDLE Handle = CreateFileW(ActivePath.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr,
			Fresh ? CREATE_NEW : OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (Handle == INVALID_HANDLE_VALUE)
		{
			return false;
		}
		BY_HANDLE_FILE_INFORMATION Info{};
		if (!GetFileInformationByHandle(Handle, &Info) || Info.nNumberOfLinks != 1 ||
			(Info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
		{
			CloseHandle(Handle);
			return false;
		}
		const int Descriptor = _open_osfhandle(reinterpret_cast<intptr_t>(Handle), _O_RDWR | _O_BINARY);
		if (Descriptor < 0)
		{
			CloseHandle(Handle);
			return false;
		}
		File = _fdopen(Descriptor, "r+b");
		if (!File)
		{
			_close(Descriptor);
			return false;
		}
		std::setvbuf(File, nullptr, _IONBF, 0);
		const int64 Length = _filelengthi64(_fileno(File));
		if (Length == 0)
		{
			FLogFileHeader Header{};
			Header.CreatedAt = CreatedAt = NowTicks();
			LengthBytes = sizeof(Header);
			if (std::fwrite(&Header, 1, sizeof(Header), File) == sizeof(Header))
			{
				return true;
			}
		}
		else if (Length > 0)
		{
			FBinaryLogReader Reader;
			if (Reader.Open(File) && Reader.FindAppendPosition())
			{
				const int64 End = Reader.GetPosition();
				if ((End == Length || _chsize_s(_fileno(File), End) == 0) && _fseeki64(File, End, SEEK_SET) == 0)
				{
					RecoveredBytes = Length - End;
					Sequence = Reader.GetSequence();
					CreatedAt = Reader.GetCreatedAt();
					LengthBytes = End;
					return true;
				}
			}
		}
		Close();
		return false;
	}

	bool FBinaryLogWriter::Write(FLogSerializer& Batch)
	{
		auto& Bytes = Batch.Bytes;
		if (Bytes.empty() && !Batch.bInvalid)
		{
			return true;
		}

		// The poller and file worker share one stream. Assign sequence numbers in commit order.
		std::lock_guard<std::mutex> Guard(Mutex);
		if (!File || bFailed || Batch.bInvalid)
		{
			bFailed = true;
			return false;
		}
		const int64 Now = NowTicks();
		if ((CreatedAt <= Now - Retention && !RotateFile(Now)) ||
			(Now >= NextCleanup && !MaintainArchives(false, Now)))
		{
			bFailed = true;
			return false;
		}
		// Keep bulk writes, splitting only at complete record boundaries.
		size_t Start = 0;
		auto FlushTo = [&](size_t End)
		{
			const size_t Count = End - Start;
			if (Count && std::fwrite(Bytes.data() + Start, 1, Count, File) != Count) return false;
			LengthBytes += Count;
			Start = End;
			return true;
		};
		for (size_t Offset = 0; Offset < Bytes.size();)
		{
			uint32 Size;
			std::memcpy(&Size, Bytes.data() + Offset, sizeof(Size));
			if (Size + sizeof(FLogFileHeader) > MaxBytes ||
				(LengthBytes + (Offset - Start) + Size > MaxBytes && (!FlushTo(Offset) || !RotateFile(Now))))
			{
				bFailed = true;
				return false;
			}
			++Sequence;
			std::memcpy(Bytes.data() + Offset + offsetof(FLogRecordHeader, Sequence), &Sequence, sizeof(Sequence));
			Offset += Size;
		}
		const bool bWritten = FlushTo(Bytes.size());
		Bytes.clear();
		bFailed = !bWritten;
		return bWritten;
	}

	void FBinaryLogWriter::Close()
	{
		if (File)
		{
			if (std::fclose(File) != 0)
			{
				bFailed = true;
			}
			File = nullptr;
		}
	}
}
