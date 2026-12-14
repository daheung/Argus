#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/PolicyInterpreter/Rules.h"

namespace Argus::Rules
{
	bool LoadRulesFile(const std::wstring& Path, FLoadResult& Result, std::string& Error)
	{
		FILE* File = nullptr;
		if (_wfopen_s(&File, Path.c_str(), L"rb") != 0 || File == nullptr)
		{
			Error = "cannot open YAML file";
			return false;
		}
		if (std::fseek(File, 0, SEEK_END) != 0)
		{
			std::fclose(File);
			Error = "cannot size YAML file";
			return false;
		}
		const long Size = std::ftell(File);
		if (Size < 0 || Size > 64L * 1024 * 1024)
		{
			std::fclose(File);
			Error = "YAML file exceeds 64 MiB";
			return false;
		}
		std::rewind(File);
		std::string Data(static_cast<size_t>(Size), '\0');
		const size_t Read = std::fread(Data.data(), 1, Data.size(), File);
		std::fclose(File);
		if (Read != Data.size())
		{
			Error = "cannot read YAML file";
			return false;
		}
		if (Data.rfind("\xEF\xBB\xBF", 0) == 0)
		{
			Data.erase(0, 3);
		}
		Result = LoadRules(Data);
		return true;
	}
}
