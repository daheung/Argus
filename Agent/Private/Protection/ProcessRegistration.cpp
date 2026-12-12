#include "Agent/Private/Protection/ProcessRegistration.h"
#include "Agent/Private/Logging/AgentLog.h"
#include <TlHelp32.h>
#include "Core/Public/DeviceControl/DeviceControlDefines.h"
#include "Core/Public/DeviceControl/Protocols/RegisterProcessRuleProtocol.h"
#include "Core/Public/DeviceControl/Protocols/RegisterImageRuleProtocol.h"
#include <cstring>

namespace Argus::Agent
{
	constexpr WCHAR ProtectedExecutableName[] = L"maruexe.local.exe";
	enum class ERegisterProtectedResult : uint8
	{
		Failed,
		Registered,
		AlreadyRegistered,
	};

	bool MatchesProtectedExecutable(const uint8* Buffer,
		const Argus::DeviceControl::FProcessNotifyRecord& Record)
	{
		if (Record.NotifyType != Argus::Notify::EProcessNotifyType::Create ||
			static_cast<int32>(Record.CreationStatus) < 0)
		{
			return false;
		}
		const size_t NameBytes = static_cast<size_t>(Record.ImageFileNameBytes);
		if (NameBytes == 0)
		{
			return false;
		}
		constexpr int TargetNameChars = static_cast<int>(sizeof(ProtectedExecutableName) / sizeof(WCHAR) - 1);
		if (NameBytes / sizeof(WCHAR) != TargetNameChars)
		{
			return false;
		}
		WCHAR ImageName[TargetNameChars]{};
		std::memcpy(ImageName, Buffer + static_cast<size_t>(Record.ImageFileNameOffset), NameBytes);
		return CompareStringOrdinal(ImageName, TargetNameChars,
			ProtectedExecutableName, TargetNameChars, TRUE) == CSTR_EQUAL;
	}

	using Argus::DeviceControl::FRegisterProcessRule;
	using Argus::DeviceControl::EProcessSelector;
	using Argus::DeviceControl::ERegisterProcessStatus;

	bool SendProcessRule(HANDLE Device, FRegisterProcessRule Request, ERegisterProcessStatus& Status)
	{
		Argus::DeviceControl::FOutRegisterProcess Response{};
		DWORD Bytes = 0;
		if (!DeviceIoControl(Device, Argus::DeviceControl::IoctlCodeRegisterProcessRule,
			&Request, sizeof(Request), &Response, sizeof(Response), &Bytes, nullptr))
		{
			Log(stderr, 0, "ERROR", "process.rule_ioctl_failed", "win32=%lu", GetLastError());
			return false;
		}
		if (Bytes != sizeof(Response))
		{
			Log(stderr, 0, "ERROR", "process.rule_invalid_reply", "bytes=%lu", Bytes);
			return false;
		}
		Status = Response.Status;
		return true;
	}

	ERegisterProtectedResult RegisterProtectedProcess(HANDLE Device, uint32 ProcessId, int64 CreatedAt)
	{
		using F = Argus::Policy::EProcessPolicyFlags;
		FRegisterProcessRule Request{};
		Request.Target = {EProcessSelector::Instance, ProcessId, CreatedAt};
		Request.Flags = static_cast<F>(static_cast<uint32>(F::TargetReduceProcessHandleRights) |
			static_cast<uint32>(F::TargetReduceThreadHandleRights));
		ERegisterProcessStatus Status{};
		if (!SendProcessRule(Device, Request, Status)) return ERegisterProtectedResult::Failed;
		if (Status == ERegisterProcessStatus::Success) return ERegisterProtectedResult::Registered;
		if (Status == ERegisterProcessStatus::AlreadyRegistered) return ERegisterProtectedResult::AlreadyRegistered;
		Log(stderr, 0, "ERROR", "process.register_failed", "pid=%u status=%u", ProcessId, static_cast<uint32>(Status));
		return ERegisterProtectedResult::Failed;
	}

	void RegisterTestImageRule(HANDLE Device)
	{
		constexpr wchar_t TestDllPath[] = LR"(C:\ArgusTest\probe_dll.dll)";
		const wchar_t Drive[] = {TestDllPath[0], L':', L'\0'};
		std::vector<wchar_t> Target(32768);
		if (!QueryDosDeviceW(Drive, Target.data(), static_cast<DWORD>(Target.size())))
		{
			Log(stderr, 0, "ERROR", "image.test_path_failed", "path=\"%ls\" win32=%lu", TestDllPath, GetLastError());
			return;
		}
		// The image callback reports a native device path. The first DOS mapping is current.
		std::wstring Path(Target.data());
		Path += TestDllPath + 2;
		if (Path.size() > UINT16_MAX / sizeof(wchar_t))
		{
			Log(stderr, 0, "ERROR", "image.test_path_failed", "path=\"%ls\" reason=path_too_long", TestDllPath);
			return;
		}
		Argus::DeviceControl::FRegisterImageRule Rule{};
		Rule.Actor = {EProcessSelector::Any, 0, 0};
		Rule.Scope = ESecurityImageMatchScope::MatchFileOnly;
		Rule.TrustSet = ESecurityImageTrustSet::TrustNone;
		Rule.ImagePathBytes = static_cast<uint32>(Path.size() * sizeof(wchar_t));
		std::vector<uint8> Request(sizeof(Rule) + Rule.ImagePathBytes);
		std::memcpy(Request.data(), &Rule, sizeof(Rule));
		std::memcpy(Request.data() + sizeof(Rule), Path.data(), Rule.ImagePathBytes);
		DWORD BytesReturned = 0;
		if (!DeviceIoControl(Device, Argus::DeviceControl::IoctlCodeRegisterImageRule,
			Request.data(), static_cast<DWORD>(Request.size()), nullptr, 0, &BytesReturned, nullptr))
		{
			Log(stderr, 0, "ERROR", "image.rule_register_failed", "actor=any path=\"%ls\" win32=%lu", Path.c_str(), GetLastError());
			return;
		}
		Log(stdout, 0, "INFO", "image.test_rule_registered", "actor=any path=\"%ls\"", Path.c_str());
	}

