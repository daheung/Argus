# 이미지 보호 설계와 트러블슈팅

Argus 1.5.14의 사용자 모드 이미지 보호 경로를 설명합니다. 정책이 DLL을 제거 대상으로 결정한 시점, Windows가 APC를 전달한 시점, 메모리 관리자가 언맵 결과를 돌려준 시점은 서로 다를 수 있습니다. 드라이버 로그와 실행 카운터를 읽을 때도 이 세 시점을 구분해야 합니다.

## 파일 접근과 이미지 로드의 적용 시점

게임 프로세스에서 특정 DLL의 사용을 일시적으로 제한해도 다른 프로세스나 파일 검사기는 그 DLL을 열고 읽을 수 있어야 합니다. Argus의 이미지 규칙은 파일 열기·읽기·쓰기 요청을 그대로 두고, 사용자 모드 이미지 로드 알림에서 대상 프로세스와 이미지 경로, 서명 수준을 평가합니다. 규칙 적용의 목표는 대상 프로세스에 매핑된 뷰를 가능한 한 일찍 제거하는 것입니다. 이미지 진입점 실행 전에 제거를 마친다는 보장은 없습니다.

규칙은 프로세스별 전체 이미지, 특정 파일, 디렉터리 트리를 대상으로 할 수 있습니다. 파일·디렉터리 규칙에서 `Actor`가 비어 있으면 모든 프로세스가 대상입니다. `Execute`는 범위가 일치하고 이미지 서명 수준이 해당 규칙의 `ImageTrustSet`에서 허용되지 않을 때 첫 차단 규칙을 선택합니다. 현재 진입점은 새 이미지 로드 알림이므로, 정책을 켜기 전에 이미 존재하던 매핑을 열거해 제거하는 작업은 이 경로의 적용 범위 밖입니다. [이미지 규칙 정의](../Kernel/Private/Security/SecurityImageRules.h) · [이미지 로드 알림](../Kernel/Private/Driver.cpp)

## 한 번의 로드 요청이 처리되는 과정

1. **규칙 판정과 상태 대여.** `FSecurityManager::Execute`는 규칙 저장소의 읽기 락 안에서 차단을 결정한 `(RuleId, Generation)`의 상태를 대여합니다. 판정 직후 다른 스레드가 규칙을 갱신해도, 이미 접수한 작업의 결과는 원래 세대에 쌓입니다.
2. **APC 예약.** `ApplyImageProtections`는 인자를 확인하고 `DeferApplyImageProtections`의 예약 결과를 상위 상태로 변환합니다. 후자는 알림을 처리 중인 스레드에 normal kernel APC를 등록합니다. `STATUS_PENDING`과 `Deferred`는 큐 삽입 성공을 뜻합니다. 실제 언맵 결과는 나중에 결정됩니다.
3. **실행 승인.** APC의 normal routine은 `StateLock` 안에서 해당 세대의 `bActive`를 확인합니다. 활성이면 `UnmapAttempts`를, 비활성이면 `PolicyCancellations`를 1 증가시킵니다. 판정 뒤에는 락을 풉니다. 이 판정이 먼저 끝난 요청은 직후에 규칙이 해제돼도 언맵을 진행합니다.
4. **언맵과 결과 기록.** `ApplyImageProtectionsImpl(Process, ImageBase)`은 `PASSIVE_LEVEL`에서 필요할 때 대상 프로세스에 attach하고, 해당 주소를 포함하는 뷰의 언맵을 호출한 뒤 detach합니다. 함수는 결과를 로그에 쓰고 상태 코드를 반환합니다. APC가 그 반환값으로 성공·실패를 집계하고 컨텍스트를 해제합니다. [세 함수의 API 계약](../Kernel/Private/Security/새%20폴더/SecurityManager.h) · [APC 실행 경로](../Kernel/Private/Security/새%20폴더/SecurityManager.cpp)

### API 반환값을 읽는 방법

