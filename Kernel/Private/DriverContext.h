#pragma once

#include "Kernel/Private/Notify/ProcessNotifyQueue.h"
#include "Kernel/Private/Notify/ThreadNotifyQueue.h"
#include "Kernel/Private/Notify/ImageNotifyQueue.h"
#include "Kernel/Private/Notify/RegistryNotifyQueue.h"
#include "Kernel/Private/Notify/ObjectOperationNotifyQueue.h"
#include "Kernel/Private/Minifilter/Minifilter.h"
#include "Kernel/Private/Security/새 폴더/SecurityManager.h"
#include "Kernel/Private/Protection/AgentState.h"
#include "Kernel/Private/Callback/ProcessCallback.h"
#include "Kernel/Private/Callback/ObjectCallback.h"
#include "Kernel/Private/Callback/RegistryCallback.h"
#include "Kernel/Private/Protection/ProtectedProcessRegistry.h"
#include "Kernel/Private/Protection/IsolationProcessRegistry.h"
#include "Kernel/Private/Protection/RegistryRules.h"

class FDriverContext
{
public:
	FORCEINLINE explicit FDriverContext(uint32 Tag) noexcept
		: ProcessNotifyQueue(Tag)
		, ThreadNotifyQueue(Tag)
		, ImageNotifyQueue(Tag)
		, RegistryNotifyQueue(Tag)
		, ObjectOperationNotifyQueue(Tag)
		, SecurityManager(Tag)
	{
	}

	FDriverContext(const FDriverContext&) = delete;
	FDriverContext& operator=(const FDriverContext&) = delete;

public:
	NODISCARD FORCEINLINE FProcessNotifyQueue& GetProcessNotifyQueue() noexcept
	{
		return this->ProcessNotifyQueue;
	}
	NODISCARD FORCEINLINE FThreadNotifyQueue& GetThreadNotifyQueue() noexcept
	{
		return this->ThreadNotifyQueue;
	}
	NODISCARD FORCEINLINE FImageNotifyQueue& GetImageNotifyQueue() noexcept
	{
		return this->ImageNotifyQueue;
	}
	NODISCARD FORCEINLINE FRegistryNotifyQueue& GetRegistryNotifyQueue() noexcept
	{
		return this->RegistryNotifyQueue;
	}
	NODISCARD FORCEINLINE FObjectOperationNotifyQueue& GetObjectOperationNotifyQueue() noexcept
	{
		return this->ObjectOperationNotifyQueue;
	}

	NODISCARD FORCEINLINE FMinifilter& GetMinifilter() noexcept
	{
		return this->Minifilter;
	}
	NODISCARD FORCEINLINE FSecurityManager& GetSecurityManager() noexcept
	{
		return this->SecurityManager;
	}

public:
	DEPRECATED("Legacy process callback; use FSecurityManager for policy evaluation.")
	NODISCARD FORCEINLINE FProcessCallback& GetProcessCallback() noexcept
	{
		return this->ProcessCallback;
	}
	DEPRECATED("Legacy object callback; use FSecurityManager for policy evaluation.")
	NODISCARD FORCEINLINE FObjectCallback& GetObjectCallback() noexcept
	{
		return this->ObjectCallback;
	}
	DEPRECATED("Legacy registry callback; use FSecurityManager for policy evaluation.")
	NODISCARD FORCEINLINE FRegistryCallback& GetRegistryCallback() noexcept
	{
		return this->RegistryCallback;
	}

public:
	FORCEINLINE FAgentState& GetAgentState() noexcept
	{
		return this->AgentState;
	}

public:
	DEPRECATED("Legacy protected-process registry; migrate roles to FSecurityManager process state.")
	FORCEINLINE FProtectedProcessRegistry& GetProtectedProcessRegistry() noexcept
	{
		return this->ProtectedProcessRegistry;
	}

	DEPRECATED("Legacy isolation registry; migrate roles and restrictions to FSecurityManager policies.")
	FORCEINLINE FIsolationProcessRegistry& GetIsolationProcessRegistry() noexcept
	{
		return this->IsolationProcessRegistry;
	}

public:
	NTSTATUS InitializeCallbacks(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath) noexcept;

