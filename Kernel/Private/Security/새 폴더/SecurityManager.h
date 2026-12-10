#pragma once

#include "Kernel/Public/Misc/KernelDefines.h"
#include "Kernel/Private/Protection/Rule.h"
#include "SecurityProcessRules.h"
#include "Kernel/Private/Security/새 폴더/SecurityStorageTypes.h"
#include "Kernel/Private/Security/새 폴더/SecurityLogQueue.h"
#include "Kernel/Private/Security/새 폴더/SecurityProcessRegistry.h"
#include "Kernel/Private/Security/SecurityImageRules.h"

enum class ESecurityTargetKind : uint8
{
	Process,
	Thread,
	File,
};

struct FSecurityExecutionResult
{
	uint32 DetectionRuleIndex = static_cast<uint32>(INDEX_NONE);
	bool HasActorRule = false;
	bool BlockCreation = false;
	bool ReduceActorRights = false;
	bool ReduceTargetRights = false;
	bool HasImageRule = false;
	bool NeedsImageContentVerification = false;
};

struct FSecurityProcessView
{
	// Object is borrowed for this evaluation only. PID alone is not an identity.
	PEPROCESS Object = nullptr;
	uint32 ProcessId = 0;
	int64 CreatedAt = 0;

public:
	FORCEINLINE static FSecurityProcessView FromObject(PEPROCESS Process) noexcept
	{
		if (!Process)
		{
			return {};
		}

		return { Process, HandleToULong(PsGetProcessId(Process)), PsGetProcessCreateTimeQuadPart(Process) };
	}
};

struct FSecurityProcessCreateView
{
	FSecurityProcessView Initiator{}; // CreatingThreadId.UniqueProcess.
	FSecurityProcessView Child{};
	PCUNICODE_STRING ImagePath = nullptr; // Borrowed from the creation callback.
	PCUNICODE_STRING CommandLine = nullptr;
	bool bExactImagePathAvailable = false;
};

struct FSecurityProcessExitView
{
	FSecurityProcessView Exiting{};
};

struct FSecurityImageCreateView
{
	// Actor is the process receiving the mapping. Pointers are borrowed for Execute.
	FSecurityProcessView Actor{};
	PCUNICODE_STRING ImagePath = nullptr;
	const IMAGE_INFO* ImageInfo = nullptr;
	PFILE_OBJECT FileObject = nullptr; // Optional extended image information.
};

struct FSecurityHandleView
{
	ESecurityTargetKind TargetKind = ESecurityTargetKind::Process;

	// For duplicate, A is Recipient. Initiator and SourceOwner may differ from A.
	FSecurityProcessView Recipient{};
	FSecurityProcessView Initiator{};
	FSecurityProcessView SourceOwner{};
	FSecurityProcessView TargetProcess{};
	PETHREAD TargetThread = nullptr;

	ACCESS_MASK OriginalDesiredAccess = 0;
	ACCESS_MASK DesiredAccess = 0;
	bool bKernelHandle = false;
};

struct FSecurityHandleCreateView : FSecurityHandleView {};
struct FSecurityHandleDuplicateView : FSecurityHandleView {};

struct FSecurityFileOpenView
{
	FSecurityProcessView Initiator{};
	PFILE_OBJECT FileObject = nullptr; // Borrowed; not a durable identity.
	PCUNICODE_STRING NormalizedPath = nullptr; // Borrowed; may be unavailable.
	ACCESS_MASK DesiredAccess = 0;
	bool bPathAvailable = false;
};

// Indexes are meaningful only together with PolicyGeneration. The audit
// consumer must retain that generation's ID catalog or copy stable IDs.
struct FSecurityRuleReference
{
	uint32 PolicyIndex = 0;
	uint32 RuleIndex = 0;
	bool bAuditOnly = false;
};

inline constexpr uint32 MaxRecordedSecurityRules = 8;

struct FSecurityDecision
{
	ESecurityPolicyMatch Match = ESecurityPolicyMatch::NotEvaluated;
	ESecurityDecisionEffect Effect = ESecurityDecisionEffect::NoChange;
	ACCESS_MASK RightsToRemove = 0;
	uint64 PolicyGeneration = 0;
	uint32 ReasonCode = 0;

	// Every matching rule affects the decision. Only the first bounded set is
	// copied into the record; TotalMatchedRules exposes audit truncation.
	uint32 TotalMatchedRules = 0;
	uint32 RecordedRules = 0;
	FSecurityRuleReference Rules[MaxRecordedSecurityRules]{};
};