| 호출자가 본 값 | 해당 호출에서 확인된 일 |
|---|---|
| `Execute` → `Completed` | 유효한 이미지 알림을 검사했지만 차단 규칙을 선택하지 않아 예약을 생략했습니다. |
| `ApplyImageProtections` → `Deferred` | 하위 함수가 `STATUS_PENDING`을 반환했습니다. APC가 처리할 요청이 큐에 들어갔습니다. |
| `ApplyImageProtections` → `FailedInsufficientResources` | APC 컨텍스트 할당이 실패했습니다. 실행 상태에는 `ApcAllocation`과 `STATUS_INSUFFICIENT_RESOURCES`가 남습니다. |
| `ApplyImageProtections` → `FailedInvalidParameter` | 프로세스·주소·상태 중 하나가 비었거나 큐 삽입이 실패했습니다. 삽입 실패의 하위 반환값은 `STATUS_INTERNAL_ERROR`이고 상태에는 `ApcInsertion`이 남습니다. |
| `ApplyImageProtectionsImpl` → `NTSTATUS` | 이 값은 APC 안에서 얻은 실제 언맵 결과입니다. APC는 이를 성공·실패 카운터에 반영합니다. |

예를 들어 상위 호출이 이미 `Deferred`를 반환한 뒤에도 나중에 `image.unmap_failed`가 찍힐 수 있습니다. 앞선 반환값은 예약에, 뒤의 로그는 메모리 관리자 호출에 대응합니다. 이미지 로드 콜백은 이 상위 상태를 Windows에 차단 결정으로 반환하지 않습니다. [콜백과 보안 관리자 호출](../Kernel/Private/Driver.cpp)

## 소유권과 삭제 계약

### 설계 의도 — 규칙 조회 락을 어디에서 놓는가

이미지 로드 알림에서 차단 규칙을 고르는 시점과 APC가 언맵 결과를 기록하는 시점 사이에는 규칙이 갱신되거나 삭제될 수 있습니다. 이 설계에서 **규칙 조회 락의 보호 범위는 차단을 결정한 세대의 실행 상태를 대여할 때까지**입니다. 이후에는 그 상태에 대한 강한 참조가 APC의 최종 처리까지 이어집니다.

규칙 조회에 쓰는 `ForEach`의 읽기 가드는 현재 스레드에서 `KeEnterCriticalRegion()`을 호출하고 공유 푸시 락을 획득합니다. 이 드라이버는 바로 그 스레드에 normal kernel APC를 예약합니다. 가드의 해제를 APC의 normal routine으로 미루면, 스레드가 critical region을 벗어나야 그 루틴이 실행될 수 있는데 critical region을 벗어나는 코드가 그 루틴 안에 있게 됩니다. 또 읽기 락을 계속 잡고 있는 동안에는 규칙 갱신·삭제에 필요한 쓰기 락도 획득할 수 없습니다. 그래서 가드는 `ForEach`가 반환될 때 원래 호출 경로에서 해제합니다. [규칙 순회](../Kernel/Private/Security/SecurityImageRules.h) · [읽기 가드의 획득과 해제](../Kernel/Public/Containers/KrnlContainerLock.h)

**강한 참조를 얻는 순서도 중요합니다.** 규칙 락을 먼저 풀고 `Borrow(RuleId, Generation)`를 호출하면, 그 사이 갱신이 끝나 이전 세대가 저장소에서 사라질 수 있습니다. 현재 코드는 매칭된 규칙을 읽는 동안 `Borrow`를 완료합니다. APC 컨텍스트가 이 참조를 보유하면 정책 갱신은 대기 중인 APC와 독립적으로 진행할 수 있고, APC는 원래 세대에 취소 또는 언맵 결과를 기록할 수 있습니다. 실행 단계에서는 해당 세대의 `StateLock`만 짧게 잡아 활성 여부와 카운터를 다루고, 실제 언맵 호출 전에 풉니다. [상태 대여와 APC 처리](../Kernel/Private/Security/새%20폴더/SecurityManager.cpp)

아래 순서는 규칙 갱신이 APC 전달보다 먼저 끝나는 경우입니다. 실행 상태를 별도 객체로 둔 덕분에 갱신 스레드는 이전 세대를 비활성화할 수 있고, 대기하던 APC는 그 결정을 읽고 같은 세대에 취소를 기록할 수 있습니다.

