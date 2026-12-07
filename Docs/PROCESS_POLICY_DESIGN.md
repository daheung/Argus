# Process 중심 정책 등록 설계

상태: 설계안. 이 문서는 아직 구현이나 검증 완료를 뜻하지 않는다.

`SECURITY_MANAGER_DESIGN.md`는 이 문서의 프로세스 정책을 A(보안 주체)→B(다른 주체 또는 자원) 관계로 일반화한다. 콜백에서는 먼저 A→B에 적용할 정책을 선택하고, 그다음 선택된 정책의 `access_rules`를 평가한다. 아래 `ProcessPolicy` 형식은 이 관계 정책으로 컴파일할 수 있는 입력 형식으로 본다.

## 1. 현재 구조와 해결할 문제

- Sigma v1은 **한 이벤트 레코드**의 필드를 비교하는 탐지 규칙이다. `IoctlCodeRegisterRule`(0x830)은 규칙 ID, 이벤트 종류, 조건식만 전달하며 역할, 차단 동작, 프로세스 인스턴스 범위는 표현하지 않는다. Agent의 파싱·직렬화는 있으나 커널 IOCTL 수신기는 아직 없다.
- 내장 탐지 규칙은 `FBuiltInDetectionRules`가 제공한다. 현재 프로세스 생성 콜백은 첫 일치 규칙을 찾아 정책 상태를 `AccessBlocked`로 설정한다. 아래 설계는 접근 효과를 별도 접근 규칙에서 정의한다. 규칙 공급 방식과 인스턴스 등록의 구분은 [프로젝트 용어](../README.md#정책과-규칙-용어)를 따른다.
- Protected 대상은 Agent가 생성 알림을 폴링한 후 `maruexe.local.exe`라는 **기본 파일명**으로 골라 PID와 생성 시각을 등록한다. 생성과 등록 사이의 접근은 보호되지 않고, 알림 유실·Agent 중단에도 취약하다.
- `FSecurityProcessRules`는 등록된 프로세스 P마다 `P → Any`와 `Any → P` 범위를 독립적으로 보관한다. 두 범위를 동시에 등록할 수 있고, 작업 플래그가 0이어도 해당 범위의 등록은 유효하다. 일부 기존 알림 타입은 단일 `EPolicyRole`만 담는다.
- 프로세스 생성 콜백은 현재 생성 **주체의** Isolation 플래그로 자식 생성을 막는다. 이는 **새 자식에게** Isolation 역할을 부여하는 작업과 별개다.

목표는 정책 작성자가 `어떤 프로세스가, 어떤 자원에, 어떤 작업을 할 때, 무엇을 차단할지` 등록하게 하고, 기존 Sigma의 단일 이벤트 탐지 의미·ID·프로토콜을 유지하는 것이다.

## 2. 규칙의 소유권과 경계

### Windows 보호 프로세스(PP) 처리 제안

2026-12-07 설계 메모. 핸들 접근을 요청한 프로세스가 `PsGetProcessProtection` 조회 결과 PP(Protected Process)이면, Argus 정책 평가를 건너뛰고 요청을 Windows의 기본 접근 검사로 넘기는 방안을 검토한다. PPL(Protected Process Light)의 처리 범위는 별도로 결정한다.

| 구분 | Sigma DetectionRule | Argus ProcessPolicy + ResourceAccessRule |
| --- | --- | --- |
| 질문 | 이 이벤트가 탐지 조건과 일치하는가? | 어느 프로세스가 어떤 자원에 어떤 작업을 할 수 없는가? |
| 입력 | 이벤트 종류와 해당 이벤트의 필드 | 프로세스 인스턴스, 자원 종류·정체성, 요청 작업 |
| 결과 | `Match/NoMatch/Unavailable`, 탐지 기록 | `Allow/Deny/RemoveRights/Audit`, 근거 규칙 ID |
| 등록 | 기존 Sigma YAML 및 0x830 프로토콜 | 별도 Argus 정책 파일 및 새 버전드 등록 프로토콜 |
| ID 영역 | `sigma:<원본 ID>` | `process:<정책 ID>` |

공통으로 사용할 수 있는 것은 **타입 있는 조건 평가기**뿐이다. Sigma의 Boolean 탐지 결과는 권한을 바꾸지 않는다. Sigma 문서의 `action`이나 사용자 정의 필드를 묵시적으로 차단 지시로 읽지 않는다. ProcessPolicy가 Sigma ID를 인용해 동작을 얻는 경로도 v1에서는 제공하지 않는다. 탐지와 접근 결정 로그는 안정적인 프로세스 인스턴스 키로 연계한다.

## 3. ProcessPolicy 데이터 모델

```
ProcessPolicy {
  id, revision, enabled,
  selector: { image_identity, optional_creator, optional_command_line },
  roles: [Protected|Isolated],
  access_rules: [ResourceAccessRule],
  mode: Audit|Enforce
}
ResourceAccessRule {
  id,
  subject: self|other|any,
  resource: { type, selector },
  operations: [...],
  effect: deny|remove_rights|audit,
  on_unavailable: deny|audit
}
ProcessInstance {
  process_object, pid, create_time,
  roles, matching_policy_ids, policy_generation
}
```

- `selector`는 생성 **대상**을 평가한다. `creator` 조건은 `CreatingThreadId.UniqueProcess`의 주체를 뜻하며 `ParentProcessId`와 혼용하지 않는다. 부모로부터 역할을 자동 상속하지 않는다. 자식 격리가 필요하면 별도의 명시적 `inherit_isolation_to_child` 옵션을 추가하고, 자식에 부여할 플래그를 따로 검증한다.
- 보호 대상 식별의 최소 조건은 정규화된 **전체 실행 파일 경로**와 설치 위치다. 기본 파일명만으로 Protected 역할을 부여하지 않는다. `FileOpenNameAvailable`이 거짓이거나 필수 경로가 없으면 해당 selector는 `Unavailable`로 처리한다. 경로만으로 파일 신뢰성을 보증하지 않으므로, 서명/해시/파일 정체성 검증이 필요하다면 Agent가 정책 게시 전에 검증하고 커널에서 사용 가능한 안정적인 파일 정체성으로 고정하는 확장 단계가 필요하다. 명령줄만으로 Protected를 부여하지 않는다.
- `roles`는 설명과 기존 정책 이관을 위한 비트 집합이다. **실제 집행은 `access_rules`가 정의한다.** Protected는 대상이 `self`인 타인의 접근 규칙, Isolated는 주체가 `self`인 외부 자원 접근 규칙으로 표현한다. Agent 역할은 별도 인증 상태이며 ProcessPolicy로 부여할 수 없다.
- `subject=self`는 이 정책이 적용된 프로세스가 요청자임을, `resource.selector.target=self`는 그 프로세스가 접근 대상임을 뜻한다. 이 둘을 구별해야 Protected와 Isolation을 동시에 적용할 수 있다. `other`는 자기 자신을 제외하며, Agent 자체 보호 같은 시스템 규칙은 일반 정책보다 앞서 고정 적용한다.
- 기존 Isolation/Protection 플래그는 동작 규칙의 **간편 표기**로만 유지하고 등록 시 표준 `ResourceAccessRule`로 변환한다. 새 정책에서 플래그와 동일 동작 규칙을 함께 쓰면 중복 집행하지 않는다. 장기적으로 플래그 자체를 정책의 권위 있는 저장 형태로 쓰지 않는다.
- 여러 정책이 한 인스턴스에 일치하면 역할은 OR로 기록한다. 실제 접근 결정은 해당 이벤트에 일치한 모든 자원 규칙의 결과를 합성한다. 자기 자신에 대한 예외와 시스템 보호 규칙은 명시적으로 정의한다.
- `Audit`는 결정과 근거만 기록하고 권한을 바꾸지 않는다. `Enforce`는 같은 조건 평가 결과에 동작을 적용한다. 탐지용 Sigma의 수준·상태는 이 모드를 변경하지 않는다.
- 인스턴스 저장소의 `roles`는 **실제로 집행하는 정책 소속**만 담는다. Audit 규칙의 가상 역할과 결정은 별도 감사 결과에 기록한다.

### 자원 접근 규칙

한 번 선택된 프로세스 인스턴스에 여러 자원 규칙을 붙인다. 모든 요청은 `요청자(subject) → 자원(resource) → 작업(operation) → 효과(effect)`로 평가한다. 대상 자원이 프로세스인 경우 요청자와 대상 **각각의** 정책 소속을 본다. `resource: any`는 해당 종류의 모든 자원을 뜻하고, 경로·주소·대상 프로세스 조건을 쓰면 특정 자원으로 좁힌다.

자원 규칙의 고유 키는 `process:<정책 ID>/<자원 규칙 ID>`다. 같은 프로세스에 여러 정책이 일치하더라도 규칙 ID가 섞이지 않는다. `file, target:any`는 모든 파일에 대한 **선택한 작업**을 뜻한다. 예를 들어 `open`만 지정했다면 모든 새 파일 열기 요청을 가리키며 이미 열린 파일의 읽기까지 뜻하지 않는다.

| 자원 | 대상 selector와 작업 예 | 집행 지점과 현재 상태 |
| --- | --- | --- |
| 네트워크 | `direction`, 원격 IP/CIDR, 포트, 프로토콜; `connect/listen/accept` | WFP ALE의 연결/수신 허가 단계. 현재 프로젝트에는 WFP 집행 경로가 없어 `enforce` 등록을 거부해야 한다. DNS 이름은 이 단계의 IP selector와 동일하지 않다. |
| 파일 | 볼륨과 정규화된 경로/하위 트리, 필요 시 파일 정체성; `open/read/write/delete/rename` | Minifilter 사전 콜백. 현재 `PreCreate`의 정책 결정은 통과만 반환하며 다른 작업도 집행 범위를 확인해야 한다. `open` 차단만으로 이미 열린 핸들의 사용까지 막았다고 보고하지 않는다. |
| 타 프로세스·스레드 | `target=self/other/profile:<id>`와 요청 접근권; 핸들 생성·복제 | Ob 사전 콜백에서 허용 가능한 접근권 **제거**. 전체 핸들 생성 거부와 동등하지 않으므로 `deny`를 지원한다고 광고하지 않는다. |
| 레지스트리 | 전체 키 경로, 값 이름; `set_value/delete_value/create_key/delete_key` | Configuration Manager의 사전 콜백에서 차단. 현재 정책 핸들러는 통과만 반환하고 일부 키 경로는 미확보 상태다. 정확한 대상 이름을 얻는 어댑터를 완성한 작업만 `enforce` 허용한다. |
| 자식 프로세스 | 생성 대상 selector; `create_child` | 프로세스 생성 콜백의 `CreationStatus`로 거부. 기존 Isolation 플래그의 동작을 이 규칙으로 이관한다. |

파일의 `read/write` 금지는 `open` 금지와 다른 계약이다. 기존 핸들, 메모리 매핑, 이름 변경, 재분석 지점, 대체 데이터 스트림, 볼륨 경로를 포함한 우회 범위를 정의·검증해야만 `file_use=all` 같은 표현을 제공한다. 네트워크도 새 연결 차단과 기존 연결 종료는 다르다. 정책 갱신 후 기존 WFP flow의 재허가/종료가 구현되지 않았다면 `network_use=all`을 새 연결에만 적용했다고 명시한다.

정책 파일 예시(Argus 전용 스키마이며 **목표 형식**이다. 아직 모든 `enforce` 동작을 등록할 수 있는 상태는 아니다):

```yaml
version: 1
policies:
  - id: game-client
    revision: 1
    selector:
      image_path: 'C:\Program Files\Hanjamaru\maruexe.local.exe'
      require_exact_file_open_name: true
    roles: [protected]
    mode: enforce
    access_rules:
      - id: protect-handle
        subject: other
        resource: {type: process, target: self}
        operations: [handle_create, handle_duplicate]
        effect: {remove_rights: [terminate, vm_write, vm_operation, create_thread]}
  - id: isolated-tool
    revision: 1
    selector:
      image_path: 'C:\Program Files\Hanjamaru\tools\sandboxed.exe'
      require_exact_file_open_name: true
    roles: [isolated]
    mode: enforce
    access_rules:
      - id: no-network
        subject: self
        resource: {type: network, target: any}
        operations: [connect, listen, accept]
        effect: deny
      - id: no-file-open
        subject: self
        resource: {type: file, path_subtree: 'C:\Users\Public\Documents'}
        operations: [open]
        effect: deny
        on_unavailable: deny
      - id: no-other-process-write
        subject: self
        resource: {type: process, target: other}
        operations: [handle_create, handle_duplicate]
        effect: {remove_rights: [vm_write, vm_operation, create_thread]}
      - id: no-specific-registry-write
        subject: self
        resource: {type: registry, key: '\REGISTRY\MACHINE\SOFTWARE\Hanjamaru', value: 'Config'}
        operations: [set_value, delete_value]
        effect: deny
        on_unavailable: deny
```

`no-network`는 WFP 구현 전까지 `UnsupportedResource`로, `no-specific-registry-write`는 정확한 키 경로·값 이름을 사전 콜백에서 공급할 수 있기 전까지 `UnsupportedField`로 거부한다. 파일 예시는 지정된 경로의 **새 open**만 차단한다. 모든 파일 사용 금지나 모든 타 프로세스 사용 금지라고 해석하지 않는다. 경로 비교, 대소문자, 재분석 지점/하드링크, HKCU의 사용자 SID 매핑은 자원별 정규화 계약으로 고정한다.

동일 요청에 일치한 강제 규칙 중 하나라도 `deny`이면 거부하고, 핸들 권한 제거는 마스크를 OR로 합친다. `audit`는 결정을 기록하지만 권한에 영향을 주지 않는다. 기본값은 `allow`이며 v1에는 `allow` 예외 규칙과 우선순위를 두지 않는다. 따라서 규칙 순서나 Sigma 탐지 결과가 차단 결과를 뒤집지 않는다. 필수 자원 정체성이 런타임에 없으면 이미 확인된 **정책 대상 프로세스에 한해서** 해당 규칙의 `on_unavailable: deny|audit` 계약을 적용한다. 자원 selector에 런타임 조회가 필요하면 이 값을 반드시 명시하게 한다. 등록 시 해당 자원 필드가 애초에 공급 불가능하면 강제 등록 자체를 거부한다.

## 4. 등록과 생성 시점 적용

1. Agent가 Argus 전용 정책 파일을 파싱하고 schema, ID, 프로세스 selector, 자원 종류·selector, 작업, 효과, 리소스 한도를 검증한다. 정책 원본은 Sigma 파일과 별도로 관리한다.
2. 등록된 Agent만 새 `ProcessPolicy` IOCTL 집합에 접근한다. `Begin(generation) → Add(policy) → Commit`으로 **전체 정책 스냅샷**을 준비한다. 커널은 각 규칙을 자신의 메모리로 복사하고 자원 어댑터가 실제로 지원하는 필드/작업/효과만 컴파일한다. `enforce`가 요구하는 WFP·Minifilter·Registry·Ob 기능 중 하나라도 없으면 해당 자원 규칙과 Commit을 거부한다. Audit으로 조용히 낮추지 않는다. 한 건이라도 실패하면 이전 스냅샷이 유지된다. `Abort`와 세션 종료 시 준비 중인 데이터는 폐기한다.
3. Commit은 완성된 불변 스냅샷을 원자적으로 게시한다. 콜백은 게시된 세대의 참조를 잡고 평가한 뒤 반환한다. 이전 세대는 진행 중인 콜백이 끝난 뒤 해제한다. Sigma 등록 저장소와 ID 충돌 검사는 독립적이다. 기존 0x830의 wire 레이아웃·응답 의미는 변경하지 않는다.
4. 프로세스 생성 콜백에서 **기존 생성 주체의** `create_child` 자원 규칙을 먼저 평가한다. 거부되면 생성 대상에 정책 소속을 등록하지 않고 감사 기록을 남긴다. 허용된 생성에서는 `PS_CREATE_NOTIFY_INFO`의 필수 필드를 확인해 새 프로세스 selector를 평가하고, 성공 시 해당 `PEPROCESS`의 인스턴스 상태를 콜백 반환 전에 등록한다. 그 뒤 기존 알림 큐에 결정, 정책 ID/세대와 실패 이유를 기록한다.
5. 각 사전 콜백은 요청자 인스턴스, 대상 자원, 작업을 `FAccessRequest`로 정규화하고 해당 자원 종류의 규칙만 평가한다. Ob 콜백은 요청자 Isolation과 대상 Protected 규칙을 함께 적용한다. 프로세스 종료 시 인스턴스 상태와 참조를 정리한다. PID는 로그/조회 키에 포함하되 단독 식별자로 쓰지 않는다. 다른 드라이버가 생성 이후 거부하는 경우까지 포함해, 실패한 생성에서 인스턴스 참조가 반드시 해제되는지 VM 테스트로 확인하고 필요한 정리 경로를 둔다.

`FAccessRequest`의 공통 필드는 `subject_instance`, `resource_type`, `operation`, `resource_identity`, `requested_rights`, `policy_generation`이다. 네트워크 분류 경로는 PID만 믿지 않고 프로세스 생성·종료와 연동된 인스턴스 매핑을 사용한다. 콜백의 IRQL에 맞지 않는 조회·할당은 등록/준비 단계로 옮긴다. 결정 로그는 `subject`, 선택적으로 `target_process`, 자원 정체성, 작업, 효과, 일치한 규칙 ID, 적용 세대, `Unavailable` 사유를 기록한다.

생성 콜백은 첫 스레드 실행 전에 호출되므로, 필요한 보호 역할을 그 안에서 부여해야 한다. Agent의 알림 폴링 결과로 뒤늦게 보호 대상을 등록하는 경로는 호환/수동 복구 용도로만 남기고 정상 경로에서 제거한다. 커널 내부 인스턴스 키는 `PEPROCESS`, 외부 조회 키는 `PID + 생성 시각`으로 유지해 PID 재사용을 구별한다.

정책이 아직 게시되지 않은 상태에서 시작한 프로세스는 자동으로 보호되었다고 간주하지 않는다. 제품 시작 순서는 `드라이버 준비 → 필수 자원 어댑터 준비 → Agent 정책 Commit 성공 → 게임 실행 허용`으로 두고, 서비스 재시작/정책 갱신 시 이미 실행 중인 프로세스는 별도 재분류 절차에서 **실행 파일 정체성을 재검증한 후** 원자적으로 정책 소속을 갱신한다. 정책 변경의 기본 효력은 새 프로세스부터이며, 기존 인스턴스 변경은 명시적 reconcile 작업으로 수행한다. 이미 열린 핸들·파일·네트워크 flow는 역할 갱신만으로 소급 차단되지 않으므로, 실행 전부터 차단해야 하는 대상은 시작 게이트를 필수로 한다. 필수 정책 게시가 실패하면 게임 실행을 보류하고 오류를 표면화한다. Windows가 clone 프로세스에는 생성 알림을 보내지 않는 제한도 별도 추적·검증 대상으로 둔다.

## 5. 기존 구조 변경 지점

| 위치 | 변경 |
| --- | --- |
| `Core/Public/Policy/PolicyTypes.h` | 단일 `EPolicyRole` 대신 역할 비트, 자원 종류, 작업, 효과, 결정 사유와 정책 세대 정의. 기존 Isolation/Protection 플래그는 자원 규칙으로 이관. 기존 wire enum 값은 호환성 검토 없이 재번호화하지 않음. |
| `Core/Public/DeviceControl/Protocols/` | Sigma와 분리된 ProcessPolicy 스냅샷 프로토콜. 버전, 총 길이, 오프셋, 항목 수, 문자열 인코딩, 한도, 자원별 capability 및 결과 코드를 명시. 새 IOCTL 번호 사용. |
| `Kernel/Private/DriverContext.h` | 불변 정책 스냅샷 저장소와 프로세스 인스턴스 상태 저장소 추가. 현재 두 레지스트리는 공통 인스턴스 상태의 조회 API로 단계적 이관. |
| `Kernel/Private/Callback/ProcessCallback.cpp` | 생성 주체의 `create_child` 규칙 → 생성 대상 selector → 인스턴스 정책 소속 게시 → 알림 순서로 재구성. 실패한 생성에는 소속을 남기지 않음. |
| `Kernel/Private/Callback/ObjectCallback.cpp` | 소유자 Isolation, 대상 Protected, Agent 자체 보호를 독립적으로 평가하고 일치한 `ResourceAccessRule`의 제거 마스크를 합침. 전체 핸들 차단은 지원하지 않는 효과로 분류. |
| `Kernel/Private/Callback/RegistryCallback.cpp` | `RequesterRoles` 비트별 검사로 전환. 키 객체/이름과 값 이름을 사전 콜백에서 확보하는 경로를 추가한 뒤 쓰기 거부를 연결. 그 전에는 강제 규칙 등록 거부. |
| `Kernel/Private/Minifilter/Operation/` | 파일의 요청자 인스턴스와 최종 대상 정체성을 연결하고 지원 작업의 사전 콜백에 자원 결정을 연결. 현재 통과만 반환하는 Create 정책 함수를 교체. |
| `Kernel/Private/Network/` (신규) | WFP ALE callout/filter 수명과 프로세스 인스턴스 매핑을 구현. v4/v6, 연결/수신/수신 대기, 기존 flow 갱신 범위를 명시. 구현 전 네트워크 강제 규칙 거부. |
| `Agent/Private/Main.cpp` | `ProtectedExecutableName` 하드코딩과 알림 후 자동 등록을 정책 파일/스냅샷 등록으로 대체. 서비스 시작 및 갱신 오류를 명확히 노출. |
| `Kernel/Private/Protection/Rule.h`, graph runtime | 조건 평가 코드는 재사용 가능하나 탐지/집행 저장소는 분리. 등록 시 필드 가용성과 IRQL/메모리 한도를 확인. |

현재 Sigma 내장 규칙은 수집·필드 어댑터가 연결되지 않았으므로, 내장 로딩 성공을 집행 가능 상태로 보고하지 않는다. Sigma의 미지원 이벤트/필드는 등록 단계에서 `UnsupportedEventType/UnsupportedField`로 구별한다.

## 6. 실패·갱신·검증 계약

- 필수 프로세스 selector 필드가 없으면 `Unavailable`이다. `Not` 조건으로 뒤집어 일치시키지 않는다. 후보 정책의 인스턴스 게시가 메모리 부족 등으로 실패하면 보호가 필요하다고 확정된 실행을 **거부하고** 사유를 남긴다. 후보를 식별할 수 없으면 무분별한 시스템 전체 차단 대신 미적용을 기록하고, 게임 실행 게이트에서 필수 정책 상태를 확인한다.
- 자원 정체성의 런타임 누락은 subject가 이미 선택된 뒤에만 `on_unavailable`을 적용한다. 지원하지 않는 작업/필드는 등록 오류이며 런타임 누락과 구별한다. 파일·레지스트리 경로를 추측한 부분 문자열 매칭이나, 네트워크 IP 규칙을 호스트명 규칙으로 간주하는 약한 대체는 금지한다.
- 동일한 `process:<id>`의 동일 revision·내용은 멱등 처리한다. 내용이 다른 동일 revision은 충돌로 거부한다. 새 revision은 스냅샷 Commit에서만 교체한다. Sigma ID와 같아도 서로 다른 영역이다.
- 생성·종료·정책 Commit·재분류가 경합해도 한 인스턴스가 부분 정책 소속으로 관찰되지 않게 한다. 콜백 경로에는 YAML 파싱, 파일 I/O, Agent 응답 대기, 동적 그래프 컴파일을 두지 않는다.
- 테스트: 동일 ID 충돌, 손상된 버퍼/범위, 미구현 WFP/파일/레지스트리 효과의 강제 등록 거부, Commit 실패 후 이전 세대 유지, PID 재사용, 알림 유실, Agent 재시작, 생성 직후 첫 핸들 접근, Protected+Isolated 동시 적용, 자식 생성 거부, 정책 갱신 중 병렬 콜백, 경로 누락/재분석/이름 변경/바뀐 실행 파일, 기존 파일 핸들·네트워크 flow, IPv4/IPv6, 특정 레지스트리 값 쓰기, Sigma 탐지와 ProcessPolicy 동시 일치를 확인한다.

## 7. 구현 순서

1. 프로세스 인스턴스, 자원·작업·효과, 자원별 capability와 `Unavailable` 계약을 확정한다.
2. ProcessPolicy 파서, 스냅샷 프로토콜, 커널 검증·원자적 게시를 만든다.
3. 생성 콜백에 selector 평가 및 인스턴스 등록을 연결하고, 보호 대상 하드코딩 경로를 제거한다.
4. Ob 콜백의 권한 제거와 Registry 사전 콜백의 특정 키/값 쓰기 거부를 자원 규칙으로 이관한다.
5. Minifilter에 파일 작업별 자원 결정을 연결하고, WFP ALE를 추가해 네트워크 강제 규칙을 활성화한다. 각 단계는 capability가 준비된 규칙만 Commit한다.
6. 실행 게이트·재분류·갱신/롤백과 기존 핸들/flow 처리 범위를 검증한다.
7. Sigma 0x830 수신기와 이벤트 어댑터는 별도 단계에서 구현하고, 탐지 결과와 접근 결정 로그를 공통 인스턴스 키로 연계한다.

## 참고 API 계약

- Microsoft, [CreateProcessNotifyEx routine](https://learn.microsoft.com/en-us/previous-versions/ff542860%28v%3Dvs.85%29): 생성 알림 시점, `PASSIVE_LEVEL`, `CreationStatus`, 콜백 인자 수명.
- Microsoft, [PS_CREATE_NOTIFY_INFO](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/ns-ntddk-_ps_create_notify_info): 정확한 이미지 경로 가용성, 생성 주체와 부모의 차이, 선택적 필드.
- Microsoft, [WFP Application Layer Enforcement](https://learn.microsoft.com/en-us/windows/win32/fwp/application-layer-enforcement--ale-): 연결·수신·수신 대기 허가 단계와 앱 정체성.
- Microsoft, [Minifilter pre-operation callback](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/fltkernel/nc-fltkernel-pflt_pre_operation_callback): 사전 차단과 `FLT_PREOP_COMPLETE` 처리.
- Microsoft, [Registry callback blocking](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/handling-notifications): 사전 알림에서 오류 NTSTATUS로 작업 거부.
- Microsoft, [OB pre-create handle information](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/ns-wdm-_ob_pre_create_handle_information): 사전 콜백에서 요청 접근권 제한.
