# 이미지 매핑 도중 발생한 ZwUnmapViewOfSection 실패

2026년 12월 10일, Argus는 x86 ProbeLoader가 로드한 `Probe.dll`을 제거하려다 `STATUS_INVALID_PAGE_PROTECTION`을 기록했습니다. 같은 실행에서 ProbeLoader는 `LoadLibraryW`가 반환한 주소에 2초 뒤에도 DLL이 매핑돼 있다고 보고했습니다.

## 문제 상황 — 이미지 로드 알림에서 직접 언매핑한 결과

| 12월 10일 시각(UTC) | PID | 확인한 결과 |
|---|---:|---|
| 13:38:20.876 | 5232 | 조사 문서의 커널 로그와 ProbeLoader의 `LoadLibraryW` 출력에서 기준 주소가 `0x747C0000`으로 일치합니다. 커널은 `0xC0000045`를 기록했고 로더는 2초 뒤에도 DLL이 매핑돼 있다고 보고했습니다. |
| 13:47:48.194 | 6436 | 조사 문서에 같은 기준 주소와 상태 코드로 두 번째 실패가 기록돼 있습니다. |
| 14:14:51.225 | 10368 | 첨부한 1.5.13 원본 로그에서 `image.unmap_failed pid=10368 image_base=00000000747C0000 status=0xC0000045`를 확인했습니다. |

현재 소스에서 `FSecurityManager::ApplyImageProtectionsImpl`은 대상 프로세스와 현재 프로세스가 다르면 대상에 attach한 뒤 `ZwUnmapViewOfSection(ZwCurrentProcess(), ImageBase)`의 반환값을 지역 변수 `Status`에 저장합니다(840행). 실패 분기는 같은 값을 `image.unmap_failed`에 기록합니다(855행). 따라서 조사 대상은 뷰 제거 호출입니다. 같은 캡처 앞부분에서 Agent 핸들을 열거하며 출력한 `status=0xC00000BB`는 별도 작업의 결과입니다. [언매핑 호출과 실패 분기](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L830)

**직접 호출 시험.** 첨부 조사 문서의 스택에서는 `MiMapViewOfImageSection+0x768 → PsCallImageNotifyRoutines+0x182 → HandleImageNotifyRoutineFunc → Execute → ApplyImageProtections → ApplyImageProtectionsImpl+0x9f` 순으로 진입했습니다. 그 지점의 `eax`는 `c0000045`였습니다. 원래 매핑 함수 안에서 같은 뷰의 제거를 시도한 경로입니다. 해당 빌드의 호출 명령과 반환 직후를 대조한 기록은 없어, 이 레지스터 값만으로 메모리 관리자 내부의 실패 분기까지 지정할 수는 없습니다.

## 첫 번째 시도 — Normal Kernel APC로 언매핑 지연

### 선택 이유와 예상한 실행 시점

직접 호출 스택에서는 이미지 로드 알림 콜백이 아직 매핑 중인 뷰를 제거하려 했습니다. 첫 시도에서는 언매핑을 콜백 밖으로 미루기 위해 현재 스레드에 normal kernel APC를 등록했습니다. 콜백이 실행되는 critical region에서는 normal kernel APC 전달이 보류됩니다. 전달이 다시 허용되면 APC의 normal routine은 같은 스레드에서 `PASSIVE_LEVEL`로 실행되므로 `ZwUnmapViewOfSection`의 IRQL 요건도 충족합니다. 당시에는 APC가 실행될 때 원래 매핑 호출도 끝나 있을 것으로 예상했습니다.