	void RegisterAndTrackProtectedProcess(HANDLE Device, FProtectedProcessMap& Processes,
		uint32 Pid, int64 CreatedAt, uint32 ParentPid)
	{
		const auto Result = RegisterProtectedProcess(Device, Pid, CreatedAt);
		if (Result == ERegisterProtectedResult::Failed)
			return;
		Processes.insert_or_assign(Pid, FTrackedProtectedProcess{CreatedAt, ParentPid});
		Argus::DeviceControl::FRegisterImageRule ImageRule{};
		ImageRule.Actor = {EProcessSelector::Instance, Pid, CreatedAt};
		ImageRule.Scope = ESecurityImageMatchScope::MatchAny;
		ImageRule.TrustSet = ESecurityImageTrustSet::TrustMicrosoft | ESecurityImageTrustSet::TrustWindows |
			ESecurityImageTrustSet::TrustWindowsTCB;
		ImageRule.VerifyContentsIfUntrusted = 1;
		DWORD BytesReturned = 0;
		if (!DeviceIoControl(Device, Argus::DeviceControl::IoctlCodeRegisterImageRule,
			&ImageRule, sizeof(ImageRule), nullptr, 0, &BytesReturned, nullptr))
		{
			Log(stderr, 0, "ERROR", "image.rule_register_failed", "pid=%u win32=%lu", Pid, GetLastError());
		}
		if (Result == ERegisterProtectedResult::Registered)
			Log(stdout, 0, "INFO", "process.register", "role=protected pid=%u parent=%u image=\"%ls\"", Pid, ParentPid, ProtectedExecutableName);
	}

	void RegisterRunningProtectedProcesses(HANDLE Device, FProtectedProcessMap& Processes)
	{
		HANDLE Snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
		if (Snapshot == INVALID_HANDLE_VALUE)
		{
			Log(stderr, 0, "WARN", "process.snapshot_failed", "win32=%lu", GetLastError());
			return;
		}
		PROCESSENTRY32W Entry{};
		Entry.dwSize = sizeof(Entry);
		BOOL HasEntry = Process32FirstW(Snapshot, &Entry);
		while (HasEntry)
		{
			if (CompareStringOrdinal(Entry.szExeFile, -1, ProtectedExecutableName, -1, TRUE) == CSTR_EQUAL)
			{
				HANDLE Process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, Entry.th32ProcessID);
				if (Process)
				{
					std::wstring Path(32768, L'\0');
					DWORD Length = static_cast<DWORD>(Path.size());
					FILETIME Created{}, Exited{}, Kernel{}, User{};
					if (QueryFullProcessImageNameW(Process, 0, Path.data(), &Length) &&
						GetProcessTimes(Process, &Created, &Exited, &Kernel, &User))
					{
						const WCHAR* Slash = std::wcsrchr(Path.c_str(), L'\\');
						if (CompareStringOrdinal(Slash ? Slash + 1 : Path.c_str(), -1, ProtectedExecutableName, -1, TRUE) == CSTR_EQUAL)
						{
							const int64 CreatedAt = static_cast<int64>((static_cast<uint64>(Created.dwHighDateTime) << 32) | Created.dwLowDateTime);
							RegisterAndTrackProtectedProcess(Device, Processes, Entry.th32ProcessID, CreatedAt,
								Entry.th32ParentProcessID);
						}
					}
					else
						Log(stderr, 0, "WARN", "process.snapshot_query_failed", "pid=%lu win32=%lu", Entry.th32ProcessID, GetLastError());
					CloseHandle(Process);
				}
				else
					Log(stderr, 0, "WARN", "process.snapshot_open_failed", "pid=%lu win32=%lu", Entry.th32ProcessID, GetLastError());
			}
			HasEntry = Process32NextW(Snapshot, &Entry);
		}
		const DWORD Error = GetLastError();
		CloseHandle(Snapshot);
		if (Error != ERROR_NO_MORE_FILES)
			Log(stderr, 0, "WARN", "process.snapshot_failed", "win32=%lu", Error);
	}
}
