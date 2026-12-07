#pragma once

#include "Kernel/Public/Misc/KernelDefines.h"
#include "Kernel/Private/Protection/Rule.h"
#include "SecurityProcessRules.h"
#include "Kernel/Private/Security/새 폴더/SecurityStorageTypes.h"
#include "Kernel/Private/Security/새 폴더/SecurityLogQueue.h"
#include "Kernel/Private/Security/새 폴더/SecurityProcessRegistry.h"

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
};

struct FSecurityProcessView
{
	// Object is borrowed for this evaluation only. PID alone is not an identity.
	PEPROCESS Object = nullptr;
	uint32 ProcessId = 0;
	int64 CreatedAt = 0;

	static FSecurityProcessView FromObject(PEPROCESS Process) noexcept
	{
		if (!Process) return {};
		return {Process, HandleToULong(PsGetProcessId(Process)), PsGetProcessCreateTimeQuadPart(Process)};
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

struct FPreparedSecurityPolicySnapshot;
struct FSecurityRelationView;
struct FSelectedSecurityPolicies;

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
	{
	}

	const FSecurityProcessRules& GetProcessRules() const noexcept { return ProcessRules; }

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

	FSecurityManager(const FSecurityManager&) = delete;
	FSecurityManager& operator=(const FSecurityManager&) = delete;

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
	 * @brief Publish a prepared generation of access policies.
	 * @param Snapshot Validated policies to publish together as an immutable snapshot.
	 * @return The intended contract is an NTSTATUS indicating whether publication succeeded.
	 * @note Declaration only. A failed commit must preserve the active generation.
	 */
	NTSTATUS CommitPolicies(FPreparedSecurityPolicySnapshot&& Snapshot) noexcept;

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

	/**
	 * @brief Evaluate process creation or handle access, or remove state on process exit.
	 * @param View Borrowed data for this callback operation. Handle policies use Recipient as the actor.
	 * @pre IRQL <= APC_LEVEL. Borrowed objects and strings remain valid for this call.
	 * @return Detection and access decisions for the callback to apply after evaluation.
	 */
	FSecurityExecutionResult Execute(const FSecurityProcessCreateView& View) const noexcept;
	FSecurityExecutionResult Execute(const FSecurityHandleCreateView& View) const noexcept;
	FSecurityExecutionResult Execute(const FSecurityHandleDuplicateView& View) const noexcept;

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

	NODISCARD static NTSTATUS ShouldAllowProcessAccess(PEPROCESS HandleOwner, PEPROCESS TargetProcess);

private:
	FSecurityExecutionResult EvaluateHandle(const FSecurityHandleView& View) const noexcept;
	FSecurityExecutionResult EvaluateProcessRules(PEPROCESS Actor, PEPROCESS Target,
		Argus::Policy::EProcessPolicyFlags ActorAction, Argus::Policy::EProcessPolicyFlags TargetAction) const noexcept;

	FSecurityLogQueue LogQueue;
	FSecurityProcessRegistry ProcessRegistry;
	FSecurityProcessRules ProcessRules;

	/**
	 * @brief Select access policies applicable to a subject and target.
	 * @param Relation Subject, target and operation to evaluate.
	 * @return The policies selected for this relation.
	 * @note Declaration only.
	 */
	FSelectedSecurityPolicies SelectPolicies(const FSecurityRelationView& Relation) noexcept;

	/**
	 * @brief Combine rule effects from the policies selected for an access request.
	 * @param Relation Subject, target and operation being evaluated.
	 * @param Selection Policies selected for this relation.
	 * @return The access decision for the caller to apply.
	 * @note Declaration only.
	 */
	FSecurityDecision EvaluateSelectedRules(const FSecurityRelationView& Relation, const FSelectedSecurityPolicies& Selection) noexcept;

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

};
