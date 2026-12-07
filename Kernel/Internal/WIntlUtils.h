#pragma once

#include "Kernel/Internal/WIntlTypes.h"
#include "Kernel/Internal/Native/NtPlatform.h"

namespace Argus::WIntl
{
	_IRQL_requires_max_(APC_LEVEL) 
	NTSTATUS ImageNtHeader(PVOID InBase, ULONG64 InSize, UWIntlImageNtHeaders* OutHeaders);

	#define OBJ_GRANTED_ACCESS_MASK 0x01ffffff

	constexpr ACCESS_MASK ObjectGrantedAccessMask = OBJ_GRANTED_ACCESS_MASK;

	constexpr ACCESS_MASK ProcessTerminate		 = 0x0001;
	constexpr ACCESS_MASK ProcessCreateThread	 = 0x0002;
	constexpr ACCESS_MASK ProcessVMOperation	 = 0x0008;
	constexpr ACCESS_MASK ProcessVMWrite		 = 0x0020;
	constexpr ACCESS_MASK ProcessDupHandle		 = 0x0040;
	constexpr ACCESS_MASK ProcessCreateProcess	 = 0x0080;
	constexpr ACCESS_MASK ProcessSetQuota		 = 0x0100;
	constexpr ACCESS_MASK ProcessSetInformation  = 0x0200;
	constexpr ACCESS_MASK ProcessSuspendResume	 = 0x0800;

	constexpr ACCESS_MASK TargetProcessRemoveMask = 
		ProcessTerminate	| 
		ProcessCreateThread | 
		ProcessVMOperation	|
		ProcessVMWrite		| 
		ProcessDupHandle	| 
		ProcessCreateProcess;
	constexpr ACCESS_MASK ActorProcessRemoveMask = 
		TargetProcessRemoveMask | 
		ProcessSuspendResume;

	constexpr ACCESS_MASK ThreadTerminate			  = 0x0001;
	constexpr ACCESS_MASK ThreadSuspendResume		  = 0x0002;
	constexpr ACCESS_MASK ThreadSetContext			  = 0x0010;
	constexpr ACCESS_MASK ThreadSetInformation		  = 0x0020;
	constexpr ACCESS_MASK ThreadSetThreadToken		  = 0x0080;
	constexpr ACCESS_MASK ThreadImpersonate			  = 0x0100;
	constexpr ACCESS_MASK ThreadDirectImpersonation	  = 0x0200;
	constexpr ACCESS_MASK ThreadSetLimitedInformation = 0x0400;
}

