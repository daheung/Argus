# [Kernel][Agent] Image Notify에 이미지별 정책 판단과 최종 실행 결과가 누락됨

## 현재 구현 및 상황

이미지 로드 콜백에서 `SecurityManager::Execute`가 정책을 평가하고, 이어서 `OnImageNotify`가 이미지 정보를 큐에 저장합니다. 비동기 작업의 결과는 규칙 버전별로 집계합니다. Agent는 큐에서 꺼낸 이미지 정보를 `ImageLoad` 로그로 기록합니다.

- 확인 범위는 2026-12-14 Argus 작업 트리의 정적 분석입니다. HEAD `ae1dce9` 이후 변경을 포함합니다. 실행 재현과 성능 측정은 아직 진행하지 않았습니다.
- 관련 문서는 저장소의 `Docs/Issue/IMAGE_NOTIFY_DECISION.md`입니다.

## 문제 설명 및 제약

1~5번은 현재 코드에서 확인한 정보 누락과 처리 순서입니다. 6~8번은 APC가 큐의 객체를 직접 갱신하고 완료된 건만 인출하도록 변경할 때 생기는 제약입니다.

1. **정책 평가 결과가 알림으로 전달되지 않습니다** `HandleImageNotifyRoutineFunc`는 `Execute(View)`의 반환값을 저장하지 않습니다. `OnImageNotify`에는 경로, PID, 이미지 정보만 전달됩니다. (`Driver.cpp:251`)

2. **Completed만으로 미매칭과 허용을 구분할 수 없습니다** `ForEach`의 콜백은 범위 미일치와 신뢰 허용에서 모두 `false`를 반환합니다. 끝까지 적용 대상이 없으면 `Execute`는 두 경우 모두 `Completed`를 반환합니다. (`SecurityManager.cpp:280`)

3. **규칙별 합계에는 어느 로드가 실패했는지 남지 않습니다** `Borrow(Rule.RuleId, Rule.Generation)`은 같은 정책 버전의 실행 상태를 공유합니다. 성공과 실패를 합산해도 개별 로드의 결과는 알 수 없습니다. (`SecurityManager.cpp:284`)

4. **비동기 작업을 예약할 때 갱신할 알림 객체가 없습니다** `Execute`가 `Deferred`를 반환한 뒤에야 `OnImageNotify`가 지역 객체를 만들고 `MoveTemp`로 큐에 옮깁니다. 이 지역 객체의 주소를 완료 시점까지 사용할 수 없습니다. (`ImageNotifyQueue.cpp:16`)

5. **커널 구조체만 확장하면 Agent 로그까지 전달되지 않습니다** `FImageNotifyRecord`와 `FImageLoadLogRecord`에는 정책 판단과 실행 결과 필드가 없습니다. `FImageNotifyInfo`에 필드를 추가해도 자동으로 복사되지 않습니다. (`ImageNotifyProtorol.h:8`)

6. **Pop을 제한해도 포화 시 처리 중인 객체가 제거될 수 있습니다** `PushDropOldestIfFull`은 가득 찬 큐의 선두 슬롯을 `DestructItem`으로 소멸시킵니다. `TryPop`의 Pending 검사만으로 이 경로를 막을 수 없습니다. (`KrnlSpscCircularQueue.h:274`)

7. **조건부 인출은 남아 있는 객체의 주소도 바꿉니다** `TryPopByPredicate`는 중간 항목을 꺼낸 뒤 앞쪽 객체를 빈자리로 옮기고 원래 객체를 소멸시킵니다. 처리 중인 객체의 주소가 유지되지 않습니다. (`KrnlSpscCircularQueue.h:396`)

8. **선두의 Pending을 인출 실패로 처리하면 배치 전체가 멈춥니다** `DeviceControlGetImageNotify`는 `TryPop`이 `false`이면 `break`합니다. 선두의 Pending을 실패로 처리하면 뒤에 완료 건이 있어도 해당 요청에서 더 읽지 않습니다. (`DeviceControl.cpp:373`)

**기대 결과**  수집된 이미지 로드마다 최초 판단과 최종 결과를 한 건으로 기록합니다. 특정 로드의 처리가 지연돼도 이후에 완료된 다른 로드는 먼저 인출할 수 있어야 합니다.

## 확인 절차

다음은 실행 검증을 위한 절차입니다.

