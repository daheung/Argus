#include "Agent/Private/Launch/AgentRuntime.h"
#include "Agent/Private/Launch/AgentService.h"
#include "Agent/Private/Logging/BinaryLogReader.h"
#include "Agent/Private/PolicyInterpreter/Rules.h"
#include <cstdio>
#include <cwchar>
#include <share.h>

static int ValidateLog(const wchar_t* Path)
{
	FILE* File = _wfsopen(Path, L"rb", _SH_DENYNO);
	if (!File)
	{
		std::fprintf(stderr, "Cannot open binary log\n");
		return 1;
	}
	Argus::Agent::FBinaryLogReader Reader;
	using Argus::Agent::ELogReadResult;
	ELogReadResult Result = ELogReadResult::Invalid;
	if (Reader.Open(File))
	{
		do
		{
			Result = Reader.Next();
		} while (Result == ELogReadResult::Record);
	}
	std::fclose(File);
	if (Result != ELogReadResult::End)
	{
		std::fprintf(stderr, "%s log after %llu records\n",
			Result == ELogReadResult::Incomplete ? "Incomplete" : "Invalid", Reader.GetSequence());
		return 1;
	}
	std::printf("records=%llu bytes=%lld\n", Reader.GetSequence(), Reader.GetPosition());
	return 0;
}

int wmain(int Argc, wchar_t* Argv[])
{
	if (Argc == 3 && std::wcscmp(Argv[1], L"--validate-log") == 0)
	{
		return ValidateLog(Argv[2]);
	}
	if (Argc == 2 && std::wcscmp(Argv[1], L"--service") == 0)
	{
		return Argus::Agent::RunService();
	}
	if (Argc == 3 && (std::wcscmp(Argv[1], L"--sigma") == 0 || std::wcscmp(Argv[1], L"--validate-sigma") == 0))
	{
		const std::wstring Path(Argv[2]);
		if (std::wcscmp(Argv[1], L"--validate-sigma") == 0)
		{
			Argus::Rules::FLoadResult Loaded;
			std::string Error;
			if (!Argus::Rules::LoadRulesFile(Path, Loaded, Error))
			{
				std::fprintf(stderr, "%s\n", Error.c_str());
				return 1;
			}
			std::printf("documents=%u encodable=%zu rejected=%zu\n", Loaded.Documents, Loaded.Rules.size(),
			            Loaded.Rejected.size());
			for (const auto& Rejection : Loaded.Rejected)
			{
				std::printf("%s\n", Rejection.c_str());
			}
			return Loaded.Rules.empty() ? 1 : 0;
		}
		SetConsoleOutputCP(CP_UTF8);
		return Argus::Agent::RunAgent(nullptr, &Path);
	}
	if (Argc != 1)
	{
		std::fprintf(stderr, "Usage: ArgusAgent.exe [--service | --sigma <path> | --validate-sigma <path> | --validate-log <path>]\n");
		return 1;
	}
	SetConsoleOutputCP(CP_UTF8);
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	return Argus::Agent::RunAgent(nullptr);
}
