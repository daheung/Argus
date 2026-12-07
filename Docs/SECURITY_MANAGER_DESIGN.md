# SecurityManager 기능 정의

상태: 설계안. 아래 API와 동작은 아직 구현 또는 VM 검증이 완료되지 않았다.

이 문서는 `PROCESS_POLICY_DESIGN.md`의 프로세스 정책 구상을 A→B 관계 중심의 커널 `FSecurityManager` 책임으로 구체화한다. A는 접근을 요청하는 보안 주체다. B는 다른 보안 주체일 수도 있고 파일·레지스트리 키·네트워크 끝점 같은 자원일 수도 있다. 처음 구현할 주체 종류는 프로세스다.

## 1. 목적과 경계

[프로젝트 용어](../README.md#정책과-규칙-용어)에 따라 A는 주체(Actor), B는 대상(Target), 요청 작업은 행위(Operation)로 부른다. 내장·동적 등록은 규칙 공급 방식을 나타낸다. 아래는 목표 설계다. 현재 프로세스 생성 콜백은 내장 탐지 규칙의 첫 일치를 차단 상태로 변환한다.

`FSecurityManager`는 다음 두 질문에 대한 커널 내 공통 진입점이다.

1. **Event 경로:** 콜백에서 관찰한 이벤트가 Sigma 탐지 규칙과 일치하는가?
2. **접근 경로:** 콜백의 A→B 요청에 적용할 접근 정책이 있는가? 있다면 그 정책의 Rules를 평가해 허용, 거부 또는 권한 축소 중 무엇을 적용할 것인가?

두 질문은 같은 프로세스 인스턴스 키와 감사 기록 형식을 공유하되, 규칙 저장소·ID 영역·평가 결과를 분리한다. Sigma `Match`는 탐지 기록을 만들 뿐 접근 결정을 변경하지 않는다. 접근 차단에는 별도의 Argus 접근 규칙이 필요하다.

Manager는 **정책 상태, 주체 인스턴스, A→B 정책 선택, Rule 평가 순서, 결정 합성**을 소유한다. 각 콜백의 원본 데이터 형식과 수명은 다르므로 콜백별 어댑터가 이를 타입 있는 공통 요청으로 변환한다. Manager가 반환한 결정은 해당 콜백이 적용한다. YAML 파싱, 로그 출력, IOCTL 버퍼 해석, 파일 I/O는 Manager의 콜백 평가 경로에 넣지 않는다. Agent 인증 상태는 별도로 유지하며 정책으로 Agent 권한을 부여하지 않는다.

## 2. 입력과 결과

| 모델 | 필수 정보 | 의미 |
| --- | --- | --- |
| `FSecuritySubjectView` | 주체 종류와 종류별 안정적인 정체성·분류 정보 | A 또는 B로 쓰이는 주체의 보기. 처음에는 `PEPROCESS`·PID·생성 시각으로 프로세스를 분류하고 스레드는 소속 프로세스와 연결한다. 장래의 장치 주체는 별도 정체성 계약이 필요하다. |
| `FSecurityTargetView` | `Subject` 또는 `Resource` 종류, 정규화된 정체성, 필드 가용성 | B의 판별된 형태. B가 프로세스·스레드면 대상 주체 인스턴스를 담고, 파일 등이라면 자원별 정체성을 담는다. |
| `FAccessRequest` | 도메인·단계, A, B, 작업, 요청 권한, 선택적 호출자·원본·수신자 | **사전** 콜백에서 만든 접근 요청. A→B는 핵심 관계이며 복제 같은 작업의 추가 참여자와 필드 가용성도 보존한다. 콜백 원본 포인터를 장기 보관하지 않는다. |
| `FAccessPolicy` | ID, A selector, B 종류·selector, 작업 범위, 선택적 참여자 조건, Rules, 모드 | A→B 관계에 적용 가능한지 먼저 판단할 정책. Rules는 선택된 정책에서만 평가한다. |
| `FAccessDecision` | 효과, 제거할 권한, 일치한 정책·Rule ID, 정책 세대, 사유·가용성 | 콜백이 적용할 결정. 감사 전용 일치는 실제 효과와 별도로 표시한다. |
| `FEventView` / `FDetectionResult` | 이벤트 종류·필드 / 일치·불일치·필드 누락 | Sigma 단일 이벤트 탐지 결과. 접근 허용·거부를 표현하지 않는다. |

접근 효과는 `Allow`, `Deny`, `RemoveRights`로 구분한다. `Audit`는 효과가 아닌 기록 모드다. 정책 선택과 Rule 평가 모두 `Match / NoMatch / Unavailable`을 구분한다. 필수 A·B 정체성의 누락을 `NoMatch`로 처리하거나 `Not` 조건으로 뒤집어 일치시키지 않는다. 결정에는 적용 정책·Rule과 누락 필드 사유를 남겨 집행 여부를 사후에 확인할 수 있어야 한다.

## 3. 핵심 기능

| 기능 | Manager의 책임 | 호출 지점 |
| --- | --- | --- |
| 정책 게시 | Agent가 전달한 A→B 접근 정책을 검증·컴파일해 불변 스냅샷으로 원자적 게시. 실패하면 이전 세대 유지. | 새 버전드 정책 IOCTL의 `Begin → Add → Commit` |
| 기능 조회 | 자원 종류·작업·효과별 실제 집행 가능 범위 보고. 미지원 `Enforce` 규칙의 Commit 거부. | 정책 등록 전·Commit 시 |
| 선택된 프로세스 등록 | 보호 대상으로 선택된 생성 대상은 콜백 반환 전에, 기존 프로세스는 인증된 Agent 요청 시 현재 인스턴스를 확인한 뒤 등록. 종료 때 해당 키의 기록 제거. | 프로세스 생성·종료 콜백, Agent 관리 경로 |
| 접근 평가 | A와 B를 판별하고 A→B에 적용 가능한 정책을 선택한 뒤, 선택된 정책의 Rules를 평가·합성. | 각 자원의 사전 콜백 |
| 이벤트 탐지 | 연결된 이벤트 어댑터가 공급한 필드로 Sigma 규칙 평가. 탐지 결과만 반환. | 이벤트가 확보된 수집 지점 |
| 상태 조회 | 게시 세대, 어댑터 준비 상태, 등록 오류, 누락 필드·결정 계수 제공. | Agent 진단·감사 경로 |

프로세스 생성에서는 **생성 요청자 A → 새 프로세스 B** 관계의 정책을 선택하고 `create_child` Rules를 평가한다. 생성이 허용되고 보호 대상으로 선택된 경우에만 새 프로세스의 인스턴스 식별 정보를 등록한다. 부모 PID와 실제 생성 요청자를 혼동하거나, 부모의 정책 적용 결과를 자동 상속하지 않는다.

정책 선택에 필요한 필드가 없으면 `Unavailable`로 기록한다. 보호 대상임이 확인된 뒤 필수 인스턴스 식별 정보 등록에 실패하면 생성을 거부한다. 대상 여부조차 확인할 수 없는 경우 시스템 전체를 임의로 차단하지 않고, 필수 정책이 준비되기 전 제품 실행을 막는 시작 게이트에서 처리한다.

## 4. A→B 정책 선택과 Rule 평가

콜백에서 접근을 실제로 허용하거나 제한하기 전에 다음 순서를 지킨다.

1. **어댑터:** 콜백 데이터를 읽어 A, B, 작업, 요청 권한, 평가 단계, 추가 참여자와 필드 가용성을 `FAccessRequest`로 만든다. B가 프로세스나 스레드라면 `Subject` 형태로, 파일·레지스트리 키·네트워크 끝점이라면 `Resource` 형태로 표현한다.
2. **정책 선택:** 게시된 정책의 A selector, B 종류·selector, 작업 범위와 필요한 추가 참여자 조건을 평가한다. 이 단계는 "이 접근 관계에 이 정책을 적용할 것인가"만 결정한다. `Match`인 정책만 다음 단계로 보낸다.
3. **Rule 평가:** 선택된 각 정책의 Rules가 요청 권한, 작업 세부 정보, A·B의 추가 속성 등을 평가해 효과를 낸다. 정책 선택에 실패한 규칙은 평가하지 않는다.
4. **결정 합성·집행:** 모든 선택 정책의 Rule 결과를 합성해 `FAccessDecision`을 반환한다. 콜백 어댑터가 그 효과를 실제 요청에 적용하고 결정 근거를 알림에 기록한다.

정책의 selector는 대상 관계를 고르는 조건이고 Rules는 그 관계에서 어떤 작업을 어떻게 처리할지 정한다. 이 구분을 두면 `A=격리 도구 → B=모든 파일` 정책의 Rules가 `open`을 막을 수 있고, `A=타 프로세스 → B=보호 게임 프로세스` 정책의 Rules가 핸들 권한을 줄일 수 있다. A와 B가 모두 주체인 경우에는 각 인스턴스의 식별 정보를 조회해 정책 selector에 사용할 수 있다.

| 콜백 작업 | 정책의 A | B | 별도 기록할 정보 |
| --- | --- | --- | --- |
| 프로세스 생성 | 생성 요청 스레드의 소유 프로세스 | 생성 대상 프로세스 | 부모 프로세스 |
| 프로세스·스레드 핸들 생성 | 핸들을 받을 프로세스 | 대상 프로세스·스레드 | 실제 호출자 |
| 핸들 복제 | 복제된 핸들을 받을 프로세스 | 대상 프로세스·스레드 | 복제를 시작한 프로세스, 원본 핸들 소유자, 원래 요청 권한 |
| 파일·레지스트리 작업 | 요청 스레드의 소유 프로세스 | 파일·키·값 | 연결된 자원 정체성 |

이 표의 A는 해당 접근권을 갖거나 작업을 수행할 **효과적 접근 주체**다. 실제 호출자와 다를 수 있으므로 감사 기록에서는 둘을 섞지 않는다. 특히 핸들 복제는 수신자 A→대상 B의 권한 정책뿐 아니라 호출자 또는 원본 소유자에 관한 조건이 필요할 수 있다. A→B 두 값만으로 다른 참여자를 버리지 않는다. 정확한 A 또는 B를 콜백에서 얻을 수 없는 작업은 지원 가능한 집행 범위로 광고하지 않는다.

기존 `ProcessPolicy`의 `selector`와 `access_rules`는 등록 시 이 관계 모델로 컴파일하는 입력 형식으로 볼 수 있다. `subject: self` 규칙은 그 프로세스 selector를 A selector로 옮긴다. `resource.target: self`로 보호하는 규칙은 같은 프로세스 selector를 B selector로 옮긴다. 한 정책에 두 종류의 규칙이 있어도 각각 올바른 A→B 관계로 컴파일한다. 주체 소속과 독립적으로 보호할 객체가 필요해도 별도 평가 파이프라인을 만들지 않고 B selector가 그 객체를 고르는 `FAccessPolicy`를 등록한다. 객체 포인터만 영구 저장하거나, 이름 변경 뒤에도 이전 이름 규칙이 자동으로 유지된다고 가정하지 않는다.

`resource: any`는 **해당 자원 종류의 지정된 작업 전체**를 뜻한다. 예를 들어 모든 파일의 `open` 차단은 새 열기 요청에 적용되며, 이미 열린 핸들의 `read`나 메모리 매핑까지 소급 차단했다는 뜻은 아니다. 모든 보안 객체 접근 차단이라는 단일 효과를 제공하려면 자원 종류별 사전 콜백과 기존 접근 경로의 처리 범위를 각각 입증해야 한다. 지원하지 않는 종류·작업·효과는 등록 단계에서 거부한다.

요청자와 대상이 같은 프로세스일 때의 예외, 커널 핸들, Agent 자체 보호는 규칙 순서에 맡기지 않고 명시적 시스템 계약으로 처리한다. A 또는 B의 필수 식별자가 누락되어 정책 선택 자체가 `Unavailable`이면 해당 정책의 Rules를 추측해서 실행하지 않는다. 사전 정의된 `on_unavailable` 효과는 이미 확인된 정책 대상 범위 안에서만 적용하고, 그 밖에는 누락을 감사 기록에 남긴다.

## 5. 결정 합성

1. 고정 시스템 보호 계약을 적용하고, 이어서 A→B selector가 일치한 접근 정책의 Rules만 평가한다.
2. 강제 규칙 중 `Deny`가 하나라도 있으면 거부한다. 그렇지 않으면 모든 `RemoveRights` 마스크를 OR로 합쳐 요청 권한에서 제거한다.
3. `Audit` 규칙은 일치와 가상 결정을 기록하지만 실제 효과를 변경하지 않는다. 일치한 강제 규칙이 없으면 기본값은 `Allow`다. v1에는 허용 예외 규칙과 우선순위를 두지 않는다.
4. Sigma 탐지 결과는 위 합성에 참여하지 않는다. 동일 요청의 탐지·접근 기록은 프로세스 인스턴스 키와 정책 세대로 연계한다.

결정은 `Deny`만이 아니라 `RemoveRights`도 표현해야 한다. 현재 Ob 사전 콜백은 핸들의 접근권을 줄일 수 있으므로, 그 지점에서 전체 핸들 생성 `Deny`를 지원한다고 표시하지 않는다. 레지스트리와 Minifilter는 실제 사전 차단 경로가 완성된 작업에 한해 `Deny`를 지원한다.

## 6. 공개 API 초안

아래는 호출 계약을 설명하는 의사 코드이며, 현재 헤더의 구현 선언이 아니다.

```cpp
class FSecurityManager
{
public:
    EPolicyCommitStatus CommitAccessPolicy(FPreparedPolicySnapshot&& Snapshot) noexcept;
    FCapabilitySet GetCapabilities() const noexcept;

    FAccessDecision EvaluateProcessCreation(const FAccessRequest& Request) noexcept;
    ERegisterStatus RegisterSelectedProcess(const FProcessCreateView& Process) noexcept;
    ERegisterStatus RegisterSelectedProcessById(const FProcessInstanceKey& ExpectedKey) noexcept;
    void OnProcessExit(PEPROCESS Process) noexcept;

    FAccessDecision EvaluateAccess(const FAccessRequest& Request) noexcept;
    FDetectionResult InspectEvent(const FEventView& Event) noexcept;


private:
    FPolicySelection SelectAccessPolicies(const FAccessRequest& Request) noexcept;
    FRuleResults EvaluateSelectedRules(
        const FAccessRequest& Request, const FPolicySelection& Selection) noexcept;
};
```

`EvaluateAccess`는 `SelectAccessPolicies → EvaluateSelectedRules → 결정 합성`을 하나의 평가 범위와 같은 정책 세대에서 실행한다. `EvaluateProcessCreation`도 A→B 접근 평가의 특수 진입점이다. `InspectEvent`는 같은 콜백 데이터에서 만들 수 있는 별도 Sigma 이벤트 보기를 평가하며, 접근 경로의 정책 선택이나 결과를 바꾸지 않는다.

`CommitAccessPolicy`의 준비·버퍼 검증은 관리 경로에서 수행한다. `EvaluateAccess`와 `InspectEvent`는 콜백 경로에서 Agent 응답을 기다리거나 파일을 읽거나 규칙을 컴파일하지 않는다. 반환 객체의 정책·Rule ID 보기는 정책 스냅샷 참조가 살아 있는 동안만 유효하게 하거나 결과에 필요한 정보를 복사한다.

## 7. 구현 경계와 순서

1. `FDriverContext`가 `FSecurityManager`를 소유한다. 프로세스 식별 정보는 공통 인스턴스 레지스트리로 옮기고, 기존 `FProtectedProcessRegistry`와 `FIsolationProcessRegistry`가 표현하던 보호·격리 규칙은 별도 접근 정책으로 옮긴다. 단일 `EPolicyRole` 알림 필드의 호환성은 별도로 다룬다.
2. 공통 `FAccessRequest`, A/B selector, 정책 선택 결과, Rule 평가 결과를 정의한다. 같은 세대 스냅샷을 붙잡은 채 두 단계를 실행한다.
3. 프로세스 생성·종료와 Ob 콜백을 먼저 연결한다. 생성 직후부터 보호해야 하는 대상은 생성 시점에 선택·등록하고, 실행 중인 프로세스를 나중에 보호하는 요청은 인증된 Agent의 `(PID, CreatedAt)`으로 검증해 등록한다.
4. Registry와 Minifilter의 B 정체성 어댑터 및 사전 차단을 완성한 작업만 활성화한다. WFP 경로가 없으므로 네트워크 강제 규칙은 현재 미지원으로 보고한다.
5. Sigma 저장소와 이벤트 어댑터는 독립적으로 연결한다. Sigma 규칙 등록 프로토콜과 Argus 접근 정책 등록 프로토콜은 분리한다.

콜백마다 다른 IRQL·잠금·할당 제약을 준수해야 한다. 게시된 정책은 참조를 잡은 콜백이 끝날 때까지 살아 있어야 하고, 생성·종료·Commit이 경합해도 인스턴스 식별 정보나 정책 스냅샷의 일부만 보이면 안 된다.

## 8. 수용 기준

- A→B가 정책 selector와 일치할 때만 그 정책의 Rules가 평가된다. B가 다른 프로세스인 경우와 파일인 경우 모두 같은 순서를 따른다.
- 동일 프로세스가 Protected와 Isolated에 동시에 해당해도 A로서의 제한과 B로서의 보호가 모두 적용된다.
- 특정 B를 고르는 정책이 지정 객체·작업에만 적용되고, 무관한 객체는 기본 허용된다.
- A 또는 B의 필수 정체성이 누락되면 `Unavailable`로 기록하며 Rules가 임의로 일치하지 않는다.
- 정책 Commit 실패 후 이전 세대의 결정이 계속 사용되며, 규칙 ID·세대·사유가 감사 결과에 남는다.
- 미지원 자원이나 효과를 `Enforce`로 등록하면 명시적으로 실패하고, `Audit`으로 조용히 변경되지 않는다.
- Sigma 탐지 일치만으로 접근권이나 작업 결과가 바뀌지 않는다.
- PID 재사용, 프로세스 생성 직후 첫 접근, 생성 실패·종료 정리, 정책 갱신 중 동시 콜백을 VM에서 검증한다.

## 9. Duplicate·WFP·IOMMU 확장 검토

A→B는 **정책이 설명하는 관계**이지, 모든 기능이 같은 종류의 콜백을 제공한다는 뜻은 아니다. 어댑터마다 A·B의 정체성, 추가 참여자, 정책 평가 시점, 실제 집행 가능 효과를 선언해야 한다.

### Ob 핸들 복제

`OB_PRE_DUPLICATE_HANDLE_INFORMATION`에는 원본 핸들 소유자(`SourceProcess`), 복제본 수신자(`TargetProcess`), 원래 요청 권한과 현재 조정 가능한 권한이 따로 있다. `OB_PRE_OPERATION_INFORMATION.Object`는 복제되는 핸들이 가리키는 프로세스 또는 스레드다. 따라서 **수신자 A → 대상 B**만 저장하면 복제를 지시한 호출자와 원본 소유자 조건을 잃는다. 현재 코드도 정책 판단에서는 수신자를 A로 사용하지만, 알림 경로에는 원본 소유자를 따로 기록한다. [Microsoft의 복제 정보](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/ns-wdm-_ob_pre_duplicate_handle_information), [사전 콜백 정보](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/ns-wdm-_ob_pre_operation_information).

- `FAccessRequest`에 `Initiator`, `SourceOwner`, `Recipient`, `TargetObject`, `OriginalDesiredAccess`, `DesiredAccess`를 구별해 담는다. 정책 선택은 A→B를 기본으로 하되 필요하면 이 추가 참여자 조건을 본다.
- `A == B`만으로 자기 자신 예외를 적용하지 않는다. 복제 호출자·원본 소유자가 제3자일 수 있기 때문이다.
- 이 Ob 사전 콜백의 권한 집행 효과는 **요청 접근권 감소**다. 전체 핸들 복제 거부나 이미 존재하는 핸들의 권한 회수로 표현하지 않는다. 현재 코드가 건너뛰는 `KernelHandle`도 집행 범위에서 제외해 보고한다. [Microsoft의 수정 가능 권한 설명](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/ns-wdm-_ob_pre_duplicate_handle_information).
- 현재 핸들 생성에서 `PsGetCurrentProcess()`를 A로 삼는 코드는 현재 스레드의 소유 프로세스와 부착된 프로세스 문맥이 다를 수 있는지 검토해야 한다. 정책이 요구하는 주체를 선택하고 둘을 감사 정보에서 구별한다. [Microsoft의 프로세스 ID 구분](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-psgetcurrentprocessid).

### WFP 네트워크 분류

ALE의 연결·수신 허가·수신 대기 단계에서는 로컬 애플리케이션/사용자 정체성과 주소·포트·프로토콜을 사용할 수 있다. 첫 구현에서 A는 **로컬 엔드포인트 소유 주체**로 정한다. B는 `connect`에서는 원격 엔드포인트, `listen`에서는 로컬 바인딩/포트, `accept`에서는 원격 피어와 필요한 로컬 엔드포인트 정보다. 작업, IP 버전, 방향, 이용 가능한 네트워크 compartment와 분류 단계를 함께 보존한다. 원격 IP만 보고 인증된 원격 주체라고 간주하지 않는다. [Microsoft ALE 설명](https://learn.microsoft.com/en-us/windows/win32/fwp/application-layer-enforcement--ale-), [ALE connect 필드](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/fwpsk/ne-fwpsk-fwps_fields_ale_auth_connect_v4_).

- 프로세스 ID·경로 등 WFP metadata는 존재 플래그를 확인한 뒤 사용한다. PID 단독으로 Argus 프로세스 인스턴스와 연결하지 않는다. 연결할 수 없으면 `Unavailable`로 취급하고, 정책이 요구하는 필드가 없는 레이어를 강제 지원으로 광고하지 않는다. [Microsoft metadata 계약](https://learn.microsoft.com/en-us/windows/win32/api/fwpsu/ns-fwpsu-fwps_incoming_metadata_values0).
- 프록시/리다이렉션에서는 관찰된 앱·목적지와 원래 앱·목적지가 다를 수 있다. 정책이 어느 쪽을 고르는지 명시하고, 원래 값이 해당 레이어에서 제공될 때만 사용한다. 원격 피어를 A로 삼는 정책은 IP 주소만으로 인증된 주체라고 주장할 수 없다. [Microsoft ALE 원래 앱 필드](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/fwpsk/ne-fwpsk-fwps_fields_ale_auth_connect_v4_), [원래 목적지 metadata](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/metadata-field-identifiers).
- 초기 허가와 **재허가**를 구별한다. 재허가에서는 일부 필드가 비어 있을 수 있고, 표시된 패킷 방향이 연결 방향과 다를 수 있다. 기존 flow의 즉시 차단을 약속하려면 필터 갱신과 재허가·flow 정리 경로를 별도로 구현·검증한다. [Microsoft ALE 재허가 설명](https://learn.microsoft.com/en-us/windows/win32/fwp/ale-re-authorization).
- Manager의 `Deny`는 WFP 어댑터가 해당 분류 지점에서 `Block`으로 바꿀 수 있을 때만 집행 가능하다. 실제 최종 결과에는 WFP의 다른 필터와 action rights에 따른 중재도 관여한다. [Microsoft 필터 중재](https://learn.microsoft.com/en-us/windows/win32/fwp/filter-arbitration).

### IOMMU·DMA

개념상 관계는 **DMA 장치 A → 매핑된 메모리 범위 B**가 될 수 있다. 그러나 이는 프로세스 A→파일 B와 식별 체계와 평가 시점이 다르다. Windows의 DMA remapping은 OS·펌웨어·해당 장치 드라이버와 IOMMU의 협력으로 작동하며, 이 프로젝트에는 각 DMA 트랜잭션을 `FAccessRequest`로 보내는 일반 콜백이 없다. [Microsoft Kernel DMA Protection](https://learn.microsoft.com/en-us/windows/security/information-protection/kernel-dma-protection-for-thunderbolt), [드라이버 DMA remapping 계약](https://learn.microsoft.com/en-us/windows-hardware/drivers/pci/enabling-dma-remapping-for-device-drivers).

- IOMMU용 주체는 PID가 아니라 장치 인스턴스·DMA 도메인 등 플랫폼이 보장하는 식별자가 필요하다. B도 프로세스 객체가 아니라 DMA 주소/매핑 범위다. 게임 프로세스의 가상 주소를 곧바로 장치가 접근하는 물리 메모리 범위로 해석하지 않는다. [Microsoft DMA 주소 공간 설명](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/map-registers).
- IOMMU 정책은 장치 시작·DMA 매핑 같은 **제어 시점**에 적용할 수 있는 어댑터와 권한을 확인한 뒤 별도 capability로 추가한다. 현재 Argus의 `EvaluateAccess`를 모든 DMA 동작에서 호출할 수 있다거나, 임의 장치의 DMA를 차단할 수 있다고 표시하지 않는다. 플랫폼 상태 조회와 실제 장치별 집행을 구분한다.

따라서 Manager의 공통 부분은 `정체성·정책 선택·Rule 평가·결정 근거`다. 각 도메인은 `관찰 지점, 정체성 신뢰도, 집행 가능한 효과, 기존 접근에 대한 효력`을 capability로 보고한다. 이를 확인할 수 없는 도메인의 `Enforce` 정책은 Commit에서 거부한다.

추가 VM 검증 항목은 `복제 호출자 ≠ 원본 소유자 ≠ 수신자`, `수신자 == 대상이지만 호출자는 제3자`, WFP 초기 허가·재허가와 누락 metadata, 프록시된 연결, 기존 flow의 정책 변경 효력, IOMMU capability가 없는 환경의 강제 정책 거부다.

## 10. 콜백 종류·타입별 데이터·결과 보관

`ESecurityEventType` 같은 enum은 **관찰한 사건의 태그**로 유용하다. 그러나 태그 하나만 받아 `void*` 콜백 데이터를 해석하는 API는 피한다. 정책 집행은 별도 작업(`EAccessOperation`)과 단계(`Pre / Post / Notify`)를 사용하고, Sigma wire의 기존 `EEventType` 값과도 분리한다. wire 또는 영속 기록에 새 enum을 넣을 때는 명시적 숫자 값과 버전을 고정한다.

| 제안된 이름 | 권장 의미 |
| --- | --- |
| `ProcessCreate` | 생성 요청 사전 판단. 생성 알림의 관찰 결과와 구별한다. |
| `ProcessClose` | 실제 프로세스 종료를 뜻한다면 `ProcessExit`로 명명한다. |
| `ImageLoaded` | `ImageLoad` 관찰 이벤트. 접근 정책 집행 가능 여부는 별도 capability다. |
| `FileCreate` | `IRP_MJ_CREATE`라면 기존 파일을 **여는 요청도 포함**하므로 `FileOpen` 또는 `FileCreateOrOpen`으로 명명한다. [Microsoft IRP_MJ_CREATE](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/irp-mj-create). |
| `FileClose` | `FileCleanup`과 `FileClose`를 구별한다. 둘은 상태 정리·감사 이벤트이며 거부할 접근 작업으로 등록하지 않는다. `IRP_MJ_CLOSE`는 닫은 프로세스 문맥에서 호출된다는 보장도 없다. [Microsoft Minifilter 제한](https://learn.microsoft.com/en-us/windows-hardware/drivers/ifs/filtering-i-o-operations-in-a-minifilter-driver), [IRP_MJ_CLOSE](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/irp-mj-close). |
| `FileRead` / `FileWrite` | 개별 I/O 작업. 현재 콜백은 등록되어 있지만 통과만 하므로 관찰과 집행 지원 상태를 따로 표시한다. |

각 어댑터는 `FProcessCreateRequest`, `FHandleDuplicateRequest`, `FFileOpenRequest`, `FFileIoRequest`, `FWfpConnectRequest`처럼 **타입이 정해진 보기**를 만든다. 그 안에 A, B, 작업, 단계, 추가 참여자와 해당 작업의 필드를 담는다. Manager의 공개 진입점은 타입별 overload 또는 태그가 검증된 variant를 받을 수 있고, 내부에서 공통 A→B 정책 선택으로 정규화한다. 커널 콜백의 원본 포인터와 빌린 문자열은 평가가 끝날 때까지만 유효하며, 큐에 넣는 기록에는 필요한 값만 복사한다. 일부 콜백은 사후 완료 통지를 제공하지 않으므로 `Post`가 항상 온다고 가정하지 않는다. [Microsoft 사전 콜백 계약](https://learn.microsoft.com/en-us/windows-hardware/drivers/ifs/writing-preoperation-callback-routines), [사전 완료 시 사후 콜백 동작](https://learn.microsoft.com/en-us/windows-hardware/drivers/ifs/completing-an-i-o-operation-in-a-preoperation-callback-routine).

정책 결과는 세 종류로 나눠 보관한다.

1. **즉시 결정:** `FAccessDecision { effect, rights_to_remove, policy_generation, matched_policy_ids, matched_rule_ids, reason }`. 콜백 스택에서 집행하고 장기 상태로 남기지 않는다. 다중 정책·Rule 일치를 표현해야 한다. `NoPolicy`, `Unavailable`, `Matched`는 효과와 별도 평가 상태다.
2. **감사 기록:** 결정 이후 `FPolicyDecisionRecord`를 크기 제한이 있는 큐에 복사한다. 작업 ID, 사건 종류·단계, A/B 안정 식별자, 선택적 호출자·원본·수신자, 요청 권한, 제거 권한, 정책·Rule ID와 세대, 결정 이유를 담는다. 사후 결과가 있으면 실제 `NTSTATUS`·허가 권한을 같은 작업 ID에 연결한다. **정책이 허용했다**와 **운영체제가 성공시켰다**는 다른 필드다. 사전 차단으로 사후 콜백이 오지 않는 경우 사전 기록을 완료 기록으로 만든다. 큐가 가득 차면 유실 수를 기록하고 오래된 콜백 포인터는 보관하지 않는다.
3. **지속 정보:** 게시된 불변 접근 정책 스냅샷과 프로세스 인스턴스 식별 정보만 별도 저장한다. 매 접근의 결과나 정책 적용 상태를 프로세스 식별 정보에 덮어쓰지 않는다. 특정 인스턴스에만 적용하는 정책이 필요하면 별도 정책 연결 저장소에서 `(PID, CreatedAt)`으로 관리하고 종료 때 제거한다. Sigma 일치만으로 접근 정책을 변경하지 않는다.

현재 객체 핸들 알림 구조에는 원래/조정된 권한, 사후 `GrantedAccess`와 `ReturnStatus`가 이미 분리되어 있다. 반면 프로세스 생성 알림의 `PolicyRole`·`PolicyStatus` 두 필드만으로는 다중 규칙 ID, 정책 세대, `Unavailable` 사유를 기록할 수 없다. 공통 기록 형식으로 이관할 때 이 정보를 추가한다. 기록의 `generation + index`만으로 ID를 표현한다면, Agent가 소비할 때까지 해당 세대의 ID 카탈로그가 살아 있어야 한다. 그렇지 않으면 안정적인 ID를 기록에 복사한다.

## 11. 프로세스 정보와 이종 로그 저장 설계

타입은 `Kernel/Private/Security/새 폴더/SecurityStorageTypes.h`에 둔다. 이 헤더는 **메모리 내 계약**이다. 구조체 전체를 IOCTL 바이트로 복사하거나 디스크에 그대로 쓰는 wire 포맷이 아니다. `FSecurityManager`는 `FSecurityProcessRegistry`와 `FSecurityLogContainer`를 직접 소유한다. 전자는 보호 대상으로 선택된 프로세스의 `FSecurityProcess` 식별 정보만, 후자는 감사·탐지 기록을 함께 담는 큐 하나를 관리한다. `ProcessLifecycle` 큐는 두지 않는다. 접근 정책 정의와 프로세스 인스턴스별 정책 연결은 별도 저장소의 책임이지만 아직 구현되지 않았다. 현재 Manager의 선택된 인스턴스 등록 API는 드라이버 콜백·Agent IOCTL에 연결되지 않았다.

### 저장소와 수명

| 저장 대상 | 소유자 | 키·수명 | 용도 |
| --- | --- | --- | --- |
| 불변 정책 스냅샷 | `FSecurityManager`의 정책 저장소 | 정책 세대별; 사용 중인 평가가 끝날 때까지 참조 유지 | A→B 선택과 Rules 평가. 기록이 인덱스를 쓰면 Agent가 ID 카탈로그를 수신할 때까지 보존 |
| 선택된 프로세스 인스턴스 | `FSecurityManager::ProcessRegistry` | `(PID, 생성 시각)`으로 등록·조회·종료 시 제거; 객체 참조는 보유하지 않음 | 보호 대상의 프로세스 정체성 조회 |
| 감사·탐지 레코드 | `FSecurityManager::LogContainer`의 공통 큐 → 향후 Agent | 소비하거나 유실될 때까지 커널에 임시 보관 | 사건 이력, 결정 근거, 운영체제 완료 결과, 장애 진단 |

커널 로그 큐는 영속 저장소가 아니다. 현재 `FSecurityLogContainer`는 `AccessDecision`과 `SigmaDetection`을 함께 담는 비페이징 큐 하나에 256개 슬롯을 미리 할당한다. 각 기록의 `Type`이 결과 종류를, `EventType`이 사건을 구분한다. 일반 사건 관찰은 기존 `FDriverContext`의 알림 큐가 담당하므로 Manager에 중복된 `Observation` 큐를 두지 않는다. 생산자·소비자는 spin lock으로 직렬화하며, 큐가 가득 차면 새 기록을 거부하고 공통 `Dropped`를 올린다. `GetQueue()`가 큐 참조를 반환하고 `TryPop`은 향후 Agent 전송자가 사용할 소비 API다. Agent가 기록을 받아 스키마 검증, 보관 기간·회전·검색을 맡는 경로는 아직 연결되지 않았다. 기존 Agent의 `%ProgramData%\Argus\Agent.log`는 **기존 알림 큐의 기록 파일**이며 새 Manager 큐의 내용이 자동으로 기록되지는 않는다. 정책 집행과 프로세스 인스턴스 정리는 로그 발행 성공에 의존하지 않는다.

### 프로세스 레지스트리

`FSecurityProcessRegistry`는 선택된 `FSecurityProcess`를 `FSecurityProcessInstanceKey { PID, CreatedAt }`로 등록·조회·삭제하며 `PEPROCESS`를 보관하지 않는다. 등록할 때 두 식별 값이 모두 유효해야 한다. Agent가 나중에 등록을 요청할 때는 PID만 신뢰하지 않고 두 값을 받아 현재 조회한 프로세스의 생성 시각과 비교한다. `PsLookupProcessByProcessId`가 반환한 임시 참조는 등록 성공 여부와 무관하게 해제한다. 생성 요청자를 인스턴스로 확인할 수 없으면 임의의 생성 시각을 채우지 않고 `IdentityUnavailable`을 표시한다. `FSecurityLogContainer`가 보유한 드라이버 시작 세션 ID는 전송 단계에서 재시작 전후 기록을 구분하는 데 사용한다.

- **저장하는 식별 정보:** 프로세스 인스턴스 키와 생성 요청자 키만 보관한다. 부모, 생성 스레드 ID, 이미지 경로, 명령줄, 프로세스 객체 참조는 현재 인스턴스 구조체에 저장하지 않는다. 이 필드가 정책 selector에 필요하면 콜백 시점의 보기에서 평가하거나, 별도 소유·검증된 정체성 저장소를 설계해야 한다. `PS_CREATE_NOTIFY_INFO`의 빌린 문자열을 그대로 보관하지 않는다. [Microsoft 프로세스 생성 콜백 계약](https://learn.microsoft.com/en-us/previous-versions/ff542860%28v%3Dvs.85%29).
- **정책과의 관계:** 접근 정책 정의는 불변 정책 스냅샷에 두고, A/B 인스턴스 식별 정보를 사용해 각 콜백에서 현재 세대의 selector와 Rules를 평가한다. 특정 인스턴스에만 적용하는 정책 연결이 필요하면 별도 저장소에서 관리하고 종료 시 제거한다. 프로세스 식별 구조체에는 역할 비트·격리 상태·정책 세대·마지막 접근 결정을 저장하지 않는다.
- **생성과 종료:** 생성 직후 보호가 필요한 프로세스만 생성 사전 판단이 허용된 뒤 등록한다. 나중에 보호 대상으로 지정된 프로세스는 Agent의 정확한 인스턴스 키로 조회·검증하고 등록한다. 생성 실패 시 등록을 되돌리고, 종료 콜백에서는 해당 키가 등록되어 있으면 제거한다. 레지스트리에 없는 프로세스의 생성·종료 정보는 Manager의 `ProcessLifecycle` 큐에 적재하지 않는다. 기존 Agent 알림 큐는 별개다.
- **보안성:** 오래된 PID만으로 새 프로세스에 정책을 연결하지 않는다. 정책 갱신 시 새 정책 스냅샷을 게시하고, 이미 실행 중인 프로세스에는 다음 평가부터 현재 정책을 적용할지 별도 재선택 시점을 둘지 명시한다.
- **저장 실패:** 강제 정책에 필요한 프로세스 식별 정보를 등록하지 못하면 `AllocationFailed/Unavailable`을 콜백에 반환하고, 그 정책에서 정한 가용성 동작을 적용한다. 감사 큐 실패와 필수 인스턴스 등록 실패는 서로 다른 장애다.

### 로그 레코드 계약

`FSecurityLogRecord`의 `LogType`은 `AccessDecision`과 `SigmaDetection` 중 활성 결과 본문을, `EventType`은 활성 사건 본문을 가리킨다. 사건 본문은 Process·Thread·Image·Handle·File 구조체의 union이며, `SetEvent`가 사건 종류와 전달된 본문 타입의 조합을 검사한다. 경로는 최대 128 `WCHAR`를 소유하고 바이트 길이를 별도로 기록한다. 발행자가 제공하는 `FSecurityLogContext`에는 `OperationId`, 정책 세대, 행위자 프로세스 키, 가용성·절단 플래그를 둔다. `FQueuedSecurityLog`는 이 문맥과 레코드에 발행 시각·순번을 붙인다. 드라이버 시작마다 새로 발급하는 `BootSessionId`는 `FSecurityLogContainer`가 보유한다. `SchemaVersion`, `RecordBytes` 같은 전송 형식 값은 Agent 전송 serializer에서 정하며 현재 커널 로그 레코드에 저장하지 않는다. 구조체 전체를 wire로 복사하지 않고 필드별로 직렬화한다. 원본 `void*`를 큐에 넣지 않는다.

| 종류 | 생성 시점 | 종류별 주요 필드 |
| --- | --- | --- |
| `AccessDecision` | 사전 판단과 선택적인 사후 완료 | 공통 사건 본문과 효과, 사유, 일치한 Rule 수, 완료 여부·실제 `NTSTATUS`·최종 허가 권한 |
| `SigmaDetection` | Sigma 규칙 일치 | 공통 사건 본문과 일치/필드 부족 규칙 수. Rule 참조의 소유 저장은 아직 미구현 |

정책 commit 결과의 별도 `PolicyLifecycleLog`는 commit 경로가 구현될 때 도입한다. `GetLogQueue()`가 반환하는 큐에서 `GetCapacity()`, `GetPendingCount()`, `GetDroppedCount()`, `GetLastSequence()`로 각 값을 개별 조회한다. `ESecurityLogKind`의 값 1·3·5~8은 재사용하지 않고 예약한다. `FSecurityProcess`에는 선택된 인스턴스의 식별 정보만 저장하며 `ProcessLifecycle` 및 상태 변경 전용 감사 로그는 발행하지 않는다.

파일·레지스트리·네트워크의 B는 프로세스 키로 표현할 수 없다. `AccessDecision`의 대상 종류에 맞는 **별도 길이 제한 확장 필드**를 둔다: 파일은 검증된 경로/파일 ID와 이름 가용성, 레지스트리는 키 경로·값 이름·작업, WFP는 주소군·방향·로컬/원격 endpoint·flow ID·재허가 여부. 장치/DMA는 장치 인스턴스·매핑 도메인·범위와 실제 집행 capability가 생긴 후 새 종류를 추가한다. 경로나 이름을 찾지 못한 사건에는 빈 문자열이 아니라 `FieldUnavailable`을 명시한다. 민감한 명령줄·경로의 보관 범위는 Agent 설정으로 제한한다.

현재 사건 본문은 프로세스·이미지·파일 경로를 길이 제한이 있는 배열에 보관할 수 있지만, 경로를 콜백에서 안전하게 복사하는 발행 경로는 아직 없다. `FSecurityAccessDecisionLog`는 실제 Rule 참조를 저장하지 않으므로 `TotalMatchedRules`만 보유한다. 어느 정책·Rule이 적용됐는지 식별하려면 추후 크기 제한이 있는 소유 버퍼에 참조를 복사하고, `(PolicyGeneration, PolicyIndex, RuleIndex)`에 대응하는 Agent의 정책 ID 카탈로그를 보존하거나 안정적인 정책·Rule ID를 로그에 포함해야 한다. 전송 형식의 `RecordBytes`는 실제 직렬화 길이이며 구조체 `sizeof`가 아니다. 문자열을 발행할 때는 인코딩과 바이트 길이, 절단 여부를 명시하고 enqueue 전에 내용의 소유권을 확보한다.

### 생성·상관관계·유실

```text
콜백 데이터 → 타입별 adapter → A→B 정책/Rules 평가 → 즉시 집행
              ├→ 보호 대상으로 선택된 프로세스만 등록/종료 시 제거
              ├→ 발행 문맥 + Type·EventType·union 본문을 복사 → 공통 bounded 큐
              └→ Sigma 이벤트 보기 → 별도 탐지 레코드
bounded 큐 → Agent 전송 serializer에서 wire 헤더 구성·검증 → Agent drain/ACK → 디스크 또는 DB
```

사전 콜백에서 `OperationId`를 발급하고, 사후 콜백이 가능한 도메인에서는 해당 callback context로 같은 ID와 사전 판단 필드를 전달한다. 사전 기록은 `bHasCompletion=false`로 발행하고, 사후 콜백이 실제로 오면 같은 `FSecurityAccessDecisionLog` 타입의 두 번째 기록을 `bHasCompletion=true`와 실제 `CompletionStatus`·`GrantedAccess`로 발행한다. 두 기록은 `Phase`와 `OperationId`로 구분·연결한다. 사후 통지가 없다면 사전 기록만 남는다. Sigma 탐지는 같은 프로세스 키·작업 ID를 연결할 수 있지만 단독으로 상태 전이나 차단을 뜻하지 않는다.

큐는 사건 생산자의 IRQL에 맞는 메모리·잠금으로 구현한다. Manager의 공통 큐는 nonpaged 고정 슬롯을 쓰며 `TKrnlContainerLock<EContainerLockType::Spinlock>`으로 여러 생산자와 소비자를 직렬화한다. 내부 `TSpscCircularQueue`에는 `LockType` 템플릿 인자가 없으므로 큐 래퍼에서 잠금을 적용한다. 현재 프로세스/Ob 알림 큐는 paged `TSpscCircularQueue`와 push lock을 사용하므로 새 큐와 수명·IRQL 범위가 다르다. `FSecurityLogRecord`의 두 union은 고정 크기 필드만 저장하며, `SetEvent`는 본문 타입과 `EventType`의 조합을, `TryPublish`는 `LogType`·`EventType`과 이름 길이를 검증한다. 현재 `SigmaDetection`의 `RecordedRuleRefs`가 0보다 큰 기록은 실제 참조가 누락되지 않도록 거부한다. Rule 참조를 위한 소유 저장과 Agent serializer는 아직 구현되지 않았다. 프로세스 레지스트리는 paged 배열과 push lock 기반 `TKrnlContainerLock<EContainerLockType::Wait>`를 사용하므로 PASSIVE/APC 경로 전용이다. Agent의 PID 조회도 APC_LEVEL 이하에서만 수행한다. [Microsoft PID 조회 계약](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntifs/nf-ntifs-pslookupprocessbyprocessid).

현재 공통 큐 포화 시 새 기록을 거부하고 누적 `Dropped`를 올린다. 차단 결정용 예약 용량과 종류별 유실 수는 향후 확장 항목이다. 정책 집행은 큐 상태와 독립적으로 끝난다. Agent 전송을 추가할 때 `(BootSessionId, Sequence)`로 중복을 제거하고 유실 구간을 표시한다. ACK 전 재전송을 하려면 커널 큐가 미확인 레코드를 보유하는 별도 프로토콜이 필요하며, 현재 `TryPop` API만으로 무손실 전달을 주장하지 않는다.

### 현재 코드에서 옮길 순서와 검증

1. `ProcessNotifyInfo`의 `(PID, CreatedAt)` 키를 생성·종료 모두에 넣고, 종료 시 PID만으로 큐의 생성 레코드를 찾는 코드를 교체한다. 현재 `OnProcessExitNotify`는 PID만 비교하고 단독 종료 알림에는 생성 시각을 채우지 않는다.
2. `FSecurityManager`가 소유한 `FSecurityProcessRules`는 실제 요청 A → B에서 `A → Any`와 `Any → B` 두 범위를 함께 조회한다. 현재 인스턴스 키는 참조된 프로세스 객체다. 공통 인스턴스 키와 접근 정책 스냅샷을 사용하는 구조로의 이관은 후속 단계다.
3. 기존 종류별 알림을 새 헤더·종류별 serializer로 변환한다. 기존 프로세스 알림의 `PolicyRole/PolicyStatus`, Ob 알림의 `ReturnStatus/GrantedAccess`를 매핑하고 새 ID·세대·유실 카운터를 추가한다. 새 프로토콜은 별도 버전으로 도입한다.
4. VM에서 PID 재사용, 생성 실패, 생성 직후 접근, 정책 갱신 중 평가 경합, Agent 미접속/재접속, 큐 포화, 사후 콜백 누락, 중복 전송, 장문 문자열, 규칙 참조 절단을 검증한다. 이전 세대 규칙 카탈로그가 소비 전 해제되지 않는지도 확인한다.
