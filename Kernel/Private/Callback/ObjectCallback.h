#pragma once

#include "Kernel/Public/Misc/KernelDefines.h"

class FDriverContext;

class FObjectCallback
{
public:
	static PVOID GetTerminateAccessRemovedContext() noexcept;

	/**
	 * @brief Applies policies before a user handle to a process or thread is created or duplicated.
	 * @param RegistrationContext The FDriverContext supplied at callback registration.
	 * @param Information The object and requested access for the handle operation.
	 * @return OB_PREOP_SUCCESS after the applicable policies have been evaluated.
	 */
	OB_PREOP_CALLBACK_STATUS OnPreOperationCallback(void* RegistrationContext, POB_PRE_OPERATION_INFORMATION Information) noexcept;

	/**
	 * @brief Checks whether termination access was granted despite pre-callback removal.
	 *
	 * Thread handles are not audited by this function.
	 * @param RegistrationContext The FDriverContext supplied at callback registration.
	 * @param Information The completed handle operation and its granted access.
	 */
	void OnPostOperationCallback(void* RegistrationContext, POB_POST_OPERATION_INFORMATION Information) noexcept;
};