```mermaid
sequenceDiagram
    participant N as 이미지 로드 알림
    participant R as 규칙 저장소
    participant S as 3세대 실행 상태
    participant U as 규칙 갱신 스레드
    participant A as APC normal routine
    N->>R: 읽기 락 획득 후 3세대 규칙 매칭
    N->>S: Borrow로 강한 참조 확보
    N->>R: ForEach 반환 시 읽기 락 해제
    N->>N: 강한 참조를 컨텍스트에 복사하고 APC 예약
    U->>R: 쓰기 락 획득 후 4세대 준비
    U->>S: StateLock 안에서 3세대 비활성화
    U->>R: 규칙 갱신 완료 후 쓰기 락 해제
    A->>S: StateLock 안에서 비활성 확인 및 취소 집계
    A->>S: 컨텍스트 해제 시 강한 참조 반환
```

### 1.5.14 코드로 따라가는 락과 참조의 수명

**① `Execute`가 `ForEach` 안에서 `Borrow`를 호출하는 줄이 출발점입니다.** 아래는 규칙 범위와 서명 조건을 통과한 뒤 실행되는 두 줄입니다. 람다의 `return true`는 첫 차단 규칙에서 순회를 멈춥니다. `State`는 람다 바깥의 지역 변수이므로 `ForEach`가 반환된 뒤에도 유효합니다. [Execute의 매칭 분기](../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L275)

```cpp
State = ImageRulesExecutionState.Borrow(Rule.RuleId, Rule.Generation);
return true;
```

