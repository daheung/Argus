#include "Agent/Public/Misc/Defines.h"
#include "Agent/Private/Protection/ProcessRegistration.h"
#include "Agent/Private/Logging/AgentLog.h"
#include "Core/Public/DeviceControl/DeviceControlDefines.h"
#include "Core/Public/DeviceControl/Protocols/RegisterProcessRuleProtocol.h"
#include "Core/Public/DeviceControl/Protocols/RegisterImageRuleProtocol.h"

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
		constexpr wchar_t TestDllName[] = L"probe_dll.dll";
		constexpr uint32 NameBytes = sizeof(TestDllName) - sizeof(wchar_t);
		Argus::DeviceControl::FRegisterImageRule Rule{};
		Rule.Actor = {EProcessSelector::Any, 0, 0};
		Rule.Scope = ESecurityImageMatchScope::MatchFileNameOnly;
		Rule.TrustSet = ESecurityImageTrustSet::TrustNone;
		Rule.ImagePathBytes = NameBytes;
		uint8 Request[sizeof(Rule) + NameBytes];
		std::memcpy(Request, &Rule, sizeof(Rule));
		std::memcpy(Request + sizeof(Rule), TestDllName, NameBytes);
		DWORD BytesReturned = 0;
		if (!DeviceIoControl(Device, Argus::DeviceControl::IoctlCodeRegisterImageRule,
			Request, sizeof(Request), nullptr, 0, &BytesReturned, nullptr))
		{
			Log(stderr, 0, "ERROR", "image.rule_register_failed", "actor=any filename=\"%ls\" win32=%lu", TestDllName, GetLastError());
			return;
		}
		Log(stdout, 0, "INFO", "image.test_rule_registered", "actor=any filename=\"%ls\"", TestDllName);
	}

	void RegisterAndTrackProtectedProcess(HANDLE Device, FProtectedProcessMap& Processes,
		uint32 Pid, int64 CreatedAt, uint32 ParentPid)
	{
		const auto Result = RegisterProtectedProcess(Device, Pid, CreatedAt);
		if (Result == ERegisterProtectedResult::Failed)
			return;
		Processes.insert_or_assign(Pid, FTrackedProtectedProcess{CreatedAt, ParentPid});
		if (Result == ERegisterProtectedResult::Registered)
			Log(stdout, 0, "INFO", "process.register", "role=protected pid=%u parent=%u image=\"%ls\"", Pid, ParentPid, ProtectedExecutableName);
	}

	void SnapshotRunningProcesses(FProcessEventLog& ProcessLog, HANDLE Device, FProtectedProcessMap* RegisterTargets)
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
		FReplyLogBatch Batch;
		std::wstring Path(32768, L'\0');
		while (HasEntry)
		{
			const bool Candidate = RegisterTargets &&
				CompareStringOrdinal(Entry.szExeFile, -1, ProtectedExecutableName, -1, TRUE) == CSTR_EQUAL;
			if (Candidate || (Entry.th32ProcessID && FReplyLogBatch::GetBinary()))
			{
				HANDLE Process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, Entry.th32ProcessID);
				if (Process)
				{
					DWORD Length = static_cast<DWORD>(Path.size());
					FILETIME Created{}, Exited{}, Kernel{}, User{};
					if (QueryFullProcessImageNameW(Process, 0, Path.data(), &Length) &&
						GetProcessTimes(Process, &Created, &Exited, &Kernel, &User))
					{
						const WCHAR* Slash = std::wcsrchr(Path.c_str(), L'\\');
						const auto* Name = Slash ? Slash + 1 : Path.c_str();
						const int64 CreatedAt = static_cast<int64>((static_cast<uint64>(Created.dwHighDateTime) << 32) | Created.dwLowDateTime);
						ProcessLog.RecordName(Entry.th32ProcessID, CreatedAt,
							reinterpret_cast<const uint8*>(Name), std::wcslen(Name) * sizeof(WCHAR));
						if (Candidate && CompareStringOrdinal(Name, -1, ProtectedExecutableName, -1, TRUE) == CSTR_EQUAL)
						{
							RegisterAndTrackProtectedProcess(Device, *RegisterTargets, Entry.th32ProcessID, CreatedAt,
								Entry.th32ParentProcessID);
						}
					}
					else if (Candidate)
						Log(stderr, 0, "WARN", "process.snapshot_query_failed", "pid=%lu win32=%lu", Entry.th32ProcessID, GetLastError());
					CloseHandle(Process);
				}
				else if (Candidate)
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
