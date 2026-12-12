#include "Agent/Private/Logging/AgentLog.h"
#include "Agent/Private/Logging/AgentTrace.h"
#include "Agent/Private/Logging/BinaryLogReader.h"
#include "Agent/Private/Logging/BinaryLogWriter.h"
#include "Agent/Private/Minifilter/FileLogWorker.h"
#include "Agent/Private/Notify/ObjectEvents.h"
#include "Agent/Private/Notify/ProcessEvents.h"
#include "Agent/Private/Notify/RegistryEvents.h"
#include <filesystem>
#include <fstream>
#include <iterator>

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
	{
		FReplyLogBatch Batch;
		FProcessNotifyRecord Process{};
		Process.ProcessId = 77;
		Process.CreatedAt = 123;
		Process.NotifyType = Argus::Notify::EProcessNotifyType::Create;
		Process.ImageFileNameBytes = Bytes;
		Process.CommandLineBytes = Bytes;
		Process.PolicyStatus = Argus::Policy::EPolicyStatus::AccessBlocked;
		LogProcessNotify(Data, Process, Processes);
		LogProcessDetection(Data, Process);
		Processes[77] = {123, 22};
		Process.NotifyType = Argus::Notify::EProcessNotifyType::Exit;
		Process.ExitedAt = 124;
		LogProcessNotify(Data, Process, Processes);
		CHECK(Processes.empty());

		FRegistryNotifyRecord Registry{};
		Registry.KeyNameBytes = Bytes;
		Registry.Decision = Argus::Notify::ERegistryDecision::Blocked;
		LogRegistryRecord(Data, Registry);
		FObjectOperationNotifyRecord Object{};
		Object.DesiredAccessBeforePolicy = 7;
		LogObjectOperationRecord(Object);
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
	CHECK(Diagnostics.find("AUDIT") == std::string::npos && Diagnostics.find("BLOCK") == std::string::npos);

	FBinaryLogReader Reader;
	FILE* Input = nullptr;
	CHECK(_wfopen_s(&Input, Path.c_str(), L"rb") == 0);
	CHECK(Reader.Open(Input));
	constexpr uint64 Count = 6 + 64 * 6;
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
	std::printf("Binary log tests passed\n");
	return 0;
}