	void ShutdownCallbacks() noexcept;

public:
	void SetDeviceObject(PDEVICE_OBJECT InDeviceObject) noexcept
	{
		this->DeviceObject = InDeviceObject;
	}

	PDEVICE_OBJECT GetDeviceObject() const noexcept
	{
		return this->DeviceObject;
	}

	void SetSymbolicLinkCreated(bool bCreated) noexcept
	{
		this->bSymbolicLinkCreated = bCreated;
	}

	bool IsSymbolicLinkCreated() const noexcept
	{
		return this->bSymbolicLinkCreated;
	}

private:
	/** Buffers process create/exit notifications until the Agent reads them. */
	FProcessNotifyQueue ProcessNotifyQueue;

	/** Buffers thread create/exit notifications for the Agent. */
	FThreadNotifyQueue ThreadNotifyQueue;

	/** Buffers image-load notifications for the Agent. */
	FImageNotifyQueue ImageNotifyQueue;

	/** Buffers registry callback observations for the Agent. */
	FRegistryNotifyQueue RegistryNotifyQueue;

	/** Buffers handle operations whose requested rights were reduced by policy. */
	FObjectOperationNotifyQueue ObjectOperationNotifyQueue;

	/** Owns the file-system filter, its mode, and its operation containers. */
	FMinifilter Minifilter;

	/** Owns built-in rules, security logs and selected process identities. */
	FSecurityManager SecurityManager;

	/** Applies the current process-creation rules from the process callback. */
	DEPRECATED("Legacy process callback; move policy evaluation to FSecurityManager.")
	FProcessCallback ProcessCallback;

	/** Reduces process/thread handle rights in the current Ob callback. */
	DEPRECATED("Legacy object callback; move policy evaluation to FSecurityManager.")
	FObjectCallback ObjectCallback;

	/** Applies the current registry-operation rules in the Cm callback. */
	DEPRECATED("Legacy registry callback; move policy evaluation to FSecurityManager.")
	FRegistryCallback RegistryCallback;

	/** Tracks the registered Agent process used for IOCTL authorization. */
	FAgentState AgentState;

	/** Holds legacy protected-process membership and object references. */
	DEPRECATED("Legacy protected-process registry; migrate roles to FSecurityManager process state.")
	FProtectedProcessRegistry ProtectedProcessRegistry;

	/** Holds legacy isolated-process membership and isolation flags. */
	DEPRECATED("Legacy isolation registry; migrate roles and restrictions to FSecurityManager policies.")
	FIsolationProcessRegistry IsolationProcessRegistry;

	/** Legacy registry-rule collection; FSecurityManager will own rules. */
	DEPRECATED("Legacy registry-rule storage; move rule ownership to FSecurityManager.")
	FRegistryRules Rules;

	/** Control device created at startup and deleted during driver cleanup. */
	PDEVICE_OBJECT DeviceObject = nullptr;

	/** Records whether the user-visible device link needs cleanup. */
	bool bSymbolicLinkCreated		 = false;

	/** Records whether the process notification routine needs unregistration. */
	bool bProcessNotifyRegistered	 = false;
	
	/** Records whether the thread notification routine needs unregistration. */
	bool bThreadNotifyRegistered	 = false;
	
	/** Records whether the image notification routine needs unregistration. */
	bool bImageNotifyRegistered		 = false;
	
	/** Records whether the Cm registry callback needs unregistration. */
	bool bRegistryCallbackRegistered = false;

	/** Cm callback registration cookie; valid while bRegistryCallbackRegistered. */
	LARGE_INTEGER CmCallbackRegistryCookie{};
	
	/** Ob callback registration handle; non-null until ObUnRegisterCallbacks. */
	PVOID ObCallbackRegistrationHandle = nullptr;

#if defined(DEBUG)
	static void NTAPI SampleOperationQueues(void* Context) noexcept;

	KEVENT QueueSamplerStop{};
	HANDLE QueueSamplerThread = nullptr;

	bool bEventTraceLoggingRegistered = false;
#endif
};

/** Active driver context; allocated at startup and cleared after callback teardown. */
extern FDriverContext* GDriverContext;
