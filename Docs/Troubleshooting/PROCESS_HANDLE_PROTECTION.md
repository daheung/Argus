# 게임 시작 중 CSRSS의 스레드 핸들 권한 축소와 SXS 오류

Argus가 게임을 보호 대상으로 등록하면 Windows가 게임을 초기화하는 데 쓰는 핸들도 권한 축소 대상이 될 수 있습니다. 1.5.6의 `FSecurityManager::ShouldAllowProcessAccess`는 핸들 소유자와 대상의 Windows 보호 유형을 조회해, Argus가 권한을 줄이지 않고 처리를 계속할 요청을 가려냅니다. Windows는 해당 요청에 자체 접근 검사를 그대로 적용합니다.

## CSRSS의 핸들 요청 직후에 반복된 시작 오류

변경 전 캡처에서는 `csrss.exe`가 게임 스레드 핸들을 요청할 때 Argus가 접근 마스크를 `0x1FFFFF`에서 `0x1FF84C`로 줄였습니다. 이어서 같은 소유자와 대상 PID에 대한 핸들 복제가 관찰되고 다음 메시지가 나왔습니다.

```text
SXS: BasepCreateActCtx() Calling csrss server failed. Status = 0xc00000a5
```

이 순서는 게임 PID 5개에서 총 6회 관찰됐습니다. `0xC00000A5`는 요청 처리에 필요한 가장(impersonation) 수준이 유효하지 않거나 제공되지 않았다는 뜻입니다. 제거된 `0x7B3`에는 스레드 토큰 설정 및 가장 관련 권한이 포함됩니다. 한 번에 여러 비트를 제거했으므로 이 기록만으로 실패에 필요한 개별 비트를 특정할 수는 없습니다. [스레드 권한 제거 마스크](../../Kernel/Private/Callback/ObjectCallback.cpp)

## 핸들 소유자와 대상의 보호 유형을 비교하는 이유

Agent는 실행 파일 이름으로 게임을 찾고 PID와 생성 시각으로 해당 인스턴스를 등록합니다. 여기서 게임은 **보호할 대상**이고 CSRSS는 **게임 스레드의 핸들을 받을 프로세스**입니다. Agent의 대상 선정과 별개로, 커널은 핸들에 접근하는 양쪽의 실제 프로세스 객체를 받아 `PsGetProcessProtection`의 `Type`을 비교합니다. 이미지 이름은 생략 로그에서 두 프로세스를 식별할 때 사용합니다. [Agent의 게임 등록](../../Agent/Private/Main.cpp) · [보호 유형 판정](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp)

| 핸들 소유자의 Windows 보호 유형 | 대상이 일반 프로세스 | 대상이 PPL | 대상이 PP |
|---|---|---|---|
| 일반 프로세스 | 정책 평가 계속 | 정책 평가 계속 | 정책 평가 계속 |
| PPL (Protected Process Light) | 권한 축소 생략 | 정책 평가 계속 | 정책 평가 계속 |
| PP (Protected Process) | 권한 축소 생략 | 권한 축소 생략 | 권한 축소 생략 |

표의 ‘생략’은 소유자가 PP이거나 소유자의 보호 유형이 대상보다 높은 경우입니다. 이때 함수는 `STATUS_SUCCESS`를 반환합니다. 그 밖의 유효한 조합에서 반환하는 `STATUS_ACCESS_DENIED`는 **Argus 정책 평가를 계속하라는 내부 판정**입니다. 실제 축소 여부는 이후에 일치하는 규칙과 요청한 권한에 따라 결정됩니다. 비교에는 보호 유형만 사용하며 서명자 등급은 비교하지 않습니다.

프로세스·스레드 핸들을 생성할 때는 현재 프로세스가 핸들 소유자입니다. 복제할 때는 복제된 핸들을 **받는 프로세스**를 사용합니다. 스레드 핸들의 대상 보호 유형은 그 스레드가 속한 프로세스에서 얻습니다. 기존 프로세스 핸들을 열거하는 경로에서도 같은 함수를 사용하며, 생략 조건을 만족하면 해당 엔트리를 그대로 두고 다음 핸들을 검사합니다. [생성·복제 콜백](../../Kernel/Private/Callback/ObjectCallback.cpp) · [기존 핸들 열거](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp)

## WinDbg에서 1.5.6의 동작 확인하기

1. `driver.start`와 `process.register role=agent`에서 두 버전이 모두 `1.5.6`인지 확인합니다.
2. 게임을 시작한 구간에서 게임 PID를 기준으로 `handle.reduction_skipped`를 찾습니다. 아래는 실제 로그의 이벤트와 필드입니다. 이름은 최대 15자로 출력되므로 여러 게임 인스턴스를 구분할 때는 PID를 사용합니다.

   ```text
   handle.reduction_skipped owner_image="csrss.exe" owner_pid=740 target_image="maruexe.local." target_pid=6200
   ```

3. 같은 구간에서 SXS 오류의 재발 여부와 다른 요청의 `handle.rights_reduced`를 함께 확인합니다. 1.5.6 캡처에서 CSRSS가 게임 PID 6200에 접근한 요청은 11건이 생략됐고, 이전의 SXS 오류는 관찰되지 않았습니다. 다른 요청에서는 실제 권한 축소가 10건 기록됐습니다.

이 캡처 전체에는 `handle.reduction_skipped`가 1,381건 있었고 그중 게임 대상은 692건이었습니다. 생성·복제 경로는 보호 대상 규칙을 찾기 전에 이 이벤트를 기록하므로 `lsass.exe`가 `WmiPrvSE.exe`에 접근하는 경우도 포함됩니다. 이 수치는 보호 유형 사전 검사를 통과한 횟수입니다. 이 로그 한 줄만으로 원래 어떤 권한이 제거됐을지, Windows가 최종적으로 핸들을 부여했는지, 소유자가 PP와 PPL 중 어느 유형이었는지는 알 수 없습니다.
