#pragma once

#include "Core/Public/Templates/TypeTraits.h"
#include "Kernel/Public/Misc/KernelDefines.h"

// In-memory process identities and typed log payloads. Agent wire metadata and
// serialization belong to the transport layer.

enum class ESecurityProcessRegisterResult : uint8
{
	Registered,
	AlreadyRegistered,
	Unavailable,
	AllocationFailed,
	NotFound,
	IdentityMismatch,
	Exited,
};

// The event tag selects the active event payload. These values are independent
// of Sigma's wire EEventType.
enum class ESecurityEventType : uint8
{
	SE_None            = 0,
	SE_ProcessCreate   = 1,
	SE_ProcessExit     = 2,
	SE_ThreadCreate    = 3,
	SE_ImageLoad       = 4,
	SE_FileOpen        = 5, // IRP_MJ_CREATE also opens existing files.
	SE_FileCleanup     = 6,
	SE_FileClose       = 7,
	SE_FileRead        = 8,
	SE_FileWrite       = 9,
	SE_HandleCreate    = 10,
	SE_HandleDuplicate = 11,
};

enum class ESecurityCallbackPhase : uint8
{
	Notify = 0,
	Pre = 1,
	Post = 2,
};

enum class ESecurityPolicyMatch : uint8
{
	NotEvaluated = 0,
	NoPolicy = 1,
	Matched = 2,
	Unavailable = 3,
};

enum class ESecurityDecisionEffect : uint8
{
	NoChange = 0,
	Block = 1,
	RemoveRights = 2,
};

namespace Argus::Security
{
	constexpr bool SupportsSecurityAccessEffect(ESecurityEventType Event, ESecurityDecisionEffect Effect) noexcept
	{
		switch (Event)
		{
		case ESecurityEventType::SE_ProcessCreate:
		case ESecurityEventType::SE_FileOpen:
			return Effect == ESecurityDecisionEffect::NoChange || Effect == ESecurityDecisionEffect::Block;
		case ESecurityEventType::SE_HandleCreate:
		case ESecurityEventType::SE_HandleDuplicate:
			return Effect == ESecurityDecisionEffect::NoChange || Effect == ESecurityDecisionEffect::RemoveRights;
		default:
			return false;
		}
	}

	inline constexpr uint32 MaxSecurityLogNameChars = 128;
}

struct FSecurityProcessInstanceKey
{
	uint32 ProcessId = 0;
	int64 CreatedAt = 0;
};

// Identity of one selected process instance. Policy definitions and
// per-instance bindings live outside this record.
struct FSecurityProcess
{
	FSecurityProcessInstanceKey Key{};
	FSecurityProcessInstanceKey Creator{};
};

// Event payloads own only bounded values. Callback objects and borrowed
// UNICODE_STRING buffers must be copied before publishing.
struct FSecurityProcessEventLog
{
	FSecurityProcessInstanceKey Process{};
	FSecurityProcessInstanceKey Initiator{};
	uint16 ImagePathBytes = 0;
	WCHAR ImagePath[Argus::Security::MaxSecurityLogNameChars]{};
};

struct FSecurityThreadEventLog
{
	FSecurityProcessInstanceKey Process{};
	uint32 ThreadId = 0;
};

struct FSecurityImageEventLog
{
	FSecurityProcessInstanceKey Process{};
	uint64 ImageBase = 0;
	uint64 ImageSize = 0;
	uint16 ImagePathBytes = 0;
	WCHAR ImagePath[Argus::Security::MaxSecurityLogNameChars]{};
};

struct FSecurityFileEventLog
{
	FSecurityProcessInstanceKey Initiator{};
	ACCESS_MASK DesiredAccess = 0;
	uint64 Offset = 0;
	uint32 Length = 0;
	uint16 PathBytes = 0;
	bool bPathAvailable = false;
	WCHAR Path[Argus::Security::MaxSecurityLogNameChars]{};
};

struct FSecurityHandleEventLog
{
	uint8 TargetKind = 0; // ESecurityTargetKind.
	FSecurityProcessInstanceKey Recipient{};
	FSecurityProcessInstanceKey Initiator{};
	FSecurityProcessInstanceKey SourceOwner{};
	FSecurityProcessInstanceKey TargetProcess{};
	uint32 TargetThreadId = 0;
	ACCESS_MASK OriginalDesiredAccess = 0;
	ACCESS_MASK DesiredAccess = 0;
	bool bKernelHandle = false;
};

namespace Argus::Security
{
	union USecurityEventLogPayload
	{
		FSecurityProcessEventLog Process;
		FSecurityThreadEventLog Thread;
		FSecurityImageEventLog Image;
		FSecurityHandleEventLog Handle;
		FSecurityFileEventLog File;

		FORCEINLINE constexpr USecurityEventLogPayload() noexcept 
			: Process{} 
		{
		}

		FORCEINLINE explicit constexpr USecurityEventLogPayload(const FSecurityProcessEventLog& Value) noexcept : Process(Value) {}
		FORCEINLINE explicit constexpr USecurityEventLogPayload(const FSecurityThreadEventLog& Value)	 noexcept : Thread(Value) {}
		FORCEINLINE explicit constexpr USecurityEventLogPayload(const FSecurityImageEventLog& Value)   noexcept : Image(Value) {}
		FORCEINLINE explicit constexpr USecurityEventLogPayload(const FSecurityHandleEventLog& Value)  noexcept : Handle(Value) {}
		FORCEINLINE explicit constexpr USecurityEventLogPayload(const FSecurityFileEventLog& Value)	 noexcept : File(Value) {}
	};
}

