#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/Logging/AgentLog.h"
#include "Agent/Private/Logging/AgentTrace.h"
#include "Agent/Private/Logging/BinaryLogReader.h"
#include "Agent/Private/Logging/BinaryLogWriter.h"
#include "Agent/Private/Minifilter/FileLogWorker.h"
#include "Agent/Private/Notify/ObjectEvents.h"
#include "Agent/Private/Notify/ImageThreadEvents.h"
#include "Agent/Private/Notify/ProcessEvents.h"
#include "Agent/Private/Notify/RegistryEvents.h"

TRACELOGGING_DEFINE_PROVIDER(GArgusAgentTrace, "Argus.Agent.LogTests",
	(0x6880d5ed, 0x3416, 0x4321, 0x92, 0x27, 0x0c, 0x1b, 0x8a, 0xc0, 0x6b, 0xf5));

#define CHECK(Expression) do { if (!(Expression)) { std::fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #Expression); return 1; } } while (false)

int wmain(int Argc, wchar_t** Argv)
{
	using namespace Argus::Agent;
	using namespace Argus::DeviceControl;
	namespace FS = std::filesystem;
	CHECK(Argc == 2);
	const FS::path Directory(Argv[1]);
	CHECK(FS::create_directory(Directory));
	const auto Path = Directory / "Agent.bin";
	CHECK(OpenServiceLogAt(Directory.wstring()));
	const wchar_t Name[] = L"\uD55C\uAE00\0A";
	const auto* Data = reinterpret_cast<const uint8*>(Name);
	constexpr uint32 Bytes = sizeof(Name) - sizeof(wchar_t);
	FProtectedProcessMap Processes;
	FProcessEventLog ProcessLog;
	{
		FReplyLogBatch Batch;
		FProcessNotifyRecord Process{};
		Process.ProcessId = 77;
		Process.CreatedAt = 123;
		Process.NotifyType = Argus::Notify::EProcessNotifyType::Create;
		Process.ImageFileNameBytes = Bytes;
		Process.CommandLineBytes = Bytes;
		Process.PolicyStatus = Argus::Policy::EPolicyStatus::AccessBlocked;
		ProcessLog.LogProcessNotify(Data, Process, Processes);
		LogProcessDetection(Data, Process);
		Processes[77] = {123, 22};
		Process.NotifyType = Argus::Notify::EProcessNotifyType::Exit;
		Process.ExitedAt = 124;
		ProcessLog.LogProcessNotify(Data, Process, Processes);
		CHECK(Processes.empty());

		FRegistryNotifyRecord Registry{};
		Registry.KeyNameBytes = Bytes;
		Registry.Decision = Argus::Notify::ERegistryDecision::Blocked;
		LogRegistryRecord(Data, Registry);
		FObjectOperationNotifyRecord Object{};
		Object.DesiredAccessBeforePolicy = 7;
		LogObjectOperationRecord(Object);
		FImageNotifySlot Image{};
		Image.Record.LoadedAt = 125;
		Image.Record.ProcessId = 77;
		Image.Record.ImageSize = 0x100002000ULL;
		Image.Record.ImageBaseAddress = 0x7ff700001000ULL;
		Image.Record.ImageFileNameBytes = Bytes;
		std::memcpy(Image.ImageFileName, Data, Bytes);
		LogImageNotify(Image);
		FThreadNotifyRecord Thread{};
		Thread.ProcessId = 77;
		Thread.ThreadId = 89;
		Thread.CreatedAt = 126;
		Thread.NotifyType = Argus::Notify::EThreadNotifyType::Created;
		LogThreadNotify(Thread);
		Thread.NotifyType = Argus::Notify::EThreadNotifyType::Exited;
		Thread.ExitedAt = 127;
		LogThreadNotify(Thread);
		Thread.NotifyType = Argus::Notify::EThreadNotifyType::Unknown;
		LogThreadNotify(Thread);
		for (uint32 Size : {0u, 3u, 258u})
		{
			Image.Record.ImageFileNameBytes = Size;
			LogImageNotify(Image);
		}
		Log(stderr, 0, "WARN", "test.diagnostic", "count=%d", 1);
	}

	FFileLogWorker Worker;
	Worker.Start();
	for (int Index = 0; Index < 64; ++Index)
	{
		FFileLogBatch Files;
		Files.Payload.assign(Data, Data + Bytes);
		Files.Records.emplace_back().FilePathName.Bytes = Bytes;
		Files.Reads.emplace_back().ByteOffset = -42;
		Files.Writes.emplace_back().bIsWriteThrough = 1;
		Files.Cleanups.emplace_back().HasCompletion = 1;
		Files.Closes.emplace_back().RequestorPid = 99;
		Worker.Enqueue(std::move(Files));
		FReplyLogBatch Batch;
		FRegistryNotifyRecord Registry{};
		LogRegistryRecord(Data, Registry);
	}
	Worker.Finish();
	CloseServiceLog();
	CHECK(!HasServiceLogFailed());
	std::ifstream Text(Directory / "Agent.log");
	const std::string Diagnostics{std::istreambuf_iterator<char>(Text), {}};
	CHECK(Diagnostics.find("test.diagnostic") != std::string::npos);
	CHECK(Diagnostics.find("image.invalid_name_length") != std::string::npos);
	CHECK(Diagnostics.find("thread.unknown_notification") != std::string::npos);
	CHECK(Diagnostics.find("AUDIT") == std::string::npos && Diagnostics.find("BLOCK") == std::string::npos);

	FBinaryLogReader Reader;
	FILE* Input = nullptr;
	CHECK(_wfopen_s(&Input, Path.c_str(), L"rb") == 0);
	CHECK(Reader.Open(Input));
	constexpr uint64 Count = 12 + 64 * 6;
	unsigned FileCounts[5]{};
	for (uint64 Index = 1; Index <= Count; ++Index)
	{
		CHECK(Reader.Next() == ELogReadResult::Record);
		CHECK(Reader.GetSequence() == Index);
		const auto& Raw = Reader.GetRecord();
		FLogRecordHeader Header{};
		std::memcpy(&Header, Raw.data(), sizeof(Header));
		CHECK(Header.RecordBytes % 8 == 0);
		if (Index == 1)
		{
			CHECK(Header.EventType == ELogEventType::ProcessDenied && Header.Level == ELogLevel::Block);
			CHECK(Header.Timestamp == 123);
			FProcessLogRecord Event{};
			std::memcpy(&Event, Raw.data() + sizeof(Header), sizeof(Event));
			CHECK(Event.ProcessId == 77 && Event.Image.Bytes == Bytes && Event.CommandLine.Bytes == Bytes);
			CHECK(std::memcmp(Raw.data() + Event.Image.Offset, Data, Bytes) == 0);
			CHECK(std::memcmp(Raw.data() + Event.CommandLine.Offset, Data, Bytes) == 0);
		}
		if (Index == 7 || (Index >= 10 && Index <= 12))
		{
			CHECK(Header.EventType == ELogEventType::ImageLoad && Header.Timestamp == 125);
			CHECK(Header.Level == ELogLevel::Audit);
			FImageLoadLogRecord Event{};
			std::memcpy(&Event, Raw.data() + sizeof(Header), sizeof(Event));
			CHECK(Event.ProcessId == 77 && Event.ImageSize == 0x100002000ULL);
			CHECK(Event.ImageBaseAddress == 0x7ff700001000ULL);
			if (Index == 7)
			{
				CHECK(Event.Image.Bytes == Bytes && Event.Image.Offset == sizeof(Header) + sizeof(Event));
				CHECK(std::memcmp(Raw.data() + Event.Image.Offset, Data, Bytes) == 0);
			}
			else
			{
				CHECK(!Event.Image.Bytes && !Event.Image.Offset);
			}
		}
		if (Index == 8 || Index == 9)
		{
			CHECK(Header.EventType == (Index == 8 ? ELogEventType::ThreadCreate : ELogEventType::ThreadExit));
			CHECK(Header.Timestamp == (Index == 8 ? 126 : 127) && Header.Level == ELogLevel::Audit);
			FThreadLogRecord Event{};
			std::memcpy(&Event, Raw.data() + sizeof(Header), sizeof(Event));
			CHECK(Event.ProcessId == 77 && Event.ThreadId == 89);
		}
		if (Header.EventType >= ELogEventType::FileCreate && Header.EventType <= ELogEventType::FileClose)
		{
			++FileCounts[static_cast<uint16>(Header.EventType) - static_cast<uint16>(ELogEventType::FileCreate)];
		}
	}
	for (unsigned Entries : FileCounts)
	{
		CHECK(Entries == 64);
	}
	CHECK(Reader.Next() == ELogReadResult::End);
	std::fclose(Input);

	FBinaryLogWriter Writer;
	int64 Recovered = 0;
	CHECK(Writer.Open(Path.c_str(), Recovered) && Recovered == 0);
	FLogSerializer Batch;
	Batch.Append(ELogEventType::FileClose, 999, FFileIoLogRecord{});
	CHECK(Writer.Write(Batch));
	Writer.Close();
	const auto Length = FS::file_size(Path);
	const auto Tail = Directory / "Tail.bin";
	for (uint32 Cut : {1u, 8u, 80u, 111u})
	{
		FS::copy_file(Path, Tail, FS::copy_options::overwrite_existing);
		FS::resize_file(Tail, Length - Cut);
		CHECK(Writer.Open(Tail.c_str(), Recovered) && Recovered == 112 - Cut);
		CHECK(FS::file_size(Tail) == Length - 112);
		Batch.Append(ELogEventType::FileClose, 999, FFileIoLogRecord{});
		CHECK(Writer.Write(Batch));
		Writer.Close();
		CHECK(_wfopen_s(&Input, Tail.c_str(), L"rb") == 0);
		CHECK(Reader.Open(Input) && Reader.FindAppendPosition() && Reader.GetSequence() == Count + 1);
		std::fclose(Input);
	}
	for (auto Offset : {Length - 1, Length - 112, uintmax_t(4)})
	{
		FS::copy_file(Path, Tail, FS::copy_options::overwrite_existing);
		std::fstream Bad(Tail, std::ios::in | std::ios::out | std::ios::binary);
		Bad.seekp(Offset);
		Bad.put('\x7f');
		Bad.close();
		CHECK(!Writer.Open(Tail.c_str(), Recovered));
		CHECK(FS::file_size(Tail) == Length);
	}
	// Two 48-byte records per generation. A single batch crosses nine boundaries.
	const auto Rotation = Directory / "Rotation";
	CHECK(FS::create_directory(Rotation));
	const auto Active = Rotation / "Agent.bin";
	FBinaryLogWriter Small(120);
	CHECK(Small.Open(Active.c_str(), Recovered));
	for (int Index = 1; Index <= 19; ++Index)
		Batch.Append(ELogEventType::ThreadCreate, Index, FThreadLogRecord{});
	CHECK(Small.Write(Batch));
	CHECK(Small.Generation() == 9);
	Small.Close();
	CHECK(!FS::exists(Rotation / "Agent.008.bin"));
	for (int Index = 0; Index <= 7; ++Index)
	{
		const auto Part = Index ? Rotation / ("Agent.00" + std::to_string(Index) + ".bin") : Active;
		CHECK(FS::file_size(Part) == (Index ? 120u : 72u));
		CHECK(_wfopen_s(&Input, Part.c_str(), L"rb") == 0 && Reader.Open(Input));
		for (int N = 0; N < (Index ? 2 : 1); ++N)
		{
			CHECK(Reader.Next() == ELogReadResult::Record);
			FLogRecordHeader Header{};
			std::memcpy(&Header, Reader.GetRecord().data(), sizeof(Header));
			CHECK(Header.Timestamp == 19 - Index * 2 + N);
		}
		CHECK(Reader.Next() == ELogReadResult::End);
		std::fclose(Input);
	}
	const auto Old = Rotation / "Agent.007.bin";
	FS::last_write_time(Old, FS::file_time_type::clock::now() - std::chrono::hours(192));
	CHECK(Small.Open(Active.c_str(), Recovered) && !FS::exists(Old));
	Batch.Append(ELogEventType::ThreadExit, 20, FThreadLogRecord{});
	CHECK(Small.Write(Batch) && FS::file_size(Active) == 120);
	Small.Close();
	CHECK(Small.Open(Active.c_str(), Recovered) && FS::file_size(Active) == 24);
	Small.Close();
	CHECK(FS::file_size(Rotation / "Agent.001.bin") == 120);
	// An idle log that already expired must not remain in slot 1 after restart.
	const auto Idle = Directory / "Idle.bin";
	FS::copy_file(Path, Idle);
	{
		std::fstream Stream(Idle, std::ios::in | std::ios::out | std::ios::binary);
		Stream.seekp(offsetof(FLogFileHeader, CreatedAt));
		const int64 OldTime = 1;
		Stream.write(reinterpret_cast<const char*>(&OldTime), sizeof(OldTime));
	}
	FS::last_write_time(Idle, FS::file_time_type::clock::now() - std::chrono::hours(192));
	CHECK(Writer.Open(Idle.c_str(), Recovered));
	CHECK(FS::file_size(Idle) == sizeof(FLogFileHeader));
	CHECK(!FS::exists(Directory / "Idle.001.bin"));
	Writer.Close();
	// A reply buffer is reused before the matching exit arrives.
	const auto Lifecycle = Directory / "Lifecycle";
	CHECK(FS::create_directory(Lifecycle));
	CHECK(OpenServiceLogAt(Lifecycle.wstring()));
	using EType = Argus::Notify::EProcessNotifyType;
	FProcessNotifyRecord Create{};
	Create.NotifyType = EType::Create;
	Create.ProcessId = 42;
	Create.CreatedAt = 100;
	Create.ParentProcessId = 12;
	Create.CreatingProcessId = 13;
	Create.CommandLineOffset = 2;
	Create.CommandLineBytes = 4;
	Create.ImageFileNameOffset = 6;
	Create.ImageFileNameBytes = 2;
	uint8 Reply[]{0, 0, 'a', 0, 'b', 0, 'c', 0};
	{
		FReplyLogBatch First;
		Processes[13] = {90, 1};
		ProcessLog.RecordName(42, 100, Reply + 6, 2); // Startup snapshot precedes queued create.
		ProcessLog.LogProcessNotify(Reply, Create, Processes);
		Create.CreatedAt = 200;
		ProcessLog.LogProcessNotify(Reply, Create, Processes);
	}
	Processes.clear();
	std::memset(Reply, 0, sizeof(Reply));
	{
		FReplyLogBatch Second;
		FProcessNotifyRecord Exit{};
		Exit.NotifyType = EType::Exit;
		Exit.ProcessId = 42;
		Exit.ExitedAt = 300;
		Exit.ExitCode = 17;
		ProcessLog.LogProcessNotify(Reply, Exit, Processes); // Missing time
		Exit.CreatedAt = 150;
		ProcessLog.LogProcessNotify(Reply, Exit, Processes); // Wrong time
		Exit.CreatedAt = 100;
		Exit.ProcessId = 43;
		ProcessLog.LogProcessNotify(Reply, Exit, Processes); // Wrong PID
		Exit.ProcessId = 42;
		Processes[42] = {200, 12};
		ProcessLog.LogProcessNotify(Reply, Exit, Processes);
		CHECK(Processes.count(42) == 1);
		Exit.CreatedAt = 200;
		ProcessLog.LogProcessNotify(Reply, Exit, Processes);
		CHECK(Processes.empty());
		Exit.NotifyType = EType::Both;
		Exit.CreatedAt = 250;
		ProcessLog.LogProcessNotify(Reply, Exit, Processes);
		Create.CreatedAt = 400;
		Create.CreationStatus = 0xc0000001u;
		ProcessLog.LogProcessNotify(Reply, Create, Processes);
		Create.CreatedAt = 500;
		Create.ImageFileNameBytes = 0;
		Create.CreationStatus = 0;
		ProcessLog.LogProcessNotify(Reply, Create, Processes);
	}
	ProcessLog.FlushPending();
	CloseServiceLog();
	CHECK(!HasServiceLogFailed());
	CHECK(_wfopen_s(&Input, (Lifecycle / "Agent.bin").c_str(), L"rb") == 0);
	CHECK(Reader.Open(Input));
	using E = ELogEventType;
	for (int64 CreatedAt : {100, 200})
	{
		CHECK(Reader.Next() == ELogReadResult::Record);
		const auto& Raw = Reader.GetRecord();
		FLogRecordHeader Header{};
		FProcessInfoLogRecord Info{};
		std::memcpy(&Header, Raw.data(), sizeof(Header));
		CHECK(Header.EventType == E::ProcessInfo && Header.Timestamp == CreatedAt);
		std::memcpy(&Info, Raw.data() + sizeof(Header), sizeof(Info));
		CHECK(Info.ProcessId == 42 && Info.Image.Bytes == 2);
		CHECK(std::memcmp(Raw.data() + Info.Image.Offset, L"c", 2) == 0);
	}
	const E Expected[]{E::ProcessExit, E::ProcessExit, E::ProcessExit, E::ProcessLifecycle,
		E::ProcessLifecycle, E::ProcessUnregister, E::ProcessLifecycle, E::ProcessFailed, E::ProcessCreate};
	for (size_t Index = 0; Index < std::size(Expected); ++Index)
	{
		CHECK(Reader.Next() == ELogReadResult::Record);
		const auto& Raw = Reader.GetRecord();
		FLogRecordHeader Header{};
		FProcessLogRecord Event{};
		std::memcpy(&Header, Raw.data(), sizeof(Header));
		CHECK(Header.EventType == Expected[Index]);
		std::memcpy(&Event, Raw.data() + sizeof(Header), sizeof(Event));
		if (Index == 3 || Index == 4)
		{
			CHECK(Event.CreatedAt == (Index == 3 ? 100 : 200) && Header.Timestamp == Event.CreatedAt);
			CHECK(Event.bHasExit && Event.ExitedAt == 300 && Event.ExitCode == 17);
			CHECK(Event.ProcessId == 42 && Event.ParentProcessId == 12);
			CHECK(Event.CreatorRole == ELogProcessRole::Protected);
			CHECK(Event.Image.Bytes == 2 && std::memcmp(Raw.data() + Event.Image.Offset, L"c", 2) == 0);
			CHECK(Event.CommandLine.Bytes == 4 && std::memcmp(Raw.data() + Event.CommandLine.Offset, L"ab", 4) == 0);
		}
		if (Index == 8)
		{
			CHECK(Event.CreatedAt == 500 && !Event.bHasExit);
		}
	}
	CHECK(Reader.Next() == ELogReadResult::End);
	std::fclose(Input);
	std::printf("Binary log tests passed\n");
	return 0;
}
