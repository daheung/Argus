# Image Notify에 정책 판단과 최종 실행 결과가 기록되지 않는 문제

[Git 이슈 초안](IMAGE_NOTIFY_DECISION_GIT.md) · [이미지 보호 설계와 트러블슈팅](../IMAGE_PROTECTION_DESIGN.md) · [이미지 정책 실행 상태](../SECURITY_MANAGER_DESIGN.md) · [순환 큐](../API/Containers/TSpscCircularQueue.md)

## 현재 구현 및 상황

이미지 로드 콜백에서 `SecurityManager::Execute`가 정책을 평가하고, 이어서 `OnImageNotify`가 이미지 정보를 큐에 저장합니다. 비동기 작업의 결과는 규칙 버전별로 집계합니다. Agent는 큐에서 꺼낸 이미지 정보를 `ImageLoad` 로그로 기록합니다.

| 항목 | 내용 |
| --- | --- |
| 상태 | 분석 완료 · 설계 검토 중 · 미구현 |
| 기준 | 2026-12-14 Argus 작업 트리. HEAD `ae1dce9` 이후 커밋되지 않은 파일 포함 |
| 관련 구성 요소 | Kernel / Security, Image Notify, DeviceControl, Agent / Binary Log |
| 확인 방법 | 소스와 레코드 정의 대조. 드라이버 실행, 부하 측정, 회귀 버전 판정은 미실시 |
| 범위 | 사용자 모드 이미지 로드의 기록과 수집. 규칙 우선순위와 정책 실행 동작은 유지 |

## 문제 설명 및 제약

아래 코드는 각 함수와 구조체의 정의부터 발췌했습니다. 문제 설명과 직접 관련이 없는 부분은 `...`로 표시했습니다.

1~5번은 현재 코드에서 확인한 정보 누락과 처리 순서입니다. 6~8번은 APC가 큐의 객체를 직접 갱신하고 완료된 건만 인출하도록 변경할 때 생기는 제약입니다.

### 1. 정책 평가 결과가 알림으로 전달되지 않습니다

`HandleImageNotifyRoutineFunc`는 `Execute(View)`의 반환값을 저장하지 않습니다. `OnImageNotify`에는 경로, PID, 이미지 정보만 전달됩니다.

