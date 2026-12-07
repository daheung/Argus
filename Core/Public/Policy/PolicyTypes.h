#pragma once

#include "Core/Public/Misc/Types.h"

/*
 * 1. 작업을 요청한 Process가 어떤 Role을 적용받는지
 * 2. Role에 대해 어떤 제약을 걸건지
 *  - AgentProcess
 *  - IsolatedProcess
 *  - ProtectedProcess
 * 3. 작업 결과가 Argus가 적용한 것인지 아닌지
 */

namespace Argus::Policy
{
	enum class EPolicyRole
	{
		None,
		AgentProcess,
		IsolatedProcess,
		ProtectedProcess,
	};

	enum class EPolicyStatus : uint8
	{
		AccessNone,
		AccessPass,
		AccessAllowed,
		AccessBlocked,
		AccessReduced,
	};

	enum class EProcessPolicyFlags : uint32
	{
		None = 0u,
		
		ActorBlockChildProcessCreation	= 1u << 0,
		ActorReduceProcessHandleRights	= 1u << 1,
		ActorReduceThreadHandleRights	= 1u << 2,

		TargetReduceProcessHandleRights	= 1u << 3,
		TargetReduceThreadHandleRights	= 1u << 4,
	};
}