여기에는 읽기 가드가 두 개 있습니다. 바깥쪽 `ForEach`의 `FLock::FReadGuard Guard(Lock)`은 규칙 배열의 원소와 그 세대를 보호합니다. 안쪽 `Borrow`의 `TPageArrayLock::FReadGuard Guard(Lock)`은 실행 상태 배열의 슬롯을 보호합니다. `Borrow`는 안쪽 가드가 살아 있는 동안 `return FStatePtr(States[Index]);`로 강한 참조를 복사합니다. 안쪽 가드는 `Borrow` 반환 시, 바깥쪽 가드는 `ForEach` 반환 시 해제됩니다. 각 가드의 소멸자는 푸시 락을 풀고 `KeLeaveCriticalRegion()`을 호출합니다. 따라서 이후 APC에 넘겨야 할 규칙 배열 원소나 읽기 가드는 없습니다. [ForEach](../Kernel/Private/Security/SecurityImageRules.h#L248) · [Borrow](../Kernel/Private/Security/SecurityImageRules.cpp#L44) · [가드 소멸자](../Kernel/Public/Containers/KrnlContainerLock.h#L48)

**② APC가 소유권을 얻는 지점은 컨텍스트 생성자입니다.** `ApplyImageProtections`와 `DeferApplyImageProtections`는 모두 `const FStatePtr&`로 지역 핸들을 전달받습니다. 아래 호출이 생성자를 실행하면 멤버 초기화식 `State(InState)`가 APC 소유의 강한 참조를 하나 더 만듭니다. 생성자 본문의 `ObReferenceObject(Process)`는 대상 프로세스 객체의 수명을 별도로 확보합니다. 이후 `Execute`가 반환해 지역 핸들이 소멸해도 APC는 두 객체를 사용할 수 있습니다. [컨텍스트 생성자와 Release](../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L635)

```cpp
ConstructItem(NormalContext, Process, ImageBase, State);
```

**③ 갱신과 실행이 경합할 때는 두 함수가 같은 `StateLock`에서 만납니다.** 갱신 경로의 `DeactivateState`는 이전 세대의 `State->bActive = false;`를 기록합니다. APC의 `ApcNormalRoutine`은 컨텍스트가 보유한 객체를 `auto& Execution = *Context->State.Get();`으로 빌려 같은 락 안에서 `bAttempt = Execution.bActive;`를 읽습니다. 이 지역 변수에 담긴 값이 이번 요청의 실행 여부를 결정합니다. [DeactivateState](../Kernel/Private/Security/SecurityImageRules.cpp#L178) · [ApcNormalRoutine의 승인과 결과 집계](../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L694)

| 같은 세대의 락을 먼저 획득한 경로 | 코드에서 이어지는 동작 |
|---|---|
| 갱신 경로가 먼저 비활성화 | APC가 `false`를 읽고 `PolicyCancellations`를 증가시킵니다. `if (bAttempt)` 본문을 건너뛰고 컨텍스트를 해제합니다. |
| APC가 먼저 실행 승인 | APC가 `true`를 읽고 `UnmapAttempts`를 증가시킨 뒤 락을 풉니다. 그 직후 규칙이 갱신돼도 이미 읽은 값으로 언맵을 호출합니다. 반환 후 이전 세대의 락을 다시 잡아 성공 횟수 또는 실패 횟수·단계·상태 코드를 기록합니다. |

1.5.14의 실제 호출은 `Manager->ApplyImageProtectionsImpl(Context->Process, Context->ImageBase)`입니다. `Manager`는 큐 삽입 시 첫 번째 시스템 인자로 전달한 `this`이고, 이 비정적 멤버 함수의 인자는 프로세스와 주소 두 개입니다. 시도 횟수와 결과는 호출자인 APC가 기록합니다. `ApplyImageProtectionsImpl`의 책임은 대상 프로세스 문맥에서 언맵을 호출하고 로그와 `NTSTATUS`를 돌려주는 데까지입니다. [큐 삽입과 언맵 구현](../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L738)

**④ 마지막 참조가 언제 풀리는지는 종료 경로를 보면 알 수 있습니다.** 컨텍스트 할당 실패 시에는 생성자 실행 전이므로 APC 몫의 참조가 없습니다. 생성 이후에는 큐 삽입 실패, normal routine 완료(정책 취소 포함), 스레드 종료에 따른 rundown 중 해당 경로 하나에서 `Release()`를 호출합니다.

```cpp
ObDereferenceObject(Process);
DestructItem(this);
FKrnlMemory::Free(this);
```

`DestructItem(this)`에서 컨텍스트 멤버인 `FStatePtr`의 소멸자가 강한 참조를 반환합니다. 이 함수는 실행 상태 배열을 수정하지 않습니다. `DeactivateState`에서도 지역 대여 핸들의 스코프를 먼저 끝낸 뒤 `TryRemove`를 호출합니다. 그래야 `RemoveImpl`의 `States[Index].IsUnique()` 검사에 삭제 요청자 자신의 임시 참조가 포함되지 않습니다. 그 순간 APC가 여전히 소유 중이면 삭제는 실패하고 항목은 남습니다. [종료 경로](../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L723) · [단독 소유 검사](../Kernel/Private/Security/SecurityImageRules.cpp#L65)

### 객체별 소유권

| 대상 | 소유자와 수명 | 설계 이유 |
|---|---|---|
| 이미지 규칙 | `FSecurityImageRules`가 페이징 배열에 보관합니다. 같은 키의 정책 내용이 바뀌면 ID를 유지하고 세대를 올립니다. | 배열 원소 주소는 재배치나 삭제로 바뀔 수 있어 APC가 보관하기에 적합하지 않습니다. |
| 세대별 실행 상태 | `FSecurityImageRulesExecutionState`가 `TPageArray<FStatePtr>`에 강한 참조를 보관합니다. 상태 객체는 비페이징 풀에 있고 APC 컨텍스트도 강한 참조 하나를 갖습니다. | 배열이 이동해도 객체의 주소와 수명이 유지됩니다. 저장소 락은 추가·대여·삭제를, 객체의 `StateLock`은 활성 플래그와 통계를 보호합니다. |
| 대상 프로세스 | APC 컨텍스트가 `PEPROCESS`를 별도로 참조합니다. 큐 삽입 실패, 정상 처리, 스레드 종료 시 rundown 중 해당 경로에서 반환합니다. | 알림 콜백의 참조는 콜백 처리 후 반환됩니다. 전역 규칙에는 참조할 `Actor`가 없을 수도 있습니다. |
| 매니저와 이미지 주소 | APC에는 매니저의 비소유 포인터와 알림 당시의 `ImageBase`가 전달됩니다. | 매니저는 콜백보다 오래 살아 있어야 합니다. 프로세스 참조만으로 특정 뷰나 주소의 재사용까지 고정할 수는 없습니다. |

예를 들어 같은 규칙이 3세대에서 4세대로 갱신되면, 3세대는 비활성화됩니다. 대기하던 APC가 나중에 실행 승인을 확인하면 3세대의 취소 횟수가 올라갑니다. 이미 승인을 받은 APC의 결과도 3세대에 기록됩니다. 4세대는 자체 카운터로 시작합니다.

등록 시 `Add`는 중복 키나 할당 실패에 `false`를 반환하고, `Borrow`는 키가 없으면 빈 핸들을 반환합니다. 삭제 시 `TryRemove`는 저장소가 유일한 강한 소유자일 때만 성공합니다. `Remove`는 같은 조건을 기대하며 외부 참조가 남아 있으면 `CORE_CHECK`를 수행하고 실행이 계속되면 `false`를 반환합니다. 두 함수 모두 키가 없으면 `false`입니다. 비활성화 시점의 삭제 시도가 실패하면 항목은 저장소에 남습니다. 마지막 대여자가 참조를 반환한 뒤 항목을 제거하려면 별도의 명시적 삭제가 필요합니다. [실행 상태 저장소](../Kernel/Private/Security/SecurityImageRules.cpp) · [Argus 컨테이너와 Unreal Engine 대응 개념](API/Containers/README.md) · [TKrnlSharedPtr 사용 예](API/Containers/TKrnlSharedPtr.md)

### 등록과 갱신 중 실패하면 어떤 상태가 남는가

규칙의 등록 키는 프로세스 객체, 이미지 범위, 경로입니다. 새 키에는 새 ID와 1세대를 부여합니다. 같은 키에 동일한 서명 허용 집합과 콘텐츠 검사 옵션을 다시 보내면 기존 세대와 통계를 유지합니다. 옵션을 바꾸면 먼저 다음 세대의 상태를 할당하고, 성공한 뒤 기존 세대를 비활성화합니다. 다음 세대 할당이 실패한 경우에는 기존 규칙을 계속 사용할 수 있습니다. 신규 규칙의 상태 할당이 실패하면 같은 쓰기 락을 보유한 동안 방금 추가한 규칙 원소를 되돌립니다. [등록 및 갱신 구현](../Kernel/Private/Security/SecurityImageRules.cpp)

### 대여와 락의 사용 예

다음 코드는 커널 진단 코드가 이미 알고 있는 규칙 세대의 실패 정보를 읽는 예입니다. 저장소의 `Borrow`는 IRQL ≤ `APC_LEVEL`에서 호출합니다. 반환된 핸들이 상태의 수명을 보장하는 동안, `StateLock`으로 마지막 실패 단계와 상태 코드를 한 쌍으로 읽습니다.

```cpp
auto State = Manager.GetImageRulesExecutionState().Borrow(RuleId, Generation);
if (State)
{
    TNonPageArrayLock::FGuard Guard(State->StateLock);
    OutFailureStage = State->LastFailureStage;
    OutFailureStatus = State->LastFailureStatus;
}
```

`LastFailureStage == None`은 그 세대에서 기록한 실패가 없다는 뜻입니다. 진단용 핸들도 강한 참조이므로 삭제를 시험할 때는 먼저 핸들의 스코프를 끝내야 합니다. APC는 실행 여부를 판정하거나 결과를 기록할 때만 이 스핀락을 잡습니다. 대상 프로세스에 attach하거나 언맵 API를 호출하는 동안에는 잡지 않습니다.

## 트러블슈팅

아래 카운터는 규칙 **한 세대의 누적값**입니다. `LastFailureStage`와 `LastFailureStatus`는 같은 락에서 함께 읽어야 하며, 후속 실패가 발생하면 덮어씁니다. 개별 요청을 조사할 때는 커널 로그의 PID·이미지 주소·시각을 함께 확인합니다.

| 관찰한 증상 | 먼저 확인할 값 | 해석 |
|---|---|---|
| 요청이 늘었는데 언맵 로그가 없음 | `EnforcementRequests`, `SchedulingFailures`, `LastFailureStage` | `ApcAllocation`은 컨텍스트 할당 실패, `ApcInsertion`은 큐 삽입 실패입니다. 두 경우 모두 언맵 시도는 0건입니다. |
| 예약에 성공했는데 시도 횟수가 늘지 않음 | `PolicyCancellations`, `ApcRundowns` | 각각 실행 승인 전 정책 해제와 스레드 종료를 의미합니다. 두 값이 그대로라면 아직 대기 중일 수 있습니다. |
| `image.unmap_failed`가 기록됨 | `UnmapAttempts`, `UnmapFailures`, 실패 로그의 `status` | 언맵을 호출한 뒤 실패한 경우입니다. 동일 요청을 자동 재시도하는 경로는 없습니다. |
| 성공 로그는 있는데 원래 이미지 제거 여부가 불분명함 | `image.unmap_succeeded`의 PID와 `image_base`, 해당 시점의 매핑 | 성공 카운터는 호출 당시 그 주소의 뷰를 해제했다는 뜻입니다. 대기 중 주소가 재사용되면 원래 뷰의 동일성은 보장되지 않습니다. |
| 규칙을 갱신했는데 이전 상태가 남음 | 조회한 `RuleId`와 `Generation`, APC와 진단 코드가 보유한 강한 참조 | 상태 조회로 받은 핸들 자체도 강한 참조입니다. 단독 소유 삭제를 시도하기 전에 조회 핸들의 수명도 확인합니다. |

**1.5.13에서 관찰한 사례.** PID 10368의 로그에는 `image_base=00000000747C0000`, `status=0xC0000045`(`STATUS_INVALID_PAGE_PROTECTION`)가 기록됐습니다. 별도로 PID 7824의 WinDbg 스택에서는 IRQL 0에서 normal kernel APC가 실행됐지만 원래 이미지 매핑 함수가 아직 반환하지 않은 상태였습니다. 두 자료가 보여 주는 것은 각각 실패 코드와 APC 전달 시점입니다. 이 기록만으로 조기 실행이나 VAD의 `NoChange`가 PID 10368의 실패 원인이었다고 확정할 수 없습니다. 트러블슈팅 문서 후반의 user APC 경로는 당시 검토한 제안이며, 1.5.14 소스는 normal kernel APC 한 번으로 처리합니다. [원본 로그·호출 스택·가설](Troubleshooting/IMAGE_VIEW_UNMAP.md)

### 카운터로 한 세대의 결과 확인하기

다음은 설명용 예입니다. 한 세대에서 요청 5건이 모두 처리를 마쳤고, 큐 삽입 실패·정책 취소·스레드 종료·언맵 성공·언맵 실패가 각각 한 건이었다면 다음 값이 됩니다.

| 요청 | 예약 실패 | 정책 취소 | APC rundown | 언맵 시도 | 언맵 성공 | 언맵 실패 |
|---:|---:|---:|---:|---:|---:|---:|
| 5 | 1 | 1 | 1 | 2 | 1 | 1 |

실제 언맵 API를 호출한 두 건에 대해서는 한 건이 성공했습니다. 전체 요청 다섯 건 중 어느 단계까지 도달했는지를 물을 때는 예약 실패와 취소도 함께 봐야 합니다. 실행 중 스냅샷에서는 요청을 접수한 뒤 아직 예약이나 실행을 마치지 않은 작업이 있을 수 있습니다. 또한 `UnmapAttempts`는 실행 승인 시 올라가고 성공·실패는 호출이 반환된 뒤 올라가므로, 그 사이에는 시도 수가 결과 합보다 클 수 있습니다. 이 통계로 서명 허용 집합인 `ImageTrustSet`을 자동 변경하는 동작은 없습니다.

### 현재 검증 범위

- **매핑의 동일성.** 알림 당시의 주소와 `PEPROCESS`를 보관해도 해당 주소의 뷰까지 고정되지는 않습니다. 성공 로그를 특정 DLL의 제거 증거로 사용할 때는 그 시점의 매핑 정보가 별도로 필요합니다.
- **매핑 완료 시점.** `PASSIVE_LEVEL`은 언맵 호출의 실행 수준을 설명합니다. 원래 로더가 매핑 작업을 마쳤는지는 같은 요청의 스택과 결과로 확인해야 합니다.
- **드라이버 언로드.** APC는 매니저를 비소유 포인터로 받습니다. 이미지 로드 알림을 해제하는 작업과 이미 대기 중인 APC가 종료되는 작업에는 서로 다른 수명이 적용됩니다. 1.5.14 x64 Debug 빌드는 확인했으며, 언로드와 APC 전달이 겹치는 상황의 런타임 검증은 남아 있습니다.
