#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/DeviceControl/RuleRegistration.h"
#include "Agent/Private/Logging/AgentLog.h"
#include "Agent/Private/PolicyInterpreter/Rules.h"
#include "Core/Public/DeviceControl/DeviceControlDefines.h"

namespace Argus::Agent
{
	std::wstring DefaultRulePath()
	{
		PWSTR ProgramData = nullptr;
		if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramData, KF_FLAG_DEFAULT, nullptr, &ProgramData))) return {};
		std::wstring Path(ProgramData);
		CoTaskMemFree(ProgramData);
		return Path + L"\\Argus\\sigma_windows_policy.yml";
	}

	static const char* RegisterRuleStatusName(Argus::Policy::ERegisterRuleStatus Status)
	{
		using Argus::Policy::ERegisterRuleStatus;
		switch (Status)
		{
		case ERegisterRuleStatus::Success: return "success";
		case ERegisterRuleStatus::AlreadyRegistered: return "already_registered";
		case ERegisterRuleStatus::InvalidRule: return "invalid_rule";
		case ERegisterRuleStatus::UnsupportedEventType: return "unsupported_event_type";
		case ERegisterRuleStatus::UnsupportedField: return "unsupported_field";
		case ERegisterRuleStatus::UnsupportedMatch: return "unsupported_match";
		case ERegisterRuleStatus::LimitExceeded: return "limit_exceeded";
		case ERegisterRuleStatus::AllocationFailed: return "allocation_failed";
		case ERegisterRuleStatus::DuplicateIdConflict: return "duplicate_id_conflict";
		default: return "unknown_status";
		}
	}

	bool LoadAndRegisterRules(HANDLE Device, const std::wstring& Path, bool bExplicit)
	{
		if (Path.empty()) return !bExplicit;
		const DWORD Attributes = GetFileAttributesW(Path.c_str());
		if (Attributes == INVALID_FILE_ATTRIBUTES && !bExplicit)
		{
			const DWORD Code = GetLastError();
			if (Code == ERROR_FILE_NOT_FOUND || Code == ERROR_PATH_NOT_FOUND) return true;
		}
		Argus::Rules::FLoadResult Loaded;
		std::string Error;
		if (!Argus::Rules::LoadRulesFile(Path, Loaded, Error))
		{
			Log(stderr, 0, "ERROR", "rules.load_failed", "reason=%s", Error.c_str());
			return false;
		}
		Log(stdout, 0, "INFO", "rules.parsed", "documents=%u encodable=%zu rejected=%zu",
			Loaded.Documents, Loaded.Rules.size(), Loaded.Rejected.size());
		for (const auto& Rejection : Loaded.Rejected)
			Log(stderr, 0, "WARN", "rules.rejected", "reason=\"%s\"", Rejection.c_str());
		if (Loaded.Rules.empty()) return !bExplicit;
		size_t Registered = 0;
		// Each IOCTL sends one rule and its operation records; the acknowledgement describes that rule.
		for (const auto& Rule : Loaded.Rules)
		{
			std::vector<uint8_t> Request;
			try { Request = Argus::Rules::SerializeRule(Rule); }
			catch (const std::exception& Ex)
			{
				Log(stderr, 0, "WARN", "rules.rejected", "id=%s reason=\"%s\"", Rule.Id.c_str(), Ex.what());
				continue;
			}
			DWORD Returned = 0;
			Argus::DeviceControl::FRegisterRule Response{};
			if (!DeviceIoControl(Device, Argus::DeviceControl::IoctlCodeRegisterRule,
				Request.data(), static_cast<DWORD>(Request.size()),
				&Response, static_cast<DWORD>(sizeof(Response)), &Returned, nullptr))
			{
				const DWORD Code = GetLastError();
				Log(stderr, 0, "ERROR", "rules.register_failed", "id=%s win32=%lu registered=%zu remaining=%zu",
					Rule.Id.c_str(), Code, Registered, Loaded.Rules.size() - Registered);
				// The current driver returns ERROR_INVALID_FUNCTION for this IOCTL.
				// Do not claim any of the unsent rules were installed.
				return false;
			}
			if (Returned != sizeof(Response) ||
				Response.Version != Argus::DeviceControl::FRegisterRuleHeaderRP::HeaderVersion ||
				Response.TotalBytes != sizeof(Response))
			{
				Log(stderr, 0, "ERROR", "rules.register_failed", "id=%s reason=invalid_response bytes=%lu version=%u",
					Rule.Id.c_str(), Returned, Response.Version);
				return false;
			}
			if (Response.Status != Argus::Policy::ERegisterRuleStatus::Success &&
				Response.Status != Argus::Policy::ERegisterRuleStatus::AlreadyRegistered)
			{
				Log(stderr, 0, "ERROR", "rules.register_failed", "id=%s reason=%s status=%u predicate_index=%u instruction_index=%u registered=%zu",
					Rule.Id.c_str(), RegisterRuleStatusName(Response.Status), static_cast<uint32>(Response.Status),
					Response.FailedPredicateIndex, Response.FailedInstructionIndex, Registered);
				return false;
			}
			if (Response.FailedPredicateIndex != Argus::DeviceControl::RuleNoIndex ||
				Response.FailedInstructionIndex != Argus::DeviceControl::RuleNoIndex)
			{
				Log(stderr, 0, "ERROR", "rules.register_failed", "id=%s reason=invalid_success_response", Rule.Id.c_str());
				return false;
			}
			++Registered;
		}
		Log(stdout, 0, "INFO", "rules.registered", "count=%zu", Registered);
		return true;
	}
}