1. 테스트 환경에서 범위 미매칭, 신뢰 허용, 비동기 적용 대상에 해당하는 이미지 로드를 각각 한 건씩 발생시킵니다.
2. 비동기 작업의 완료 전후로 Image Notify를 인출하고 Agent의 ImageLoad 로그를 확인합니다.
3. 같은 규칙 버전에 대해 서로 다른 결과를 내는 두 건을 테스트 대역으로 실행하고 개별 로그와 비교합니다.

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

Argus 타입으로는 `TPageArray<TKrnlSharedPtr<FImageNotifyExecutionInfo>> ImageExecutions`에 해당합니다. 기존 `ImageRulesExecutionState`는 규칙별 통계를 계속 관리합니다.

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

- **장점** — 기존 배치 인출 루프를 유지할 수 있고 Agent에서 결과를 따로 결합할 필요가 없습니다.
- **단점** — A만 대기 중이어도 뒤의 B와 C를 읽지 못합니다. Agent가 다시 요청해도 A의 상태가 바뀌기 전까지는 같은 결과를 받습니다.
- **제약** — 현재 `PushDropOldestIfFull`은 포화 시 선두를 제거합니다. 선두가 처리 중이면 신규 알림을 드롭하는 등 별도 정책이 필요합니다.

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

- **장점** — 별도의 완료 큐 없이 처리된 이벤트를 먼저 전달할 수 있습니다.
- **단점** — 현재 구현은 찾은 항목 앞의 요소들을 이동합니다. 완료 항목 하나를 꺼낼 때 최악의 경우 큐 길이에 비례하는 탐색과 이동이 발생합니다.
- **제약** — APC가 주소를 보관한다면 큐에는 이동 가능한 인덱스나 공유 포인터를 넣고 실제 객체의 주소를 유지해야 합니다. 발생 순서와 인출 순서도 달라집니다.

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

- **장점** — 완료를 기다리는 동안 최초 알림을 큐에 보관할 필요가 없습니다. 로그에서 발생 시각과 완료 시각을 각각 관찰할 수 있습니다.
- **단점** — 비동기 처리 건은 레코드가 두 개 생깁니다. Agent에 결합용 저장 공간과 보관 기한이 필요합니다.
- **제약** — 결과가 먼저 도착하거나 한쪽이 유실될 수 있습니다. 결과 미수신과 실제 실행 실패를 구분하고, 동기 종료 건의 추가 결과 발행 여부를 정해야 합니다.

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

- **장점** — 완료 항목을 찾으려고 대기 중인 레코드를 순회하거나 이동할 필요가 없습니다. Agent는 완성된 로그 한 건을 받습니다.
- **단점** — 인덱스 저장 공간과 슬롯 관리가 필요합니다. 대기 건이 모든 슬롯을 차지하면 완료 큐가 비어 있어도 신규 알림을 저장할 수 없습니다.
- **제약** — 여러 작업이 동시에 완료될 때 게시 순서를 동기화해야 합니다. 쓰기와 인출이 끝나기 전 슬롯 재사용을 막고 취소·종료 경로에서도 소유권을 한 번만 반환해야 합니다.

## 설계하면서 존재하는 제약

큐 설계안 4에서는 결과 기록을 마친 뒤 슬롯 번호를 한 번만 게시합니다. 모든 쓰기와 인출이 끝날 때까지 슬롯을 재사용하지 않습니다. 포화 시에도 진행 중인 슬롯을 보호하고 기존 Agent와 로그의 호환성을 유지합니다.

## 고려해야 하는 문제점

발생 순서와 완료 순서가 달라질 수 있습니다. 완료 순서 인출을 허용할지, 모든 슬롯이 사용 중일 때 신규 알림을 드롭할지 검토합니다. 완료 전에 로드 사실을 표시해야 한다면 구조체 설계안 3을 검토합니다.

### 완료 기준 (Acceptance Criteria)

- [ ] 미평가, 미매칭, 신뢰 허용, 적용 성공, 실패, 취소, `Rundown`을 구분합니다.
- [ ] A 보류 중 B와 C를 먼저 인출하고 A 완료 후 A만 한 번 인출합니다.
- [ ] 같은 정책 버전에서 동시 발생한 두 로드의 결과가 섞이지 않습니다.
- [ ] 즉시 완료, 예약 실패, 취소, 포화, 종료 시 중복 게시나 처리 중 슬롯 재사용이 없습니다.
- [ ] 수집 실패가 정책 실행에 영향을 주지 않으며 드롭과 대기 시간을 측정할 수 있습니다.
- [ ] 기존 Agent, 드라이버, 과거 로그와의 호환성을 확인합니다.
- [ ] 재현 로그 및 동일 부하에서의 개선 전후 인출 지연과 드롭 수를 첨부합니다.