[Driver.cpp:237](../../Kernel/Private/Driver.cpp#L237)

```cpp
static void HandleImageNotifyRoutineFunc(PUNICODE_STRING FullImageName, HANDLE ProcessId, PIMAGE_INFO ImageInfo)
{
	PEPROCESS Process = nullptr;
	if (... && NT_SUCCESS(PsLookupProcessByProcessId(ProcessId, &Process)))
	{
		FSecurityImageCreateView View{};
		...

		/** Execute의 반환값을 저장하지 않아 예약 성공과 실패를 구분할 수 없습니다. */
		GDriverContext->GetSecurityManager().Execute(View);
		ObDereferenceObject(Process);
	}

	/** 정책 판단과 선택된 규칙 정보가 알림 인자에 포함되지 않습니다. */
	GDriverContext->GetImageNotifyQueue().OnImageNotify(FullImageName, ProcessId, ImageInfo);
}
```

프로세스 조회가 실패해 평가를 건너뛴 경우에도 알림 호출에 도달합니다. 이때 기본값을 Pass로 두면 평가하지 않은 건이 허용으로 기록됩니다.

### 2. Completed만으로 미매칭과 허용을 구분할 수 없습니다

`ForEach`의 콜백은 범위 미일치와 신뢰 허용에서 모두 `false`를 반환합니다. 끝까지 적용 대상이 없으면 `Execute`는 두 경우 모두 `Completed`를 반환합니다.

[SecurityManager.cpp:267](../../Kernel/Private/Security/SecurityManager.cpp#L267)

```cpp
ESecurityExecutionStatus FSecurityManager::Execute(const FSecurityImageCreateView& View) noexcept
{
	const FStringView ImagePath(View.ImagePath);
	...

	FSecurityImageRulesExecutionState::FStatePtr State;
	const bool bShouldUnmap = ImageRules.ForEach([&](const FSecurityImageRule& Rule, uint32)
	{
		const bool bRuleMatched = Rule.Match(View.Actor.Object, ImagePath);
		const bool bShouldTrustImage = Argus::Security::VerifyImageTrustSet(*View.ImageInfo, Rule);
		/** 규칙 미매칭과 신뢰 허용을 같은 분기에서 처리해 일치 여부가 남지 않습니다. */
		if (!bRuleMatched || bShouldTrustImage)
		{
			return false;
		}
		State = ImageRulesExecutionState.Borrow(Rule.RuleId, Rule.Generation);
		return true;
	});

	if (!bShouldUnmap)
	{
		/** 적용 대상이 없으면 두 경우 모두 Completed로 반환됩니다. */
		return ESecurityExecutionStatus::Completed;
	}

	return ApplyImageProtections(View.Actor.Object, View.ImageInfo->ImageBase, State);
}
```

따라서 반환값을 그대로 복사해도 `NotMatch`와 `Pass`를 복원할 수 없습니다. 범위가 일치한 적이 있는지 별도로 보존하고, 뒤에서 적용 대상이 선택되면 그 규칙을 최종 판단에 반영해야 합니다.

### 3. 규칙별 합계에는 어느 로드가 실패했는지 남지 않습니다

`Borrow(Rule.RuleId, Rule.Generation)`은 같은 정책 버전의 실행 상태를 공유합니다. 성공과 실패를 합산해도 개별 로드의 결과는 알 수 없습니다.

[SecurityManager.cpp:267](../../Kernel/Private/Security/SecurityManager.cpp#L267)

```cpp
ESecurityExecutionStatus FSecurityManager::Execute(const FSecurityImageCreateView& View) noexcept
{
	...
	FSecurityImageRulesExecutionState::FStatePtr State;
	const bool bShouldUnmap = ImageRules.ForEach([&](const FSecurityImageRule& Rule, uint32)
	{
		...
		/** 같은 규칙 버전에 해당하는 여러 로드가 이 실행 상태를 공유합니다. */
		State = ImageRulesExecutionState.Borrow(Rule.RuleId, Rule.Generation);
		return true;
	});
	...
	return ApplyImageProtections(View.Actor.Object, View.ImageInfo->ImageBase, State);
}
```

같은 규칙 버전에서 빌린 상태는 두 번째 APC의 완료 경로에서 다음과 같이 갱신됩니다.

[SecurityManager.cpp:728](../../Kernel/Private/Security/SecurityManager.cpp#L728)

```cpp
NODISCARD NTSTATUS FSecurityManager::DeferApplyImageProtections(PEPROCESS Process, PVOID ImageBase, const FSecurityImageRulesExecutionState::FStatePtr& State)
{
	...
	auto ApcNormalRoutine = [](PVOID NormalContext, PVOID SystemArgument1, PVOID SystemArgument2) -> void
	{
		auto* Manager = static_cast<FSecurityManager*>(SystemArgument1);
		...
		FImageProtectionImplApcContext* Context = static_cast<FImageProtectionImplApcContext*>(NormalContext);

		auto& Execution = *Context->State.Get();
		bool bAttempt;
		{
			TNonPageArrayLock::FGuard Guard(Execution.StateLock);
			bAttempt = Execution.bActive;
			...
		}
		if (bAttempt)
		{
			const NTSTATUS Status = Manager->ApplyImageProtectionsImpl(Context->Process, Context->ImageBase);
			TNonPageArrayLock::FGuard Guard(Execution.StateLock);
			if (NT_SUCCESS(Status))
			{
				/** 성공 횟수만 늘고 어떤 로드가 성공했는지는 기록되지 않습니다. */
				++Execution.UnmapSuccesses;
			}
			else
			{
				/** 규칙별 실패 횟수와 최근 오류만으로는 개별 로드의 실패를 식별할 수 없습니다. */
				++Execution.UnmapFailures;
				Execution.SecondApc.LastFailureStage = EFailureStage::Unmap;
				Execution.SecondApc.LastFailureStatus = Status;
			}
		}
		...
		Context->Release();
	};
	...
	return STATUS_PENDING;
}
```

예를 들어 A와 B가 같은 규칙에 걸리고 성공과 실패가 각각 한 번이면, A가 성공한 경우와 B가 성공한 경우의 [완료 카운터](../../Kernel/Private/Security/SecurityManager.cpp#L810)가 같습니다. [규칙 통계](../../Kernel/Private/Security/SecurityImageRules.h#L34)와 별도로 해당 로드에 결과를 남겨야 합니다.

### 4. 비동기 작업을 예약할 때 갱신할 알림 객체가 없습니다

`Execute`가 `Deferred`를 반환한 뒤에야 `OnImageNotify`가 지역 객체를 만들고 `MoveTemp`로 큐에 옮깁니다. 이 지역 객체의 주소를 완료 시점까지 사용할 수 없습니다.

[ImageNotifyQueue.cpp:4](../../Kernel/Private/Notify/ImageNotifyQueue.cpp#L4)

```cpp
void FImageNotifyQueue::OnImageNotify(PUNICODE_STRING FullImageName, HANDLE ProcessId, PIMAGE_INFO InImageInfo)
{
	...

	/** Execute가 반환된 뒤에 생성되는 지역 객체이므로 APC 예약 시점에는 참조할 수 없습니다. */
	Argus::Notify::FImageNotifyInfo ImageInfo{};
	KeQuerySystemTimePrecise(&ImageInfo.LoadedAt);

	ImageInfo.ProcessId = HandleToULong(ProcessId);
	ImageInfo.ImageSize = InImageInfo->ImageSize;
	ImageInfo.ImageBaseAddress = static_cast<uint64>((size_t)InImageInfo->ImageBase);
	...

	KeEnterCriticalRegion();
	ExAcquirePushLockExclusive(&this->ImageNotifyInfosLock);

	const bool bWasFull = this->ImageNotifyInfos.IsFull();
	const bool bPushSucceed = this->ImageNotifyInfos.PushDropOldestIfFull(MoveTemp(ImageInfo)) != INDEX_NONE;
	if (!bPushSucceed || bWasFull)
	{
		++this->DroppedImageNotifyCount;
	}

	ExReleasePushLockExclusive(&this->ImageNotifyInfosLock);
	KeLeaveCriticalRegion();
}
```

[예약 성공 시점](../../Kernel/Private/Security/SecurityManager.cpp#L725)에 작업과 연결할 저장 공간을 확보해야 합니다. `LoadedAt` 역시 현재는 평가 후에 기록하므로 평가 시간을 포함한 지연을 측정하려면 콜백 진입 시각을 사용해야 합니다.

### 5. 커널 구조체만 확장하면 Agent 로그까지 전달되지 않습니다

`FImageNotifyRecord`와 `FImageLoadLogRecord`에는 정책 판단과 실행 결과 필드가 없습니다. `FImageNotifyInfo`에 필드를 추가해도 자동으로 복사되지 않습니다.

[ImageNotifyProtorol.h:8](../../Core/Public/DeviceControl/Protocols/ImageNotifyProtorol.h#L8)

```cpp
/** 전송 레코드에 정책 판단과 실행 결과를 담을 필드가 없습니다. */
struct FImageNotifyRecord
{
	// UTC time in 100-nanosecond intervals since January 1, 1601. Zero means unavailable.
	int64 LoadedAt;
	uint32 ProcessId;
	uint64 ImageSize;
	uint64 ImageBaseAddress;
	uint32 ImageFileNameBytes;
};
```

Agent는 전송 레코드에서 각 값을 읽어 로그 레코드를 구성합니다.

[ImageThreadEvents.cpp:28](../../Agent/Private/Notify/ImageThreadEvents.cpp#L28)

```cpp
void LogImageNotify(const DeviceControl::FImageNotifySlot& Slot)
{
	auto* Binary = FReplyLogBatch::GetBinary();
	...
	const auto& Record = Slot.Record;
	/** Agent가 로그에 옮기는 필드에도 정책 판단과 실행 결과가 빠져 있습니다. */
	FImageLoadLogRecord Event{};
	Event.ProcessId = Record.ProcessId;
	Event.ImageSize = Record.ImageSize;
	Event.ImageBaseAddress = Record.ImageBaseAddress;
	const uint32 Bytes = Record.ImageFileNameBytes;
	...
	Binary->Append(ELogEventType::ImageLoad, Record.LoadedAt, Event,
		{{Event.Image, Slot.ImageFileName, Bytes}});
}
```

[IOCTL의 필드별 복사](../../Kernel/Private/DeviceControl/DeviceControl.cpp#L381), [Agent의 로그 변환](../../Agent/Private/Notify/ImageThreadEvents.cpp#L36), [로그 레코드 정의](../../Agent/Public/Logging/Records/NotifyLogRecords.h#L16)를 함께 변경해야 합니다.

### 6. Pop을 제한해도 포화 시 처리 중인 객체가 제거될 수 있습니다

`PushDropOldestIfFull`은 가득 찬 큐의 선두 슬롯을 `DestructItem`으로 소멸시킵니다. `TryPop`의 Pending 검사만으로 이 경로를 막을 수 없습니다.

[KrnlSpscCircularQueue.h:274](../../Kernel/Public/Containers/KrnlSpscCircularQueue.h#L274)

```cpp
FORCEINLINE SizeType PushDropOldestIfFull(ElementType&& Element, ElementType* const OutElement = nullptr) noexcept
{
	...
	const SizeType Head = HeadIndex.load(Atomic::EMemoryOrder::Relaxed);
	const SizeType Tail = TailIndex.load(Atomic::EMemoryOrder::Acquire);
	const SizeType NextHead = NextIndex(Head);
	if (NextHead == Tail)
	{
		ElementType* Slot = &GetElements()[Tail];
		...
		/** 포화 시 선두 객체를 소멸시킵니다. APC가 이 객체를 참조한다면 이후 접근은 유효하지 않습니다. */
		DestructItem(Slot);

		TailIndex.store(NextIndex(Tail), Atomic::EMemoryOrder::Release);
	}

	ConstructItem(&GetElements()[Head], Forward<ElementType>(Element));
	HeadIndex.store(NextHead, Atomic::EMemoryOrder::Release);
	return Head;
}
```

[삽입 코드](../../Kernel/Private/Notify/ImageNotifyQueue.cpp#L32)는 기존 항목이 사라진 뒤 드롭 횟수를 올립니다. APC가 해당 주소를 계속 참조하는 설계에서는 카운터를 올리기 전에 이미 객체 수명이 끝납니다. 삽입 단계에서도 처리 중인 슬롯을 보호해야 합니다.

### 7. 조건부 인출은 남아 있는 객체의 주소도 바꿉니다

`TryPopByPredicate`는 중간 항목을 꺼낸 뒤 앞쪽 객체를 빈자리로 옮기고 원래 객체를 소멸시킵니다. 처리 중인 객체의 주소가 유지되지 않습니다.

[KrnlSpscCircularQueue.h:368](../../Kernel/Public/Containers/KrnlSpscCircularQueue.h#L368)

```cpp
template <typename Predicate>
NODISCARD FORCEINLINE bool TryPopByPredicate(Predicate&& Pred, ElementType& OutElement) noexcept
{
	...
	const SizeType Tail = TailIndex.load(Atomic::EMemoryOrder::Relaxed);
	const SizeType Head = HeadIndex.load(Atomic::EMemoryOrder::Acquire);
	for (SizeType Index = Tail; Index != Head; Index = NextIndex(Index))
	{
		ElementType* Slot = &GetElements()[Index];
		if (!(::Invoke(Pred, static_cast<const ElementType&>(*Slot))))
		{
			continue;
		}

		DestructItem(&OutElement);
		ConstructItem(&OutElement, MoveTempIfPossible(*Slot));
		DestructItem(Slot);

		// Move the prefix toward the removed slot. The producer owns HeadIndex;
		// only the consumer's TailIndex changes after every move is complete.
		for (SizeType Hole = Index; Hole != Tail;)
		{
			const SizeType Previous = Hole == 0 ? QueueMax : Hole - 1;
			ElementType* PreviousSlot = &GetElements()[Previous];
			/** 앞쪽 객체를 옮긴 뒤 원본을 소멸시키므로 APC가 보관한 기존 주소는 무효가 됩니다. */
			ConstructItem(&GetElements()[Hole], MoveTempIfPossible(*PreviousSlot));
			DestructItem(PreviousSlot);
			Hole = Previous;
		}

		TailIndex.store(NextIndex(Tail), Atomic::EMemoryOrder::Release);
		return true;
	}

	return false;
}
```

예를 들어 `[A 대기, B 완료]`에서 B만 꺼내도 A가 B의 자리로 이동합니다. A의 기존 주소를 참조하는 작업이 있다면 이후 갱신을 보장할 수 없습니다. 현재 이미지 큐는 일반 `TryPop`을 사용하므로 조건부 인출을 도입할 때 검토할 제약입니다.

### 8. 선두의 Pending을 인출 실패로 처리하면 배치 전체가 멈춥니다

`DeviceControlGetImageNotify`는 `TryPop`이 `false`이면 `break`합니다. 선두의 Pending을 실패로 처리하면 뒤에 완료 건이 있어도 해당 요청에서 더 읽지 않습니다.

[DeviceControl.cpp:326](../../Kernel/Private/DeviceControl/DeviceControl.cpp#L326)

```cpp
NTSTATUS DeviceControlGetImageNotify(FDriverContext* Context, PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
	...
	const auto* IrpSp = IoGetCurrentIrpStackLocation(Irp);
	const uint32 BufferLength = IrpSp->Parameters.DeviceIoControl.OutputBufferLength;

	constexpr uint32 SlotBytes = sizeof(Argus::DeviceControl::FImageNotifySlot);
	...
	auto* Buffer = static_cast<uint8*>(Irp->AssociatedIrp.SystemBuffer);
	...
	const uint32 BufferCount = BufferLength / SlotBytes;

	FImageNotifyQueue& ImageQueue = Context->GetImageNotifyQueue();

	uint32 NumWrite = 0;
	for (uint32 Index = 0; Index < BufferCount; ++Index, ++NumWrite)
	{
		Argus::Notify::FImageNotifyInfo Info;
		/** 선두가 Pending일 때 false를 반환하도록 바꾸면 뒤의 완료 건도 이번 배치에서 빠집니다. */
		if (!ImageQueue.TryPop(Info))
		{
			break;
		}

		Argus::DeviceControl::FImageNotifySlot Slot;
		RtlZeroMemory(&Slot, sizeof(Slot));
		...
		const size_t SlotStride = static_cast<size_t>(Index) * SlotBytes;
		RtlCopyMemory(Buffer + SlotStride, &Slot, SlotBytes);
	}

	Irp->IoStatus.Information = static_cast<ULONG_PTR>(NumWrite) * SlotBytes;
	return STATUS_SUCCESS;
}
```

A가 처리 중이고 B와 C가 완료된 상태에서 세 건을 요청하면 `NumWrite`가 0인 채로 성공과 0바이트를 반환합니다. A가 끝나기 전에는 재요청해도 결과가 같습니다. 완료 인덱스만 인출한다면 첫 요청에서 B와 C를 받고 다음 요청에서 완료된 A를 받을 수 있습니다.

**기대 결과**  수집된 이미지 로드마다 최초 판단과 최종 결과를 한 건으로 기록합니다. 특정 로드의 처리가 지연돼도 이후에 완료된 다른 로드는 먼저 인출할 수 있어야 합니다.

## 확인 절차

### 소스에서 확인하는 방법

1. [HandleImageNotifyRoutineFunc](../../Kernel/Private/Driver.cpp#L237)에서 이미지용 `Execute(View)`의 반환값과 `OnImageNotify`에 전달하는 인자를 대조합니다. 프로세스 조회가 실패하면 평가를 건너뛰어도 알림 경로에 도달합니다. 시스템 이미지는 큐에서 제외합니다.
2. [이미지용 Execute](../../Kernel/Private/Security/SecurityManager.cpp#L267)에서 일치하는 규칙이 없는 경우와 일치한 규칙이 모두 신뢰를 허용한 경우를 따라갑니다. 두 경로가 모두 `Completed`로 끝납니다. 첫 APC를 예약한 경로는 `Deferred`를 반환합니다.
3. [알림 생성](../../Kernel/Private/Notify/ImageNotifyQueue.cpp#L4)과 [IOCTL 직렬화](../../Kernel/Private/DeviceControl/DeviceControl.cpp#L367)를 비교합니다. 시각, PID, 크기, 기준 주소, 경로만 전달합니다.
4. [Agent 수신](../../Agent/Private/Launch/AgentRuntime.cpp#L273)에서 [LogImageNotify](../../Agent/Private/Notify/ImageThreadEvents.cpp#L28)를 따라가 [로그 레코드](../../Agent/Public/Logging/Records/NotifyLogRecords.h#L16)를 확인합니다. 이후 해당 건의 결과를 보완할 식별자와 필드가 없습니다.

### 실행 검증 절차 (미실시)

동일 빌드의 드라이버와 Agent를 사용하는 격리된 테스트 환경에서 테스트용 이미지와 정책 평가 대역을 준비합니다. 각 로드의 입력, 평가 결과, 완료 시각을 테스트 기록에 남깁니다. 아래 A~C를 순서대로 넣고 C의 완료 전후에 각각 Agent로 인출합니다. 마지막으로 같은 규칙 버전에 대해 서로 다른 결과를 반환하는 두 건을 추가합니다.

| 입력 | 현재 코드에서 예상되는 기록 (Actual) | 개선 후 기대 결과 (Expected) |
| --- | --- | --- |
| A. 일치하는 규칙 없음 | 이미지 기본 정보 | 미매칭 한 건 |
| B. 범위 일치, 신뢰 허용 | A와 같은 필드 구성 | 허용 한 건 |
| C. 처리 보류 후 성공 | 완료와 무관하게 인출 가능 | 완료 전 미노출, 완료 후 적용 성공 한 건 |
| D, E. 같은 규칙 버전에서 실패와 취소 | 규칙별 집계와 개별 로드를 연결할 수 없음 | 서로 다른 EventId로 실패와 취소 각각 한 건 |

## 설계안

### 구조체와 소유권

다음과 같은 개선안이 존재합니다:

1. FImageNotifyInfo에 정책 판단과 실행 결과를 직접 기록
2. `FSecurityManager`가 이벤트별 실행 정보를 공유 포인터 배열로 관리
3. Notify와 실행 정보를 독립 레코드로 관리

#### 구조체 설계안 1. FImageNotifyInfo에 정책 판단과 실행 결과를 직접 기록

**설계 의도** — 이미지 로드 한 건의 발생 정보, 최초 정책 판단, 최종 실행 결과를 하나의 `FImageNotifyInfo`에 저장합니다. 각 필드는 `Info.EventId`, `Info.Decision`, `Info.ExecutionStatus`처럼 직접 접근합니다. 아래는 기존 이미지 로드 필드에 일곱 개의 필드를 추가하는 설계 예시입니다.

```cpp
namespace Argus::Notify
{
    struct FImageNotifyInfo
    {
    public:
        /** 기존 이미지 로드 정보 */
        LARGE_INTEGER LoadedAt{};
        uint32 ProcessId = 0;
        uint64 ImageSize = 0;
        uint64 ImageBaseAddress = 0;
        FPageString ImageFile;

        /** 이미지 로드 한 건의 식별자와 완료 시각 */
        uint64 EventId = 0;
        LARGE_INTEGER CompletedAt{};

        /** 최초 판단과 선택된 규칙 버전 */
        uint64 RuleId = 0;
        uint64 Generation = 0;
        EImageDecision Decision = EImageDecision::NotEvaluated;

        /** 실행 상태와 결과 코드 */
        EImageExecutionStatus ExecutionStatus = EImageExecutionStatus::NotStarted;
        NTSTATUS Status = STATUS_PENDING;

        ...
    };
}
```

1. **이미지 로드 정보** — `LoadedAt`은 로드 알림을 받은 시각입니다. `ProcessId`, `ImageSize`, `ImageBaseAddress`, `ImageFile`은 대상 프로세스와 이미지의 크기, 매핑 주소, 경로를 기록합니다.
2. **이벤트 식별과 완료 시각** — `EventId`는 같은 프로세스의 같은 주소에 이미지가 다시 로드돼도 각 건을 구분합니다. 동기 평가로 끝나면 평가 종료 시점에, 비동기 실행이 필요하면 최종 결과가 확정된 시점에 `CompletedAt`을 기록합니다.
3. **최초 정책 판단** — `Decision`은 평가 전에는 `NotEvaluated`이며, 평가가 끝나면 미매칭, 허용, 차단 판단을 구분합니다. 적용할 규칙을 선택한 경우 `RuleId`와 `Generation`에 당시 규칙 버전을 남깁니다.
4. **실행 상태와 결과 코드** — `ExecutionStatus`는 실행 진행 상황을, `Status`는 해당 작업의 결과 코드를 기록합니다. 예를 들어 차단을 결정했지만 실행에 실패하면 `Decision = Block`을 유지하고 `ExecutionStatus = Failed`와 실패 코드를 기록합니다. 초기값 `STATUS_PENDING`만으로 예약 성공 여부를 판단하지 않습니다.

- **장점** — 별도의 실행 객체를 할당하거나 결과를 조회해 결합할 필요가 없습니다.
- **단점** — 비동기 작업이 없는 알림도 일곱 필드의 저장 공간을 사용합니다.
- **제약** — 작업이 객체를 참조하는 동안 해당 객체를 이동하거나 제거할 수 없습니다. 현재 `FImageNotifyInfo::operator=(FImageNotifyInfo&&)`는 필드를 개별 대입하므로 새 필드 일곱 개도 모두 옮겨야 합니다.

#### 구조체 설계안 2. FSecurityManager가 실행 정보 배열을 관리

**설계 의도** — `FSecurityManager` 내부에 이미지 로드 한 건의 실행 정보를 정의하고 `TArray<TSharedPtr<ExecutionInfo>>` 형태의 배열을 둡니다. Notify에는 연결용 `EventId`를 저장합니다. APC와 관리자가 실행 객체를 공유하고, 커널에서 인출할 때 결과를 합쳐 Agent에 한 건으로 전달합니다.

아래는 [FSecurityManager](../../Kernel/Private/Security/SecurityManager.h#L77)에 추가할 멤버의 예시입니다. [기존 실행 상태 저장소](../../Kernel/Private/Security/SecurityImageRules.h#L102)의 배열과 포인터 타입을 따랐습니다. 상태 열거형과 필드는 설계용이며, 배열에 접근하는 경로에서 페이징이 허용된다고 가정합니다.

```cpp
class FSecurityManager
{
    ...
private:
    /** 이미지 로드 한 건에 대한 판단과 실행 결과 */
    struct FImageNotifyExecutionInfo
    {
        uint64 EventId;
        uint64 RuleId;
        uint64 Generation;
        EImageDecision Decision;
        EImageExecutionStatus ExecutionStatus;
        NTSTATUS Status;
        LARGE_INTEGER CompletedAt;
    };

    using FExecutionPtr = TKrnlSharedPtr<FImageNotifyExecutionInfo>;

    /** EventId로 조회하는 개별 실행 정보 */
    TPageArray<FExecutionPtr> ImageExecutions;
    mutable TPageArrayLock ImageExecutionsLock;

    /** 기존 RuleId, Generation 단위의 누적 통계 */
    FSecurityImageRulesExecutionState ImageRulesExecutionState;
    ...
};
```

**등록부터 제거까지**

1. **등록** — 평가 전에 로드별 `EventId`를 발급하고 실행 객체를 초기화합니다. 배열에는 공유 포인터를 등록하고 같은 ID를 Notify에 기록합니다. 배열 인덱스는 삭제나 재할당으로 바뀔 수 있어 식별자로 쓰지 않습니다.
2. **갱신** — 비동기 작업은 전달받은 공유 포인터로 결과를 기록합니다. 배열 원소의 주소를 보관하지 않습니다. 동기 종료와 예약 실패도 최종 상태를 남깁니다.
3. **조회** — 인출 경로는 배열 잠금 안에서 `EventId`로 찾아 공유 포인터를 복사하고 잠금을 풉니다. 이후 완료 상태와 결과를 동기화해 읽습니다. 아직 처리 중이면 인출을 보류하고, 조회 실패는 기록 누락으로 구분합니다.
4. **제거** — 한 소비자가 최종 결과를 독립 레코드에 복사한 뒤 배열에서 해당 ID를 제거합니다. APC 완료 직후 제거하면 뒤늦게 도착한 인출 요청이 결과를 찾을 수 없습니다. Notify 삽입 실패나 드롭으로 소비자가 사라지면 별도로 등록을 해제합니다. 남은 작업 참조가 모두 해제될 때 객체가 소멸합니다.

- **장점** — Notify가 이동해도 실행 객체의 주소가 유지됩니다. 동일 규칙 버전의 동시 실행도 `EventId`별로 조회할 수 있습니다.
- **단점** — 개별 객체 할당과 참조 관리 비용이 듭니다. 배열을 선형 탐색하면 조회 비용은 보관 건수에 비례합니다.
- **제약** — 배열 잠금은 등록·조회·제거를 보호합니다. 결과 작성 완료와 단일 인출은 별도로 동기화해야 합니다. 인출 전까지 결과를 보존하고 알림 유실 시에도 배열 항목을 정리해야 합니다.
- **확인 방법** — 같은 규칙의 두 건을 역순으로 완료한 뒤 결과를 대조합니다. 인출 지연, 큐 드롭, 등록 실패, 종료 시나리오에서 중복 인출과 잔여 항목이 없는지 검사합니다.

#### 구조체 설계안 3. Notify와 실행 정보를 독립 레코드로 관리

- **설계 의도** — `FImageNotifyInfo`와 `FImageNotifyExecutionInfo` 각각에 동일한 세션 식별자와 `EventId`를 기록하고 Agent가 두 레코드를 결합합니다.
- **장점** — 최초 알림을 실행 완료 전에 독립적으로 수집할 수 있습니다.
- **단점과 제약** — Agent가 역순 도착과 한쪽 유실을 처리해야 하며, 결합 대기 시간과 메모리 상한을 정해야 합니다.

### 큐와 인출 방식

구조체 설계안 1과 2는 최종 결과를 한 건으로 전달하는 방식입니다. 큐 설계안 1, 2, 4로 인출 순서를 정할 수 있습니다. 구조체 설계안 3은 큐 설계안 3에서 두 이벤트를 따로 전달합니다.

아래 코드는 각 설계안의 저장 필드와 인출 경로를 비교하기 위한 예시입니다. 기존 `FImageNotifyQueue`에 제안하는 변경을 포함하며 초기화, 종료, 잠금 획득과 해제 등은 생략했습니다. `EPoolType::Paged`와 `EX_PUSH_LOCK`은 해당 저장소와 잠금을 사용할 수 있는 호출 문맥을 가정합니다. 상태를 읽는 예시는 결과 작성과 조회가 동기화된다는 전제입니다.

#### 큐 설계안 1. FIFO 선두에서 완료 상태 확인

- **설계 의도** — 이미지 로드가 큐에 들어온 순서대로 최종 로그를 한 건씩 전달합니다.

```cpp
class FImageNotifyQueue
{
    ...
private:
    /** 삽입 순서대로 보관하는 이미지 알림 */
    TSpscCircularQueue<EPoolType::Paged, Argus::Notify::FImageNotifyInfo> ImageNotifyInfos;
    EX_PUSH_LOCK ImageNotifyInfosLock;

    /** 호출자가 큐 잠금을 보유한 상태에서만 호출 */
    bool TryPopFrontLocked(Argus::Notify::FImageNotifyInfo& OutInfo) noexcept
    {
        if (ImageNotifyInfos.IsEmpty())
        {
            return false;
        }

        const auto& Front = ImageNotifyInfos.PeekFront();
        if (!IsFinal(Front.ExecutionStatus))
        {
            return false;
        }

        return ImageNotifyInfos.TryPop(OutInfo);
    }
    ...
};
```

**`ImageNotifyInfos`, `ImageNotifyInfosLock`** — 기존 큐와 잠금을 유지합니다. `TryPopFrontLocked`는 빈 큐를 확인한 뒤 `PeekFront()`로 선두만 검사합니다. `IsFinal`은 `NotStarted`와 `Pending`을 제외하고 최종 상태만 허용하는 제안 함수입니다.

- **동작 방식** — `TryPop`에서 선두의 상태를 먼저 확인합니다. `Pending`이면 항목을 유지하고 `false`를 반환합니다. 완료 상태이면 같은 임계 구역에서 꺼냅니다.
- **장점** — 기존 배치 인출 루프를 유지할 수 있고 Agent에서 결과를 따로 결합할 필요가 없습니다.
- **단점** — A만 대기 중이어도 뒤의 B와 C를 읽지 못합니다. Agent가 다시 요청해도 A의 상태가 바뀌기 전까지는 같은 결과를 받습니다.
- **제약** — 현재 `PushDropOldestIfFull`은 포화 시 선두를 제거합니다. 선두가 처리 중이면 신규 알림을 드롭하는 등 별도 정책이 필요합니다.
- **확인 방법** — A의 완료를 지연한 상태에서 B와 C를 넣고 첫 요청이 0건인지, A 완료 후 세 건이 순서대로 한 번씩 반환되는지 확인합니다.

#### 큐 설계안 2. 큐에서 완료 항목을 찾아 먼저 인출

- **설계 의도** — 한 큐에 처리 중인 건과 완료된 건을 함께 두면서 선두의 대기가 후속 인출을 막지 않도록 합니다.

```cpp
class FImageNotifyQueue
{
    ...
private:
    /** 작업이 참조하는 레코드는 고정된 위치에 보관 */
    static constexpr uint16 ImageNotifyMaxInfos = 2048;
    Argus::Notify::FImageNotifyInfo Slots[ImageNotifyMaxInfos];

    /** 이동 가능한 슬롯 번호만 탐색 */
    TSpscCircularQueue<EPoolType::Paged, uint16> QueuedIndices;
    EX_PUSH_LOCK QueueLock;

    bool TryTakeCompletedIndexLocked(uint16& OutIndex) noexcept
    {
        return QueuedIndices.TryPopByPredicate(
            [this](const uint16& Index)
            {
                return IsFinal(Slots[Index].ExecutionStatus);
            },
            OutIndex);
    }
    ...
};
```

**`Slots`, `QueuedIndices`** — `QueuedIndices`에는 대기 중인 건과 완료된 건의 번호가 모두 들어갑니다. `TryTakeCompletedIndexLocked`는 `QueueLock`을 보유한 상태에서 완료된 번호 한 개를 꺼냅니다. 호출자는 `Slots[OutIndex]`의 내용을 옮긴 후에만 해당 번호를 재사용합니다.

- **동작 방식** — `TryPopByPredicate`로 선두부터 완료 상태를 탐색합니다. A가 대기 중이고 B와 C가 끝났다면 B와 C를 먼저 꺼냅니다.
- **장점** — 별도의 완료 큐 없이 처리된 이벤트를 먼저 전달할 수 있습니다.
- **단점** — 현재 구현은 찾은 항목 앞의 요소들을 이동합니다. 완료 항목 하나를 꺼낼 때 최악의 경우 큐 길이에 비례하는 탐색과 이동이 발생합니다.
- **제약** — APC가 주소를 보관한다면 큐에는 이동 가능한 인덱스나 공유 포인터를 넣고 실제 객체의 주소를 유지해야 합니다. 발생 순서와 인출 순서도 달라집니다.
- **확인 방법** — 완료 항목을 선두와 끝에 각각 놓고 인출 시간과 잠금 보유 시간을 비교합니다. 중간 항목을 제거한 뒤에도 A의 결과가 A에 기록되는지 검사합니다.

#### 큐 설계안 3. Notify와 실행 결과를 별도 이벤트로 발행

- **설계 의도** — 최종 결과가 나오기 전에도 Agent에서 이미지가 로드된 사실을 확인할 수 있게 합니다.

```cpp
class FImageNotifyQueue
{
    ...
public:
    bool TryPop(Argus::Notify::FImageNotifyInfo& OutInfo) noexcept;
    bool TryPopExecution(Argus::Notify::FImageNotifyExecutionInfo& OutResult) noexcept;

private:
    /** 로드 시점의 알림과 최초 판단 */
    TSpscCircularQueue<EPoolType::Paged, Argus::Notify::FImageNotifyInfo> ImageNotifyInfos;
    EX_PUSH_LOCK ImageNotifyInfosLock;

    /** 비동기 작업이 끝난 뒤 발행하는 결과 */
    TSpscCircularQueue<EPoolType::Paged, Argus::Notify::FImageNotifyExecutionInfo> ExecutionResults;
    EX_PUSH_LOCK ExecutionResultsLock;
    ...
};
```

**`ImageNotifyInfos`, `ExecutionResults`** — 구조체 설계안 3의 두 레코드를 각각 `TryPop`과 `TryPopExecution`으로 인출합니다. `ImageNotifyInfosLock`과 `ExecutionResultsLock`은 각 큐의 접근을 보호합니다. 두 큐의 인출 순서가 달라도 세션 식별자와 `EventId`가 모두 일치하는 건만 결합합니다.

- **동작 방식** — 최초 판단을 담은 `ImageLoad`를 발행합니다. 비동기 작업이 끝나면 동일한 세션 식별자와 `EventId`를 담은 결과를 발행하고 Agent에서 연결합니다.
- **장점** — 완료를 기다리는 동안 최초 알림을 큐에 보관할 필요가 없습니다. 로그에서 발생 시각과 완료 시각을 각각 관찰할 수 있습니다.
- **단점** — 비동기 처리 건은 레코드가 두 개 생깁니다. Agent에 결합용 저장 공간과 보관 기한이 필요합니다.
- **제약** — 결과가 먼저 도착하거나 한쪽이 유실될 수 있습니다. 결과 미수신과 실제 실행 실패를 구분하고, 동기 종료 건의 추가 결과 발행 여부를 정해야 합니다.
- **확인 방법** — 두 레코드의 도착 순서를 바꾸고 한쪽을 누락시킵니다. 드라이버 재시작 전후의 동일한 `EventId`가 섞이지 않는지도 검사합니다.

#### 큐 설계안 4. 고정 슬롯과 완료 인덱스 큐 분리

- **설계 의도** — 처리 중인 객체의 주소를 유지하면서 완료된 건만 인출 대상으로 관리합니다.

```cpp
class FImageNotifyQueue
{
    ...
public:
    bool TryAcquireSlot(uint16& OutIndex) noexcept;
    bool PublishReady(uint16 Index) noexcept;
    bool TryPop(Argus::Notify::FImageNotifyInfo& OutInfo) noexcept;

private:
    /** 이미지 정보와 실행 결과를 함께 보관하는 고정 슬롯 */
    static constexpr uint16 ImageNotifyMaxInfos = 2048;
    Argus::Notify::FImageNotifyInfo Slots[ImageNotifyMaxInfos];

    /** 할당 가능한 번호와 인출 가능한 번호 */
    TSpscCircularQueue<EPoolType::Paged, uint16> FreeIndices;
    TSpscCircularQueue<EPoolType::Paged, uint16> ReadyIndices;
    EX_PUSH_LOCK QueueLock;
    ...
};
```

**`Slots`, `FreeIndices`, `ReadyIndices`** — `TryAcquireSlot`은 `FreeIndices`에서 번호를 꺼냅니다. 처리 중인 번호는 두 큐 어디에도 없습니다. `PublishReady`는 작성이 끝난 번호를 `ReadyIndices`에 한 번만 넣습니다. `TryPop`은 결과를 옮긴 뒤 번호를 `FreeIndices`에 돌려줍니다. `QueueLock`은 인덱스 큐에 대한 동시 접근을 직렬화합니다.

- **동작 방식** — `FreeIndices`에서 슬롯 번호를 얻고 결과 작성이 끝나면 `ReadyIndices`에 번호를 한 번 넣습니다. Agent 인출이 끝난 뒤 빈 슬롯으로 반환합니다.
- **장점** — 완료 항목을 찾으려고 대기 중인 레코드를 순회하거나 이동할 필요가 없습니다. Agent는 완성된 로그 한 건을 받습니다.
- **단점** — 인덱스 저장 공간과 슬롯 관리가 필요합니다. 대기 건이 모든 슬롯을 차지하면 완료 큐가 비어 있어도 신규 알림을 저장할 수 없습니다.
- **제약** — 여러 작업이 동시에 완료될 때 게시 순서를 동기화해야 합니다. 쓰기와 인출이 끝나기 전 슬롯 재사용을 막고 취소·종료 경로에서도 소유권을 한 번만 반환해야 합니다.
- **확인 방법** — 작은 풀에서 완료, 취소, 인출을 반복해 중복 게시와 슬롯 누락을 검사합니다. 포화 상태에서 신규 알림의 드롭 수와 처리 중인 객체의 보존 여부를 대조합니다.

아래는 구조체 설계안 1과 큐 설계안 4를 조합한 예시입니다.

#### 한 건의 기록과 두 종류의 상태

[기존 `FImageNotifyInfo`](../../Kernel/Private/Notify/ImageNotifyInfo.h) 한 곳에 판단과 결과를 보관합니다. 별도 `Decision` 객체나 이벤트별 실행 결과 큐는 만들지 않습니다. 아래 필드명은 제안입니다.

- **`EventId`, `LoadedAt`** — 콜백 진입 시 드라이버 세션 내 순번과 발생 시각을 기록합니다. 현재 `LoadedAt`은 `Execute` 이후에 기록됩니다. 세션을 합쳐 조회할 때는 세션 식별자를 함께 사용합니다.
- **`ProcessId`, `ImageBaseAddress`, `ImageSize`, `ImageFile`** — 기존 이미지 정보입니다. PID와 주소는 재사용될 수 있으므로 결합 키로 쓰지 않습니다.
- **`Decision`** — 최초 판단을 `NotEvaluated`, `NotMatch`, `Pass`, `Block`으로 구분합니다. 판단 이후 변경하지 않습니다.
- **`RuleId`, `Generation`** — 실행 대상으로 선택한 규칙 버전의 스냅샷입니다. 선택된 규칙이 없으면 미지정으로 표시합니다.
- **`ExecutionStatus`** — `NotStarted`, `NotRequired`, `Pending`, `Succeeded`, `Failed`, `Cancelled`, `Rundown` 중 하나입니다. `NotStarted`와 `Pending`은 내부에서만 사용합니다.
- **`Status`, `CompletedAt`** — 결과 코드가 유효하면 `Status`에 `NTSTATUS` 값을 저장하고 `CompletedAt`에 처리 종료 시각을 기록합니다. 실패 단계까지 구분하려면 `FailureStage` 필드를 별도로 추가해야 합니다. 상태 코드가 없는 취소를 성공으로 해석하지 않습니다.

단일 `enum`을 사용하면 `Pending` → `Failed` 이후 최초 차단 판단과 평가 자체의 실패를 구별하기 어렵습니다. 한 구조체 안에 두 필드를 두면 `Block`과 `Failed` 조합를 그대로 보존하고 UI에는 하나의 상태로 표시할 수 있습니다.

완료 큐에 등록하는 시점은 판단과 실행 상태에 따라 달라집니다.

- **평가 불가 또는 입력 오류** — `NotEvaluated` / `Failed` (즉시, 사유 기록)
- **일치 규칙 없음** — `NotMatch` / `NotRequired` (즉시)
- **범위가 일치한 규칙이 있고 모두 신뢰 허용** — `Pass` / `NotRequired` (평가 종료 후)
- **적용 대상이 선택되고 예약됨** — `Block` / `Pending` (보류)
- **적용 대상 선택 후 상태 확보 또는 예약 실패** — `Block` / `Failed` (실패 확정 시)
- **처리 완료** — `Block` / `Succeeded` 또는 `Failed` (결과 확정 시)
- **정책 비활성화 또는 작업 정리** — `Block` / `Cancelled` 또는 `Rundown` (해당 작업의 접근 종료 시)

`Completed`만으로 `Pass`를 추론하지 않습니다. 평가 중 범위 일치 여부를 보존하고 뒤의 규칙까지 평가한 결과를 사용합니다. 신뢰 허용 규칙 다음에 적용 대상이 나오면 현재의 첫 적용 대상 선택 규칙을 유지합니다. `Succeeded`는 정책 작업의 성공을 의미하며 이미지 진입점 실행 여부까지 증명하지 않습니다.

#### 슬롯 소유권과 인출 순서

```text
FreeIndices → 슬롯 확보 → 초기화 및 평가 ── 즉시 확정 ──┐
                              └── Pending → 최종 확정 ──┤
                                                       ↓
FreeIndices ← 슬롯 정리 ← 독립 레코드로 인출 ← ReadyIndices
```

1. **확보** — 알림 큐가 고정 슬롯을 소유합니다. 빈 인덱스를 획득하고 이전 값과 문자열을 정리합니다. 확보 실패는 수집 드롭으로 집계하며 정책 평가는 그대로 진행합니다.
2. **초기화** — 비동기 작업을 넘기기 전에 기본 정보와 판단, 규칙 버전, 초기 실행 상태를 기록합니다. `Execute`가 돌아온 뒤 무조건 `Pending`을 기록하면 먼저 끝난 결과를 덮어쓸 수 있습니다.
3. **완료** — 동기 종료는 호출자, 인계 성공 후에는 해당 작업의 최종 완료 주체가 게시합니다. 예약 실패, 취소, 정리 경로를 포함해 한 건에 한 주체만 마지막 쓰기를 끝내고 인덱스를 한 번 게시합니다. 이전 단계는 인계 후 슬롯을 다시 만지지 않습니다.
4. **인출** — Agent 요청은 `ReadyIndices`만 소비합니다. 결과가 없으면 기존의 0건 반환 의미를 유지합니다. 슬롯에서 독립 레코드로 소유권 이전 또는 복사를 끝낸 뒤 인덱스를 반환합니다. 수동 이동 대입 연산자에도 추가 필드를 반영합니다.
5. **재사용** — 내부 참조를 슬롯 번호와 재사용 세대로 식별하면 오래된 완료 통지를 검출할 수 있습니다. 이 세대는 정책 `Generation`과 별개입니다. 세대 비교만으로 진행 중인 쓰기의 종료를 보장할 수 없으므로 모든 접근이 끝나기 전 재사용을 금지합니다.

## 설계하면서 존재하는 제약

큐 설계안 4에서는 한 슬롯의 작성이 끝나기 전까지 해당 슬롯을 인출하거나 재사용할 수 없습니다. 후속 이벤트는 먼저 인출할 수 있지만 처리 중인 이벤트가 차지한 공간은 계속 필요합니다.

### 동기화와 종료

- **데이터 가시성** — 작성자가 결과를 모두 기록한 뒤 완료 인덱스를 게시하고 소비자가 그 게시를 확인한 뒤 읽습니다. 동일한 동기화 수단이나 `Release`/`Acquire`로 순서를 보장하면 본문 필드마다 별도 락을 둘 필요가 없습니다. 상태를 독립적으로 조회한다면 그 경로도 동기화합니다.
- **큐 동시 접근** — [현재 큐](../../Kernel/Private/Notify/ImageNotifyQueue.h)는 외부 `EX_PUSH_LOCK`으로 접근을 직렬화합니다. 동기 완료와 여러 비동기 완료가 동시에 생산할 수 있으므로 `TSpscCircularQueue`를 무보호로 공유하지 않습니다. 호출 문맥별 메모리 접근과 잠금 허용 조건을 검토한 후 직렬화 또는 다중 생산자용 큐를 선택합니다.
- **메모리 위치** — 기존 슬롯은 `EPoolType::Paged`이고 경로는 `FPageString`입니다. 각 완료 경로에서 접근 가능한 데이터와 해제 가능한 자원을 검토합니다. 필요하면 완료에 필요한 작은 상태와 인덱스만 별도 비페이지 영역에 두고 문자열은 인출 경로에서 처리합니다.
- **종료** — 신규 슬롯 발급을 중단하고 진행 중인 접근과 인출이 모두 종료된 뒤 저장소를 해제합니다. 시간 초과는 계측과 경고에 사용합니다. 타임아웃만으로 쓰기 중인 슬롯을 반환하지 않습니다.

### 커널과 Agent의 전달 형식

[`FImageNotifyRecord`](../../Core/Public/DeviceControl/Protocols/ImageNotifyProtorol.h)는 40바이트이며 경로 256바이트를 포함한 `FImageNotifySlot`은 296바이트입니다. [`FImageLoadLogRecord`](../../Agent/Public/Logging/Records/NotifyLogRecords.h)는 32바이트입니다. 구조체 크기만 바꾸면 기존 Agent가 슬롯 경계를 잘못 해석할 수 있습니다.

1. [공용 타입](../../Core/Public/Notify/ImageNotifyTypes.h)에 고정 폭 필드와 값의 의미를 정의합니다. 기존 IOCTL을 유지하고 새 레이아웃은 버전이 구분되는 요청으로 제공하는 방안을 검토합니다.
2. 새 Agent가 구형 드라이버를 만나면 기존 형식으로 읽고 판단 정보는 '미제공'으로 표시합니다. 구형 Agent의 기존 요청에는 기존 크기로 응답합니다. 길이 오류를 구형 형식으로 추측해 해석하지 않습니다.
3. [로그 형식](../../Agent/Public/Logging/LogFormat.h)과 [리더](../../Agent/Private/Logging/BinaryLogReader.cpp), 작성기, 표시 도구를 함께 검증합니다. 과거 기록의 누락 필드를 허용으로 추정하지 않습니다. 발생 순서가 필요한 화면은 `LoadedAt`과 세션 내 `EventId`를 사용합니다.

## 고려해야 하는 문제점

### 포화와 지연

기본안은 빈 슬롯이 없으면 신규 알림을 드롭하고 원인별 카운터를 증가시키는 방식입니다. 기존의 가장 오래된 레코드 제거와 유실 대상이 달라지므로 변경 전 동의가 필요합니다. 완료 대기열도 전체 슬롯 수를 담을 수 있게 합니다. 정상적으로 소유권이 유지되면 같은 인덱스를 두 번 게시할 수 없습니다. 완료 큐 삽입 실패는 내부 오류로 계측하고 미전달 슬롯을 추적합니다.

| 현상 | 확인할 수치 | 판단 |
| --- | --- | --- |
| `Pending`만 증가 | 처리 지연 p95/p99, 최대 대기 시간, 종료 사유별 건수 | 비동기 처리 지연 또는 종료 누락 확인 |
| `Ready`만 증가 | 완료부터 인출까지 지연, 요청 간격, 배치당 인출 수 | Agent 소비 지연 확인 |
| `Free`가 0에 도달 | 최대 점유, 신규 드롭, 초기화 실패 | 필요 시 동기 이벤트 예약 용량 또는 분리 발행 검토 |

평균 `Pending` 수는 안정된 구간에서 초당 비동기 건수와 평균 처리 시간(초)의 곱으로 추정합니다. 예를 들어 초당 1,000건에 평균 10ms이면 약 10건입니다. 순간 집중과 오래 걸리는 작업은 별도 측정해야 합니다. [`ImageNotifyMaxInfos`](../../Kernel/Private/Notify/ImageNotifyQueue.h) 2,048건과 [순환 큐의 여분 한 칸](../../Kernel/Public/Containers/KrnlSpscCircularQueue.h#L120)을 적용하면 두 `uint16` 배열은 2 × 2,049 × 2 = 8,196바이트입니다. 정렬, 관리 정보, 확장 필드와 경로 할당은 제외한 계산입니다.

### 구현 전 결정할 항목

단일 최종 로그를 유지할지, 완료 전에도 로드 사실을 보여 줘야 할지 먼저 결정합니다. 별도 발행을 택하면 결합 기한과 한쪽이 유실된 경우의 표시 방식을 정합니다. 단일 로그를 택하면 완료 순서 인출 허용 여부와 포화 시 유실 대상, 기존 통신 형식 지원 범위를 확정합니다.

### 완료 기준 (Acceptance Criteria)

- [ ] A~E 사례에서 판단과 실행 결과가 기대값과 일치하고 동일 규칙 버전의 동시 로드가 섞이지 않습니다.
- [ ] A를 보류하고 B, C를 완료하면 A 완료 전에 B와 C를 인출합니다. 이후 A는 한 번만 반환됩니다.
- [ ] 즉시 완료, 예약 실패, 취소, 양 단계 정리 경로에서 `Pending` 잔류나 중복 게시가 없습니다.
- [ ] 작은 테스트 풀을 반복 포화시켜 재사용 전후의 경로, 상태, 세대를 확인합니다. 새 알림 드롭이 정책 실행 결과를 바꾸지 않습니다.
- [ ] 동시에 여러 건을 완료하고 인출해도 누락 필드와 중복 인덱스가 없습니다. 정지 상태에서 전체 슬롯 수가 `Free`, 처리 중, `Ready`, 인출 중 슬롯 수의 합과 같습니다.
- [ ] 완료 직전 종료와 장기 대기 시나리오에서 작업 중인 슬롯을 재사용하거나 해제하지 않습니다.
- [ ] 구·신 Agent와 드라이버 조합, 과거 로그, 잘못된 레코드 크기를 [로그 테스트](../../Agent/Tests/BinaryLogTests.cpp)와 통합 테스트로 확인합니다.
- [ ] 동일 부하에서 기존 방식과 개선안의 드롭, 점유율, 인출 지연, CPU 및 메모리를 비교해 이슈에 첨부합니다.

문서 구성은 [Unreal Engine Issues의 공개 사례](https://issues.unrealengine.com/issue/UE-421794)의 설명, 재현 절차, 기대·실제 결과 구분을 따르고 Argus의 설계 비교와 검증 항목을 추가했습니다.
