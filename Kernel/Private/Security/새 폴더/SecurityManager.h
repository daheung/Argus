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

namespace Argus::Notify { struct FProcessNotifyPolicy; }
class FAgentState;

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
	FSecurityProcessView Actor{}; // CreatingThreadId.UniqueProcess.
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
	OB_PRE_OPERATION_INFORMATION& Info;
};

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
	 * @param InAgentState Registered Agent identity used for handle protection.
	 */
	FORCEINLINE explicit FSecurityManager(uint32 PoolTag, FAgentState& InAgentState) noexcept
		: AgentState(InAgentState)
		, LogQueue(PoolTag)
		, ProcessRegistry(PoolTag)
		, ProcessRules(PoolTag)
		, ImageRulesExecutionState(PoolTag)
		, ImageRules(PoolTag, ImageRulesExecutionState)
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

	NODISCARD FSecurityImageRulesExecutionState& GetImageRulesExecutionState() noexcept
	{
		return ImageRulesExecutionState;
	}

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
	 * @param[in,out] CreationStatus OS callback status updated on a child-creation denial.
	 * @param[in,out] OutPolicy Classification published with the process notification.
	 * @pre IRQL <= APC_LEVEL. Borrowed objects and strings remain valid for this call.
	 * @return Blocked if creation was denied, Completed for other processed events, or Failed for invalid input.
	 */
	ESecurityExecutionStatus Execute(const FSecurityProcessCreateView& View, NTSTATUS& CreationStatus, Argus::Notify::FProcessNotifyPolicy& OutPolicy) const noexcept;

	/**
	 * @brief Receive an image mapping notification for the process receiving the image.
	 * @param View Receiving process, image metadata, and optional image path and file object.
	 * @pre IRQL <= APC_LEVEL. Callback data remains valid for this call.
	 * @return Blocked after removal, Deferred after queuing, Completed when no action is needed, or Failed on error.
	 */
	ESecurityExecutionStatus Execute(const FSecurityImageCreateView& View) noexcept;

	/**
	 * @brief Evaluate access restrictions for a process or thread handle being created or duplicated.
	 * @param View Pre-operation information borrowed for this call.
	 * @return AccessReduced if requested rights changed, Completed if unchanged, or Failed for invalid input.
	 */
	ESecurityExecutionStatus Execute(const FSecurityHandleView& View) const noexcept;

public:
	/**
	 * @brief Remove the exiting process's rules and process registry entry.
	 * @param View Exiting process instance supplied by the process exit callback.
	 * @pre IRQL <= APC_LEVEL. The process object remains valid for this call.
	 * @return Completed after cleanup, or Failed if the exiting process is missing.
	 */
	ESecurityExecutionStatus Execute(const FSecurityProcessExitView& View) noexcept;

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

	FAgentState& AgentState;
	FSecurityLogQueue LogQueue;
	
	FSecurityProcessRegistry ProcessRegistry;
	
	FSecurityProcessRules ProcessRules;

	FSecurityImageRulesExecutionState ImageRulesExecutionState;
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
	 * @brief Schedule enforcement of a matched image rule and report the scheduling outcome.
	 * @param Process Target process from the image-load notification.
	 * @param ImageBase Base address reported for the image in Process.
	 * @param State Strong reference to the matched rule generation's execution state.
	 * @pre Call at IRQL <= APC_LEVEL.
	 * @return Deferred on successful queue insertion, FailedInsufficientResources on APC context
	 *         allocation failure, or FailedInvalidParameter for a missing argument or failed insertion.
	 */
	NODISCARD ESecurityExecutionStatus ApplyImageProtections(PEPROCESS Process, PVOID ImageBase, const FSecurityImageRulesExecutionState::FStatePtr& State) noexcept;

	/**
	 * @brief Queue a normal kernel APC on the calling thread to attempt the unmap.
	 * @param Process Target process. The APC context acquires its own process reference.
	 * @param ImageBase Address copied from the image-load notification.
	 * @param State Strong reference copied into the APC context for policy checks and accounting.
	 * @pre Supply valid arguments at IRQL <= APC_LEVEL. The manager must outlive the queued callback.
	 * @details The APC checks the generation's active flag before attempting the unmap. Its context
	 *          releases both references on completion, thread rundown, or queue insertion failure.
	 * @return STATUS_PENDING on insertion, STATUS_INSUFFICIENT_RESOURCES on allocation failure,
	 *         or STATUS_INTERNAL_ERROR if the thread's APC queue rejects the request.
	 */
	NODISCARD NTSTATUS DeferApplyImageProtections(PEPROCESS Process, PVOID ImageBase, const FSecurityImageRulesExecutionState::FStatePtr& State);

	/**
	 * @brief Synchronously unmap the section view containing ImageBase in the target process.
	 * @param Process Referenced target process. The caller keeps it valid for the duration of the call.
	 * @param ImageBase Address in the target address space. If the address has been reused,
	 *                  the operation targets the view currently containing it.
	 * @pre Call at PASSIVE_LEVEL.
	 * @return STATUS_SUCCESS on successful unmap, or the failure status from ZwUnmapViewOfSection.
	 */
	NODISCARD NTSTATUS ApplyImageProtectionsImpl(PEPROCESS Process, PVOID ImageBase);
};