class FSecurityManager
{
public:
	/**
	 * @brief Construct the manager and its queue and process registry.
	 * @param PoolTag Pool tag passed to both containers for their allocations.
	 */
	FORCEINLINE explicit FSecurityManager(uint32 PoolTag) noexcept
		: LogQueue(PoolTag)
		, ProcessRegistry(PoolTag)
		, ProcessRules(PoolTag)
		, ImageRules(PoolTag)
	{
	}

	FSecurityManager(const FSecurityManager&) = delete;
	FSecurityManager& operator=(const FSecurityManager&) = delete;

public:
	NODISCARD FORCEINLINE const FSecurityProcessRules& GetProcessRules() const noexcept 
	{ 
		return ProcessRules; 
	}

	/**
	 * @brief Publish a process rule keyed by the ordered actor and target.
	 * @param Actor Requesting process, or nullptr for any actor.
	 * @param Target Target process, or nullptr for any target.
	 * @param Flags Actions for this registration.
	 * @param[out] AlreadyRegistered True when the key already exists. Its flags are preserved.
	 * @pre IRQL <= APC_LEVEL. Keep concrete endpoints live through registration.
	 * @return True when a new rule was inserted. At least one endpoint must be concrete.
	 */
	bool RegisterProcessRule(PEPROCESS Actor, PEPROCESS Target, Argus::Policy::EProcessPolicyFlags Flags, bool& AlreadyRegistered) noexcept;

	bool RegisterImageRule(FSecurityImageRule&& Rule) noexcept
	{
		return ImageRules.Register(MoveTemp(Rule));
	}

	
public:
	/**
	 * @brief Allocate the security log queue slots during driver startup.
	 * @pre Call before callbacks or consumers can access the queue.
	 * @return True if the queue is ready, including after a previous successful call.
	 */
	NODISCARD FORCEINLINE bool InitializeStorage() noexcept
	{
		return LogQueue.Initialize();
	}

	/**
	 * @brief Access the queue used to publish and consume security records.
	 * @return A reference to the queue owned by this manager, valid for its lifetime.
	 */
	NODISCARD FORCEINLINE FSecurityLogQueue& GetLogQueue() noexcept { return LogQueue; }

	/**
	 * @brief Check whether the event type supports the requested access effect.
	 * @param Operation Security event type to check.
	 * @param Effect Access effect requested by the policy.
	 * @return True if the event and effect form a supported pair.
	 */
	NODISCARD static FORCEINLINE constexpr bool Supports(ESecurityEventType Operation, ESecurityDecisionEffect Effect) noexcept
	{
		return Argus::Security::SupportsSecurityAccessEffect(Operation, Effect);
	}

	/**
	 * @brief Register the child process already selected for protection by the caller.
	 * @param Request Creation callback view with a borrowed child object and creator identity.
	 * @pre IRQL <= APC_LEVEL. The child object must remain valid during the call.
	 * @return Registered, AlreadyRegistered, Unavailable for a missing identity, or AllocationFailed.
	 */
	ESecurityProcessRegisterResult RegisterSelectedProcess(const FSecurityProcessCreateView& Request) noexcept;

	/**
	 * @brief Register a live process after checking both its PID and creation time.
	 * @param ExpectedKey Process instance supplied by an authenticated Agent.
	 * @pre The caller authenticates the Agent before invoking this method. Call at IRQL <= APC_LEVEL.
	 * @return Registered or AlreadyRegistered on success. NotFound, IdentityMismatch and Exited
	 * distinguish lookup and lifetime failures. Unavailable and AllocationFailed report other failures.
	 */
	ESecurityProcessRegisterResult RegisterSelectedProcessById(const FSecurityProcessInstanceKey& ExpectedKey) noexcept;

public:
	/**
	 * @brief Check process creation detection rules before evaluating child-creation restrictions.
	 * @param View Creating process, child, command line, and image path when an exact path is available.
	 * @pre IRQL <= APC_LEVEL. Borrowed objects and strings remain valid for this call.
	 * @return The first matching detection rule index, or the process-rule decision when no detection rule matches.
	 */
	FSecurityExecutionResult Execute(const FSecurityProcessCreateView& View) const noexcept;