2014년 OSR 답변도 이미지 로드 알림에서 호출을 피할 함수로 “ZwMapViewOfSection, ZwUnmapViewOfSection, ZwAllocateVirtualMemory”를 열거하며 콜백 중 주소 공간 잠금을 이유로 들었습니다. Microsoft 문서에서 이 잠금을 명시한 범위는 Windows 7·Windows Server 2008 R2 및 이전 버전입니다. 시험 시스템에서 실제 잠금을 관측한 기록은 없습니다. [OSR 원문, 두 번째 게시물](https://community.osr.com/t/process-state-in-pssetcreateprocessnotifyroutine-pssetcreatethreadnotifyroutine/49895/2) · [이미지 로드 알림의 실행 조건](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nc-ntddk-pload_image_notify_routine)

### 관찰 결과 — 콜백 반환 뒤에도 매핑 함수가 스택에 남음

1.5.13 원본 로그에서 PID 10368의 실패 메시지를 출력한 뒤 디버거가 **다음 중단점**에 멈췄습니다. 이때 `!thread`의 `Cid 1e90.1218`은 PID **7824**, TID **4632**입니다. 아래는 그 스레드의 `kv`를 호출 순서로 읽은 결과입니다. 줄 번호는 당시 바이너리의 디버그 심볼 기준입니다.

```text
NtMapViewOfSection 
  → MiMapViewOfSection 
  → MiMapViewOfImageSection+0x768
  → PsCallImageNotifyRoutines+0x155 
  → KeLeaveCriticalRegionThread
  → KiLeaveCriticalRegionUnsafe 
  → KiCheckForKernelApcDelivery 
  → KiDeliverApc
  → ApplyImageProtectionsImplWhenApcsDisabled::<lambda_2>  (SecurityManager.cpp 707행)
  → ApplyImageProtectionsImpl+0x2e                         (SecurityManager.cpp 633행)
```

이 중단점에서 소유 프로세스는 `ProbeLoader.exe`, `Attached Process`는 `N/A`, IRQL은 0이었습니다. `KernelApcDisable`, `SpecialApcDisable`, `CombinedApcDisable`도 모두 0이었습니다. Argus 콜백에서 돌아온 Windows가 critical region을 빠져나가던 중 APC를 전달한 것입니다. 이때 읽은 `eax=a1bc3028`은 함수 초반의 값입니다. **PID 10368 로그는 실패 상태를, PID 7824 스택은 APC 전달 시점을 보여 줍니다.** PID 7824의 최종 언매핑 결과는 이 캡처에 없습니다.

### 실패 원인 가설 — 이미지 뷰의 `NoChange`

호출 스택으로 확인한 것은 제거를 시도한 시점입니다. 왜 그 시점에 `STATUS_INVALID_PAGE_PROTECTION`이 반환됐는지를 설명하기 위해, **매핑 중인 이미지 뷰의 VAD에 설정된 `NoChange`가 언매핑을 제한했을 수 있다**는 가설을 세웠습니다. 단서는 OSR에 보고된 사례였습니다. 작성자는 WOW64 DLL의 VAD에서 `NoChange=1`을 관찰했고, `ZwProtectVirtualMemory`로 보호 속성을 바꿀 때 같은 상태 코드 `0xC0000045`를 받았습니다. Argus에서는 `ZwUnmapViewOfSection`이 실패했으므로, 먼저 대상 뷰에도 그 플래그가 있는지 살펴봤습니다. [OSR 원문 – Image loaded with NoChange set](https://community.osr.com/t/image-loaded-with-nochange-set/54543)

아래는 조사 중 별도로 확보한 VAD 캡처입니다. `BasedAddress`로 이미지 기준 주소를, `ControlArea`의 파일 이름으로 대상이 `Probe.dll`임을 확인할 수 있습니다.

```text
kd> !vad 747c0000 1
VAD @ ffff80836d161bc0
  Start VPN                747c0  End VPN            747c2
  Control Area  ffff8083626fe360
      ImageMap ViewUnmap NoChange EXECUTE_WRITECOPY

ControlArea  @ ffff8083626fe360
  Section Ref                 1  Pfn Ref                   2  Mapped Views                1
  User Ref                    2
  Flags (a0) Image File
      \ArgusTest\Probe.dll

Segment @ ffffbc0dfc0295f0
  BasedAddress  00000000747c0000
  Total Ptes                       3
  Segment Size                  3000
```

`Mapped Views 1`과 `NoChange`가 함께 표시됩니다. 이 뷰는 `0x747C0000`에서 시작해 3페이지를 차지합니다. 같은 기준 주소의 PE 섹션 헤더를 대조하면 각 페이지에 무엇이 배치됐는지도 알 수 있습니다.

| 가상 주소 | 내용 | PE 섹션 특성 |
|---|---|---|
| `0x747C0000` | PE 헤더가 위치하는 첫 페이지 | 별도 섹션 헤더 대상 아님 |
| `0x747C1000` | `.text`, VirtualSize `0xA` | `0x60000020`, Execute / Read |
| `0x747C2000` | `.rdata`, VirtualSize `0xF0` | `0x40000040`, Read Only |

표의 권한은 각 PE 섹션에 선언된 특성이고, `NoChange`는 WinDbg가 뷰의 VAD에서 읽은 플래그입니다. 1.5.13의 PID 7824 중단점에서도 이 플래그가 관찰됐습니다. 다만 해당 실행에서 언매핑이 반환한 상태와 매핑 완료 뒤의 플래그 값은 기록되지 않았습니다. 따라서 `NoChange`가 실패를 일으켰다는 설명은 가설로 남습니다.

## 두 번째 시도 — User APC를 거쳐 매핑 이후로 언매핑 지연 (제안)

### 첫 번째 시도에서 바꾼 점

첫 번째 시도에서는 콜백을 벗어났지만 매핑 함수는 여전히 실행 중이었습니다. 두 번째 시도에서는 첫 Normal Kernel APC가 파일 검사까지만 담당하고, 제거가 필요하면 **매핑 요청 스레드가 사용자 모드로 복귀하는 시점**까지 언매핑을 미루도록 제안했습니다. 그 복귀 경로에서 User APC가 전달되면 원래 매핑 함수는 이미 반환한 뒤입니다. 정책상 그 사이에 이미지 코드가 실행되는 경우는 허용합니다.

다시 normal kernel APC를 거치는 이유는 **언매핑에 필요한 실행 수준** 때문입니다. user APC가 전달될 때 드라이버의 kernel routine은 `APC_LEVEL`에서 실행되고, 이어지는 user-mode normal routine은 사용자 공간에서 실행됩니다. 마지막 normal kernel APC의 normal routine을 사용하면 드라이버가 커널 모드의 `PASSIVE_LEVEL`에서 `ZwUnmapViewOfSection`을 호출할 수 있습니다.

### 제안한 처리 순서

1. **첫 normal kernel APC에서 파일을 검사합니다.** 이미지 로드 알림은 이미 `PASSIVE_LEVEL`이지만 critical region에서 실행됩니다. `ApplyImageProtectionsCheckedApcsDisabled`가 등록한 첫 APC의 normal routine에서 `ApplyImageProtectionsChecked`를 호출해, 알림 콜백을 벗어난 뒤 `PFILE_OBJECT`로 검사하는 것이 목적입니다. 이때도 매핑 호출은 진행 중일 수 있습니다. 실제 파일 I/O의 가능 여부는 검사 API의 APC 요건과 파일 시스템 재진입 조건에 따릅니다.
2. **일반 user APC로 제거를 매핑 호출 이후로 미룹니다.** 파일 검사에서 제거 대상으로 판정하면 매핑 요청 스레드에 user APC를 등록하고 `KeTestAlertThread(UserMode)`로 사용자 모드 복귀 경로에서의 전달을 유도합니다. 첫 APC가 `MiMapViewOfImageSection` 안에서 실행됐다는 관찰 때문에 이 단계가 필요합니다. 의도한 시점에 user APC가 전달되면 그 kernel routine은 `APC_LEVEL`에서 `DeferApplyImageProtections`를 통해 마지막 APC를 등록합니다. 실제 전달 시점은 해당 루틴의 스택으로 확인합니다.
3. **마지막 normal kernel APC에서 실제로 언매핑합니다.** `ZwUnmapViewOfSection`은 `PASSIVE_LEVEL`을 요구하므로, 두 번째 APC의 kernel routine에서는 호출할 수 없습니다. 마지막 APC의 normal routine이 `PASSIVE_LEVEL`에서 `ApplyImageProtectionsImpl`을 호출하고, 여기서 대상 뷰를 제거한 결과를 기록합니다. [APC의 종류와 실행 수준](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/types-of-apcs) · [ZwUnmapViewOfSection의 IRQL 요건](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-zwunmapviewofsection)

### 두 번째 시도 제안 당시의 구현 상태

제안 당시 소스는 위 세 단계를 일부만 구현했습니다. 매핑 완료 후 언매핑에 성공했는지는 아직 실측되지 않았습니다.

- `ApplyImageProtectionsChecked`의 파일 검사는 TODO입니다. 드라이버는 `ExtendedInfoPresent`일 때만 파일 객체를 가져오며, 첫 APC 컨텍스트에는 파일·프로세스 포인터 값만 복사합니다. 지연 검사에는 파일 객체가 없는 경우의 처리와 비동기 작업이 끝날 때까지의 객체 수명 관리가 필요합니다. 객체 참조를 유지해도 그사이 같은 기준 주소가 다른 뷰에 재사용될 수 있습니다. [파일 객체를 가져오는 코드](../../Kernel/Private/Driver.cpp) · [APC 컨텍스트](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp)
- 중간 APC 초기화에 `UserMode`를 전달하지만 normal routine 인자는 `nullptr`이고, 해당 경로에 `KeTestAlertThread(UserMode)` 호출도 없습니다. kernel routine은 `DeferApplyImageProtections`를 거치지 않고 `ApplyImageProtectionsImpl`을 직접 호출합니다. 이 경로에서는 언매핑 호출의 `PASSIVE_LEVEL` 요건을 위반합니다. [APC 등록 코드](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp)
- `ApplyImageProtectionsChecked`와 `DeferApplyImageProtections`는 큐 삽입에 성공해도 `STATUS_NOINTERFACE`를 반환합니다. 상위 함수가 지연 처리로 해석하는 값은 `STATUS_PENDING`입니다. 큐 등록 결과와 최종 언매핑 결과는 각각 확인해야 합니다. [상태 반환과 분기](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp)

### WinDbg 검증 계획

1. 변경 전 실패 사례에서 대상 PID와 이미지 기준 주소를 기록합니다. 첫 APC의 normal routine에서 현재 스레드, IRQL, 호출 스택을 확인하고 `NtMapViewOfSection` 프레임과 `image.unmap_failed`의 상태 값을 같은 요청에 대응시킵니다.
2. 변경안을 연결한 뒤 같은 조건에서 파일 검사, 중간 APC의 kernel routine, 마지막 APC의 normal routine 진입을 차례로 확인합니다. 중간 단계가 매핑 요청 스레드의 사용자 모드 복귀 경로에서 실행되고 마지막 단계에서 IRQL이 `PASSIVE_LEVEL`인지 확인합니다.
3. 마지막 호출에서 대상 프로세스와 뷰가 최초 검사 대상과 일치하는지 확인하고 `image.unmap_succeeded` 또는 `image.unmap_failed`를 기록합니다.

## 2026-12-11 — 첫 번째 사용자 APC가 스레드 종료로 정리되어 이미지 제거가 실행되지 않은 사례

**관찰.** 기존 x86 ProbeLoader는 `LoadLibraryW` 호출 후 약 2초 동안 이미지 매핑을 검사하고 종료했습니다. 테스트 담당자는 종료 과정에서 첫 번째 일반 사용자 APC의 rundown 루틴 진입을 관찰했습니다. 앞서 기록한 `STATUS_INVALID_PAGE_PROTECTION` 사례에서는 언매핑 API가 실패를 반환했지만, 이번 요청은 언매핑 호출에 도달하기 전에 끝났습니다.

### 원인

Argus 1.5.16은 첫 번째 APC의 커널 루틴에서 `DeferApplyImageProtections`를 호출해 두 번째 APC를 예약합니다. 첫 번째 APC가 대기 중인 상태에서 스레드가 종료되면 rundown 루틴이 `FirstApc.ApcRundowns`를 증가시키고 컨텍스트를 해제합니다. 이 분기에서는 두 번째 APC를 예약하지 않으므로 해당 요청이 언매핑 호출까지 도달하지 않습니다. [첫 번째 APC의 전달 및 rundown 분기](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L673)

### 보안 영향

해당 요청은 정책이 요구한 이미지 제거를 수행하지 못한 채 끝납니다. 이 요청은 언매핑 실패 횟수에도 포함되지 않습니다. 최초 rundown 관찰에서 확인한 것은 이미지 제거 미실행까지입니다. DLL 함수 실행 후 종료된 후속 시험은 아래 사례 1에 기록했습니다.

### 기록을 이용한 진단 재현 방법

1. 당시 ProbeLoader 출력과 Argus 커널 로그가 있다면 같은 실행 시간대의 PID와 이미지 기준 주소를 맞춥니다. PID 또는 주소가 재사용됐거나 같은 조합으로 여러 요청이 겹치면 개별 요청의 결과를 단정할 수 없습니다.
2. 일치하는 이벤트에서 아래 판정 기준을 적용합니다. 원본 로그가 없으면 예시 이벤트 `image.apc_rundown apc=first`로 첫 행의 판정만 연습할 수 있습니다. 이 예시는 실제 캡처가 아닙니다.

   | 관찰한 이벤트 | 판정 |
   |---|---|
   | `image.apc_rundown`, `apc=first` | 첫 번째 APC가 정리됐으므로 이 요청의 이미지 제거는 실행되지 않았습니다. |
   | `image.apc_rundown`, `apc=second` | 두 번째 APC까지 예약된 뒤 정리된 별도 경로입니다. |
   | `image.unmap_failed` | 언매핑을 시도했습니다. 기록된 NTSTATUS로 API 실패를 조사합니다. |

3. 언매핑 결과 로그가 없다는 사실만으로 첫 번째 APC의 rundown을 판정하지 않습니다. 같은 요청에서 `apc=first` 이벤트 또는 첫 번째 rundown 루틴 진입을 확인해야 합니다.

**검증 상태.** 변경한 ProbeLoader는 매핑 검사를 마친 뒤 로드를 수행한 스레드에서 키 입력을 기다립니다. 실행 시험에서 2초 매핑 검사 완료, 키 입력 전 프로세스 유지, 키 입력 후 종료 코드 0을 확인했습니다. 이는 테스트 로더의 동작 변경입니다. 변경 후 드라이버가 첫 번째 APC를 전달했는지와 최종 언매핑 결과는 아직 실측하지 않았습니다. [ProbeLoader 대기 구현](../../../ProbeLoader.cpp#L73)

## 사례 1 — 차단 대상 DLL 함수 실행 후 프로세스 종료

**관찰 결과.** 2026년 12월 11일 후속 시험에서 테스트 담당자가 확인한 순서는 세 단계입니다.

| 순서 | 관찰 | 이 시점에서 확인한 것 |
|---|---|---|
| 1 | ProbeLoader에서 `LoadLibrary` 호출이 반환됐습니다. | 로더가 DLL 함수 호출을 이어갈 수 있었습니다. |
| 2 | 차단 대상으로 지정한 DLL의 함수가 실제로 실행됐습니다. | 이미지가 매핑돼 있다는 관찰을 넘어, 최초 함수 실행을 차단하지 못한 것이 확인됐습니다. |
| 3 | 이후 프로세스가 종료됐습니다. | 종료 시점에는 이미 DLL 코드가 실행된 뒤였습니다. |

### 프로세스 종료와 APC 정리의 관계

Argus는 첫 사용자 APC가 전달돼야 그 커널 루틴에서 `DeferApplyImageProtections`를 호출합니다. 앞 절의 **별도 종료 시험**에서는 첫 APC가 큐에 남은 채 로드 스레드가 종료됐습니다. 이때 rundown 루틴은 `FirstApc.ApcRundowns`를 증가시키고 컨텍스트를 해제합니다. 두 번째 APC가 예약되지 않아 그 요청의 `UnmapAttempts`는 증가하지 않습니다. 함수가 실행된 후속 시험에서는 동일 요청의 APC 기록이 없어, 종료 당시 어느 단계까지 진행됐는지는 미확인입니다. [첫 APC 전달 및 종료 처리](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L673)

### 조치와 해결 판정 기준

조사 과정에서 ProbeLoader가 2초간 매핑을 검사한 뒤 키 입력까지 살아 있도록 변경했습니다. 이 변경으로 검사 직후 자동 종료되던 로더를 관찰할 수 있게 됐고, 키 입력 후 종료 코드 0을 확인했습니다. 사례 1의 판정 기준은 **차단 대상 DLL의 첫 함수 호출이 실행되기 전에 정책이 집행됐는가**입니다. 종료 코드나 종료 후 매핑 소멸만으로는 그 순서를 알 수 없습니다. 현재 기록에서 사례 1은 최초 함수 실행까지 관찰됐으며, 이를 차단한 수정 시험 결과는 없습니다. [ProbeLoader 대기 구현](../../../ProbeLoader.cpp#L73)

## 사례 2 — Non-alertable 상태에서 발생한 사용자 APC 전달 지연

**해결 상태.** 2026년 12월 11일, 테스트 담당자는 `KeTestAlertThread(UserMode)` 적용으로 이 사례의 전달 지연이 해결됐다고 확인했습니다.

### 수정 전 증상과 원인

테스트 담당자는 차단 대상 DLL을 로드한 뒤 로드 스레드가 비경고 가능 대기(non-alertable wait)에 머무르는 사례를 확인했습니다. 프로세스는 살아 있었고 이미지 제거가 지연됐으며, DLL 함수도 실행됐습니다. 함수 진입과 대기 진입의 정확한 선후 관계는 시험 기록에 없습니다.

Argus에서 첫 사용자 APC가 맡는 일은 후속 제거 작업의 예약입니다. 첫 APC가 큐에만 머물면 `DeferApplyImageProtections`에 진입하지 않으므로 두 번째 APC도 예약되지 않습니다. 이 상태에서는 언매핑 API를 호출하기 전이므로, 언매핑 실패 로그만 찾아서는 지연 지점을 확인할 수 없습니다. [첫 APC의 커널 루틴](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L673)

### 해결 방법과 수정 후 처리 순서

1. **로드 스레드에 첫 APC를 등록합니다.** 드라이버는 현재 스레드를 대상으로 사용자 APC를 초기화합니다. 큐 삽입이 실패하면 `image.apc_schedule_failed`에 `apc=first stage=insertion`을 기록하고 해당 요청을 끝냅니다.
2. **큐 삽입 성공 직후 전달을 유도합니다.** 수정한 코드는 같은 스레드에서 `KeTestAlertThread(UserMode)`를 호출한 뒤 `Deferred`를 반환합니다. 이 위치에서 호출하는 목적은 로더가 나중에 경고 가능 대기에 들어가기를 기다리지 않고, 사용자 모드 복귀 시 대기 중인 APC가 전달되도록 하는 것입니다. [큐 삽입 성공 후 수정 위치](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L723)
3. **전달된 첫 APC가 제거 작업을 예약합니다.** 첫 APC의 커널 루틴은 사용자 콜백을 생략하고 `DeferApplyImageProtections`로 대상 프로세스와 이미지 기준 주소를 넘깁니다. 이 예약이 실패하면 `image.defer_failed`에 두 번째 APC의 상태 코드가 남습니다. [후속 작업 예약](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L673)
4. **두 번째 APC가 정책 상태를 확인합니다.** 정책이 활성 상태면 `UnmapAttempts`를 증가시키고 `ApplyImageProtectionsImpl`을 호출합니다. 정책이 이미 해제됐다면 `PolicyCancellations`를 증가시킵니다. 따라서 첫 단계의 `Deferred`와 실제 제거 결과는 서로 다른 시점의 기록입니다. [두 번째 APC의 정책 확인](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L793)

### 결과와 로그 판독

테스트 담당자는 위 수정으로 **비경고 가능 대기 사례의 APC 전달 지연이 해결됐다**고 확인했습니다. 소스에서도 큐 삽입 성공 분기와 호출 위치를 확인했습니다. 변경 후 시험의 개별 요청 로그와 최종 NTSTATUS는 첨부되지 않았습니다.

| 같은 요청에서 확인한 기록 | 확인 가능한 처리 단계 |
|---|---|
| `image.apc_schedule_failed`, `apc=first` | 첫 APC 준비 또는 등록이 실패했습니다. `stage`로 실패 위치를 확인합니다. |
| `image.defer_failed`, `apc=second` | 첫 APC는 전달됐고 후속 작업 예약에서 실패했습니다. |
| `image.unmap_failed` 또는 `image.unmap_succeeded` | 실제 언매핑 호출까지 진행됐습니다. 전자는 기록된 NTSTATUS로 실패 원인을 조사하고, 후자는 해당 뷰의 제거 성공으로 판독합니다. |

로그를 대조할 때는 실행 시각, PID, 이미지 기준 주소를 함께 확인합니다. 최종 언매핑 기록만으로 DLL의 첫 함수 실행과 제거 사이의 순서까지 판정할 수는 없습니다.