namespace Argus::Security::TypeTraits
{
	namespace Private
	{
		template <auto PayloadMember>
		struct TSecurityPayloadMember
		{
			static constexpr auto Member = PayloadMember;
			using Type = typename TRemoveCVReference<decltype(USecurityEventLogPayload{}.*Member)>::Type;
		};
	}

	template <ESecurityEventType EventType>
	struct TSecurityEventPayloadType;

	template <>
	struct TSecurityEventPayloadType<ESecurityEventType::SE_ProcessCreate>
		: Private::TSecurityPayloadMember<&USecurityEventLogPayload::Process> {};

	template <>
	struct TSecurityEventPayloadType<ESecurityEventType::SE_ProcessExit>
		: Private::TSecurityPayloadMember<&USecurityEventLogPayload::Process> {};

	template <>
	struct TSecurityEventPayloadType<ESecurityEventType::SE_ThreadCreate>
		: Private::TSecurityPayloadMember<&USecurityEventLogPayload::Thread> {};

	template <>
	struct TSecurityEventPayloadType<ESecurityEventType::SE_ImageLoad>
		: Private::TSecurityPayloadMember<&USecurityEventLogPayload::Image> {};

	template <>
	struct TSecurityEventPayloadType<ESecurityEventType::SE_FileOpen>
		: Private::TSecurityPayloadMember<&USecurityEventLogPayload::File> {};

	template <>
	struct TSecurityEventPayloadType<ESecurityEventType::SE_FileCleanup>
		: Private::TSecurityPayloadMember<&USecurityEventLogPayload::File> {};

	template <>
	struct TSecurityEventPayloadType<ESecurityEventType::SE_FileClose>
		: Private::TSecurityPayloadMember<&USecurityEventLogPayload::File> {};

	template <>
	struct TSecurityEventPayloadType<ESecurityEventType::SE_FileRead>
		: Private::TSecurityPayloadMember<&USecurityEventLogPayload::File> {};

	template <>
	struct TSecurityEventPayloadType<ESecurityEventType::SE_FileWrite>
		: Private::TSecurityPayloadMember<&USecurityEventLogPayload::File> {};

	template <>
	struct TSecurityEventPayloadType<ESecurityEventType::SE_HandleCreate>
		: Private::TSecurityPayloadMember<&USecurityEventLogPayload::Handle> {};

	template <>
	struct TSecurityEventPayloadType<ESecurityEventType::SE_HandleDuplicate>
		: Private::TSecurityPayloadMember<&USecurityEventLogPayload::Handle> {};
}

struct FSecurityLogRecord
{
	friend struct FQueuedSecurityLog;

	template <ESecurityEventType InType, ESecurityCallbackPhase InPhase>
	friend struct TSecurityLogRecord;

public:
	FORCEINLINE constexpr FSecurityLogRecord() noexcept
		: EventType(ESecurityEventType::SE_None)
		, Phase(ESecurityCallbackPhase::Notify)
		, Event{}
	{
	}

	constexpr FSecurityLogRecord(const FSecurityLogRecord&) noexcept = default;

	FORCEINLINE constexpr ESecurityEventType GetEventType() const noexcept { return EventType; }
	FORCEINLINE constexpr ESecurityCallbackPhase GetPhase() const noexcept { return Phase; }

	template <ESecurityEventType InType>
	NODISCARD FORCEINLINE constexpr const typename Argus::Security::TypeTraits::TSecurityEventPayloadType<InType>::Type* GetEvent() const noexcept
	{
		using Traits = Argus::Security::TypeTraits::TSecurityEventPayloadType<InType>;
		return EventType == InType ? &(Event.*Traits::Member) : nullptr;
	}

private:
	template <typename PayloadType>
	FORCEINLINE constexpr FSecurityLogRecord(ESecurityEventType InType, ESecurityCallbackPhase InPhase, const PayloadType& Value) noexcept
		: EventType(InType)
		, Phase(InPhase)
		, Event(Value)
	{
	}
	
	// Allow queue entry copies without exposing assignment through a base reference.
	FSecurityLogRecord& operator=(const FSecurityLogRecord&) noexcept = default;

private:
	ESecurityEventType EventType;
	ESecurityCallbackPhase Phase;

	Argus::Security::USecurityEventLogPayload Event;
};

template <ESecurityEventType InType, ESecurityCallbackPhase InPhase>
struct TSecurityLogRecord final : 
	public FSecurityLogRecord
{
	static_assert(InType != ESecurityEventType::SE_None, "Invalid security event type");

private:
	using Traits = Argus::Security::TypeTraits::TSecurityEventPayloadType<InType>;

public:
	using PayloadType = typename Traits::Type;

	static constexpr ESecurityEventType Type = InType;
	static constexpr ESecurityCallbackPhase Phase = InPhase;

public:
	FORCEINLINE explicit constexpr TSecurityLogRecord(const PayloadType& Value) noexcept
		: FSecurityLogRecord(InType, InPhase, Value)
	{
	}

public:
	FORCEINLINE constexpr const PayloadType& GetEvent() const noexcept
	{
		return Event.*Traits::Member;
	}

	FORCEINLINE void SetEvent(const PayloadType& Value) noexcept
	{
		Event.*Traits::Member = Value;
	}
};

using FBlockedProcessCreateLog = TSecurityLogRecord<ESecurityEventType::SE_ProcessCreate, ESecurityCallbackPhase::Notify>;
using FBlockedFileOpenLog = TSecurityLogRecord<ESecurityEventType::SE_FileOpen, ESecurityCallbackPhase::Pre>;