	/**
	 * @brief Receive an image mapping notification for the process receiving the image.
	 * @param View Receiving process, image metadata, and optional image path and file object.
	 * @pre IRQL <= APC_LEVEL. Callback data remains valid for this call.
	 * @return HasImageRule reports any match and HasActorRule reports an actor-specific match.
	 * With image metadata, BlockCreation reports a policy denial and takes precedence over
	 * NeedsImageContentVerification. Without metadata only the match flags are populated.
	 */
	FSecurityExecutionResult Execute(const FSecurityImageCreateView& View) noexcept;

	/**
	 * @brief Evaluate access restrictions when a process or thread handle is opened.
	 * @param View Recipient of the new handle and the target process or thread.
	 * @pre IRQL <= APC_LEVEL. Borrowed objects remain valid for this call.
	 * @return Matching process-rule flags used by the callback to reduce the new handle's access.
	 */
	FSecurityExecutionResult Execute(const FSecurityHandleCreateView& View) const noexcept;

	/**
	 * @brief Evaluate access restrictions for the destination handle in a duplication request.
	 * @param View Recipient identifies the policy actor, which may differ from the initiator and source handle owner.
	 * @pre IRQL <= APC_LEVEL. Borrowed objects remain valid for this call.
	 * @return Matching process-rule flags used by the callback to reduce the duplicate handle's access.
	 */
	FSecurityExecutionResult Execute(const FSecurityHandleDuplicateView& View) const noexcept;

public:
	/**
	 * @brief Remove the exiting process's rules and process registry entry.
	 * @param View Exiting process instance supplied by the process exit callback.
	 * @pre IRQL <= APC_LEVEL. The process object remains valid for this call.
	 */
	void Execute(const FSecurityProcessExitView& View) noexcept;

	/**
	 * @brief Look up a selected process by its PID and creation time.
	 * @param Process Borrowed process object identifying the instance to find.
	 * @param[out] OutProcess Receives a copy of the registered identity on success.
	 * @pre IRQL <= APC_LEVEL.
	 * @return True if the instance was found. On failure OutProcess retains its previous value.
	 */
	NODISCARD bool TryGetProcess(PEPROCESS Process, FSecurityProcess& OutProcess) const noexcept;

	/**
	 * @brief Evaluate built-in detection rules in catalog order until one matches.
	 * @tparam Event Selects the field order defined by TEventStructure<Event>.
	 * @param Values Counted strings in structure order. Pass nullptr for an unavailable field.
	 * Their buffers must remain valid through the call.
	 * @pre IRQL <= APC_LEVEL.
	 * @return First matching catalog index, or uint32(INDEX_NONE) if no rule matches.
	 * Rules with missing fields or invalid input are skipped.
	 */
	template <Argus::Policy::EEventType Event, typename... ValueTypes>
	NODISCARD FORCEINLINE uint32 FindFirstMatchingDetectionRule(ValueTypes... Values) const noexcept
	{
		using namespace Argus::Policy::Detection;
		if (KeGetCurrentIrql() > APC_LEVEL)
		{
			return static_cast<uint32>(INDEX_NONE);
		}

		const FStringView Fields[] = { FStringView{Values}... };
		return FindFirstMatchingRule([&Fields](const FRule& Rule) noexcept
		{
			return EvaluateDetectionRule<Event>(Rule, Fields) == EEvaluateResult::Match;
		});
	}

public:
	/**
	 * @brief Search the built-in rules in index order using the caller's predicate.
	 * @param Inspector Called synchronously with each visited const FRule&.
	 * Returning true stops the search immediately.
	 * @return Index of the first accepted rule, or uint32(INDEX_NONE) if none is accepted.
	 */
	template <typename InspectorType>
	NODISCARD FORCEINLINE uint32 FindFirstMatchingRule(InspectorType&& Inspector) const noexcept
	{
		const auto Rules = BuiltInDetectionRules.GetRules();
		for (uint32 RuleIndex = 0; RuleIndex < Rules.Num(); ++RuleIndex)
		{
			const bool bMatch = ::Invoke(Inspector, Rules[RuleIndex]);
			if (bMatch)
			{
				return RuleIndex;
			}
		}

		return static_cast<uint32>(INDEX_NONE);
	}

	NODISCARD static NTSTATUS ShouldAllowProcess(PEPROCESS Process);

	NODISCARD static NTSTATUS ShouldAllowProcessAccess(PEPROCESS HandleOwner, PEPROCESS TargetProcess);

private:
	FSecurityExecutionResult EvaluateHandle(const FSecurityHandleView& View) const noexcept;
	FSecurityExecutionResult EvaluateProcessRules(PEPROCESS Actor, PEPROCESS Target,
		Argus::Policy::EProcessPolicyFlags ActorAction, Argus::Policy::EProcessPolicyFlags TargetAction) const noexcept;

