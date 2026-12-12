#include <Windows.h>
#include "Agent/Private/Logging/BinaryLogWriter.h"
#include "Agent/Private/Logging/BinaryLogReader.h"
#include <io.h>
#include <fcntl.h>
#include <cstddef>

namespace Argus::Agent
{
	FBinaryLogWriter::~FBinaryLogWriter()
	{
		Close();
	}

	bool FBinaryLogWriter::Open(const wchar_t* Path, int64& RecoveredBytes)
	{
		RecoveredBytes = 0;
		Sequence = 0;
		bFailed = false;
		const HANDLE Handle = CreateFileW(Path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr,
			OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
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
			FILETIME Now{};
			GetSystemTimePreciseAsFileTime(&Now);
			FLogFileHeader Header{};
			std::memcpy(&Header.CreatedAt, &Now, sizeof(Now));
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
		for (size_t Offset = 0; Offset < Bytes.size();)
		{
			uint32 Size;
			std::memcpy(&Size, Bytes.data() + Offset, sizeof(Size));
			++Sequence;
			std::memcpy(Bytes.data() + Offset + offsetof(FLogRecordHeader, Sequence), &Sequence, sizeof(Sequence));
			Offset += Size;
		}
		const bool bWritten = std::fwrite(Bytes.data(), 1, Bytes.size(), File) == Bytes.size();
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