	FSecurityLogQueue LogQueue;
	
	FSecurityProcessRegistry ProcessRegistry;
	
	FSecurityProcessRules ProcessRules;

	FSecurityImageRules ImageRules;

	Argus::Policy::Detection::FBuiltInDetectionRules BuiltInDetectionRules;

private:
	/**
	 * @brief Clear selected access rights on existing process handles matching the owner and target.
	 * @param HandleOwner Process whose handle table to scan, or nullptr to scan the owners collected
	 *        from a system process snapshot. Collection skips unresolved PIDs and creation-time mismatches.
	 * @param InOptTargetProcess Process the handle must refer to, or nullptr for any other process.
	 * @param RightsToRemove Access bits to clear from each matching handle's granted rights.
	 * @pre At least one process argument must be supplied. A null HandleOwner requires PASSIVE_LEVEL.
	 * @details Skips handles identified as kernel handles, handles to the owner itself, and
	 *          owner-target pairs exempted by ShouldAllowProcessAccess.
	 * @return STATUS_INVALID_PARAMETER if both process arguments are null, or the initialization
	 *         error if the owner list cannot be prepared. Once scanning begins, returns the first
	 *         enumeration or reduction failure across owners, or STATUS_SUCCESS if none occurs
	 *         (including when no handle matches). Remaining owners are scanned after a failure,
	 *         and earlier access reductions remain in effect.
	 * @warning This operation modifies private Windows kernel structures whose layout can vary by OS build.
	 * The update can fail. Restrict calls to the authorized policy-enforcement path on validated builds.
	 */
	NODISCARD NTSTATUS WIntlReduceTargetProcessMasksImpl(PEPROCESS HandleOwner, PEPROCESS InOptTargetProcess, ACCESS_MASK RightsToRemove);

private:
	/**
	 * @brief Process one new image mapping under the supplied rule. Registering a rule does
	 * not revisit images already mapped before registration.
	 * @param Process Live process receiving the mapping. Must equal ImageInfo.Actor.Object.
	 * @param ImageInfo Borrowed load notification with image metadata and an optional path.
	 * @param Rule Actor, image scope, trusted signing levels, and content verification option.
	 *
	 * A concrete actor selects one process instance. MatchAny covers all new image loads in
	 * that instance. MatchFileOnly selects the specified file and MatchDirectoryTree selects
	 * files beneath the directory. A null actor with a file or tree scope matches new loads
	 * across processes in Execute. A null actor with MatchAny is invalid.
	 *
	 * Intended trust policy: a trusted signing level allows the image without a content check.
	 * TrustNone exempts no signing level. For an untrusted image, deny when
	 * bVerifyContentsIfUntrusted is false. Otherwise allow a match with the backing file
	 * (including an unsigned image), deny a confirmed mismatch, and treat an unavailable
	 * comparison as indeterminate.
	 *
	 * @note This implementation requires a concrete matching Rule.Actor even for path rules.
	 * It does not yet implement the trust and content decision sequence described above.
	 * @return STATUS_INVALID_PARAMETER for invalid input, STATUS_FAIL_CHECK for an actor or
	 * scope mismatch, or the resulting operation status. Success alone does not establish
	 * that the image contents were verified.
	 */
	NODISCARD NTSTATUS ApplyImageProtections(PEPROCESS Process, const FSecurityImageCreateView& ImageInfo, const FSecurityImageRule& Rule) noexcept;

	//NODISCARD NTSTATUS ApplyImageProtectionsImpl(TPageArray<PEPROCESS> Processes, PVOID ImageBase, PFILE_OBJECT FileObject);
	NODISCARD NTSTATUS ApplyImageProtectionsImpl(PEPROCESS Processes, PVOID ImageBase, PFILE_OBJECT FileObject, bool bVerifyContentsIfUntrusted);

	//NODISCARD NTSTATUS ApplyImageProtectionsImplWhenApcsDisabled(TPageArray<PEPROCESS> Processes, PVOID ImageBase, PFILE_OBJECT FileObject);
	NODISCARD NTSTATUS ApplyImageProtectionsImplWhenApcsDisabled(PEPROCESS Processes, PVOID ImageBase, PFILE_OBJECT FileObject, bool bVerifyContentsIfUntrusted);
};
