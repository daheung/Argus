# Argus 이미지 매핑 해제 트러블슈팅

이 문서의 이미지 보호 구현과 재시험 결과는 **Argus v1.5.16**을 기준으로 합니다. 12월 10일의 로그와 WinDbg 캡처는 수정 전 현상을 조사한 기록입니다. [프로젝트 버전](../../CMakeLists.txt) · [변경 이력](../../CHANGELOG.md)

## 사례 1 - 이미지 매핑 도중 발생한 ZwUnmapViewOfSection 실패

2026년 12월 10일, Argus는 x86 ProbeLoader가 로드한 `Probe.dll`을 제거하던 도중 `STATUS_INVALID_PAGE_PROTECTION`을 반환하며 제거에 실패했습니다. 같은 실행에서 ProbeLoader는 `LoadLibraryW`가 반환한 주소에 2초 뒤에도 DLL이 매핑돼 있다고 보고했습니다.

### 문제 상황 — 이미지 로드 알림에서 직접 언매핑한 결과

| 12월 10일 시각(UTC) | PID | 확인한 결과 |
|---|---:|---|
| 13:38:20.876 | 5232 | 조사 문서의 커널 로그와 ProbeLoader의 `LoadLibraryW` 출력에서 기준 주소가 `0x747C0000`으로 일치합니다. 커널은 `0xC0000045`를 기록했고 로더는 2초 뒤에도 DLL이 매핑돼 있다고 보고했습니다. |
| 13:47:48.194 | 6436 | 조사 문서에 같은 기준 주소와 상태 코드로 두 번째 실패가 기록돼 있습니다. |
| 14:14:51.225 | 10368 | 첨부한 v1.5.13 원본 로그에서 `image.unmap_failed pid=10368 image_base=00000000747C0000 status=0xC0000045`를 확인했습니다. |

수정 후 `FSecurityManager::ApplyImageProtectionsImpl`의 이미지 매핑 해제는 다음과 같은 흐름으로 수행됩니다.

1. 대상 프로세스와 현재 프로세스를 비교합니다. 두 프로세스가 다르면 `KeStackAttachProcess`를 호출해 대상 프로세스 문맥으로 전환합니다.
2. `ZwUnmapViewOfSection(ZwCurrentProcess(), ImageBase)`를 호출해 해당 기준 주소의 뷰 해제를 요청하고, 반환된 NTSTATUS를 지역 변수 `Status`에 저장합니다. [매핑 해제 호출](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L875)
3. 1단계에서 프로세스 문맥을 전환했다면 `KeUnstackDetachProcess`를 호출해 원래 문맥으로 복귀합니다.
4. `NT_SUCCESS(Status)`로 매핑 해제 호출의 결과를 판정합니다. 성공하면 `image.unmap_succeeded`를 기록합니다. 실패하면 PID, 이미지 기준 주소와 `Status`를 `image.unmap_failed`에 기록하고 같은 값을 반환합니다. [실패 로그와 반환](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L890)

이 캡처에서 조사한 `status=0xC0000045`는 2단계의 매핑 해제 호출이 반환한 값입니다. 캡처 앞부분의 `status=0xC00000BB`는 Agent 핸들을 열거할 때 기록된 값입니다.

**직접 호출 시험.** 첨부 조사 문서의 스택에서는 `MiMapViewOfImageSection+0x768 → PsCallImageNotifyRoutines+0x182 → HandleImageNotifyRoutineFunc → Execute → ApplyImageProtections → ApplyImageProtectionsImpl+0x9f` 순으로 진입했습니다. 그 지점의 `eax`는 `c0000045`였습니다. 원래 매핑 함수 안에서 같은 뷰의 제거를 시도한 경로입니다. 해당 빌드의 호출 명령과 반환 직후를 대조한 기록은 없어, 이 레지스터 값만으로 메모리 관리자 내부의 실패 분기까지 지정할 수는 없습니다.

### 첫 번째 시도 — Normal Kernel APC로 Image Unmapping 지연

#### 선택 이유와 예상한 실행 시점

직접 호출 스택에서는 이미지 로드 알림 콜백이 아직 매핑 중인 뷰를 제거하려 했습니다. 첫 시도에서는 언매핑을 콜백 밖으로 미루기 위해 현재 스레드에 normal kernel APC를 등록했습니다. 콜백이 실행되는 critical region에서는 normal kernel APC 전달이 보류됩니다. 전달이 다시 허용되면 APC의 normal routine은 같은 스레드에서 `PASSIVE_LEVEL`로 실행되므로 `ZwUnmapViewOfSection`의 IRQL 요건도 충족합니다. 당시에는 APC가 실행될 때 원래 매핑 호출도 끝나 있을 것으로 예상했습니다.

2014년 OSR 답변도 이미지 로드 알림에서 호출을 피할 함수로 “ZwMapViewOfSection, ZwUnmapViewOfSection, ZwAllocateVirtualMemory”를 열거하며 콜백 중 주소 공간 잠금을 이유로 들었습니다. Microsoft 문서에서 이 잠금을 명시한 범위는 Windows 7·Windows Server 2008 R2 및 이전 버전입니다. Argus 시험에서는 WinDbg의 `!vad` 출력으로 대상 뷰의 `NoChange` 플래그와 `EXECUTE_WRITECOPY` 보호 속성을 확인했습니다. 이 출력은 뷰의 속성을 보여 주며, 콜백 실행 중 주소 공간 잠금의 보유 여부는 표시하지 않습니다. [OSR 원문, 두 번째 게시물](https://community.osr.com/t/process-state-in-pssetcreateprocessnotifyroutine-pssetcreatethreadnotifyroutine/49895/2) · [이미지 로드 알림의 실행 조건](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nc-ntddk-pload_image_notify_routine)

#### 관찰 결과 — 콜백 반환 뒤에도 매핑 함수가 스택에 남음

v1.5.13 원본 로그에서 PID 10368의 실패 메시지를 출력한 뒤 디버거가 **다음 중단점**에 멈췄습니다. 이때 `!thread`의 `Cid 1e90.1218`은 PID **7824**, TID **4632**입니다. 아래는 그 스레드의 `kv`를 호출 순서로 읽은 결과입니다. 줄 번호는 당시 바이너리의 디버그 심볼 기준입니다.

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

#### 실패 원인 가설 — 이미지 뷰의 `NoChange`

호출 스택으로 확인한 것은 제거를 시도한 시점입니다. 왜 그 시점에 `STATUS_INVALID_PAGE_PROTECTION`이 반환됐는지를 설명하기 위해, **매핑 중인 이미지 뷰의 VAD에 설정된 `NoChange`가 Unmapping을 제한했을 수 있다**는 가설을 세웠습니다. 단서는 OSR에 보고된 사례였습니다. 작성자는 WOW64 DLL의 VAD에서 `NoChange=1`을 관찰했고, `ZwProtectVirtualMemory`로 보호 속성을 바꿀 때 같은 상태 코드 `0xC0000045`를 받았습니다. Argus에서는 `ZwUnmapViewOfSection`이 실패했으므로, 먼저 대상 뷰에도 그 플래그가 있는지 살펴봤습니다. [OSR 원문 – Image loaded with NoChange set](https://community.osr.com/t/image-loaded-with-nochange-set/54543)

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

표의 권한은 각 PE 섹션에 선언된 특성이고, `NoChange`는 WinDbg가 뷰의 VAD에서 읽은 플래그입니다. v1.5.13의 PID 7824 중단점에서도 이 플래그가 관찰됐습니다. 다만 해당 실행에서 언매핑이 반환한 상태와 매핑 완료 뒤의 플래그 값은 기록되지 않았습니다. 따라서 `NoChange`가 실패를 일으켰다는 설명은 가설로 남습니다.

### 두 번째 시도 — 사용자 APC 전달 후 일반 커널 APC에서 매핑 해제

#### 첫 번째 시도에서 바꾼 점

첫 번째 시도에서는 일반 커널 APC가 실행된 시점에도 이미지 매핑 함수가 스택에 남아 있었습니다. 수정 후에는 이미지 로드 알림에서 규칙과 서명 신뢰 조건을 평가하고, 제거 대상이면 해당 규칙 세대의 실행 상태를 확보한 뒤 로드 스레드에 사용자 APC를 예약합니다. 이 APC가 전달되면 같은 스레드에 일반 커널 APC를 예약하고, 그 normal routine에서 이미지 매핑을 해제합니다.

#### 매핑 해제 처리 순서

1. **로드 스레드에 첫 번째 APC를 예약합니다.** `ApplyImageProtections`는 대상 프로세스, 이미지 기준 주소, 규칙 상태를 컨텍스트에 담아 현재 스레드의 큐에 사용자 APC를 넣습니다. 큐 삽입에 성공하면 `KeTestAlertThread(UserMode)`를 호출해 전달을 유도하고 `Deferred`를 반환합니다. [사용자 APC 예약](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L704)
2. **첫 번째 APC가 전달되면 두 번째 APC를 예약합니다.** 사용자 APC의 kernel routine은 `*NormalRoutine = nullptr`로 사용자 콜백을 생략하고 `Manager->DeferApplyImageProtections(Context->Process, Context->ImageBase, Context->State)`를 직접 호출합니다. 이 함수가 같은 스레드에 일반 커널 APC를 예약하고 `STATUS_PENDING`을 반환하면, 첫 번째 APC는 자신의 컨텍스트를 해제합니다. [첫 APC에서의 호출](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L673) · [두 번째 APC 예약](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L846)
3. **두 번째 APC가 전달되면 매핑 해제 여부를 결정합니다.** 일반 커널 APC의 normal routine은 `PASSIVE_LEVEL`에서 해당 규칙 세대의 `Execution.bActive`를 확인합니다. 활성이면 락을 풀고 `Manager->ApplyImageProtectionsImpl(Context->Process, Context->ImageBase)`을 호출합니다. 비활성이면 `image.policy_cancelled`를 기록하고 요청을 종료합니다. [정책 확인과 매핑 해제 호출](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L798)
4. **대상 뷰를 해제하고 결과를 기록합니다.** `ApplyImageProtectionsImpl`은 대상 프로세스 문맥에서 `ZwUnmapViewOfSection(ZwCurrentProcess(), ImageBase)`를 호출합니다. 반환값에 따라 `image.unmap_succeeded` 또는 `image.unmap_failed`를 기록합니다. 호출이 끝나면 두 번째 APC의 normal routine이 해당 규칙 세대에 결과를 집계하고 컨텍스트를 해제합니다. [뷰 해제와 결과 로그](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L875) · [결과 집계](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L810)

#### 검증 결과와 종료 경로

후속 시험에서 로드 스레드에 예약한 사용자 APC가 전달되고, 이어서 일반 커널 APC가 대상 이미지의 매핑을 해제하는 동작을 확인했습니다. 첫 예약의 `Deferred`와 두 번째 예약의 `STATUS_PENDING`은 각각 큐 삽입에 성공한 시점의 반환값입니다. 매핑 해제 성공은 같은 요청의 `image.unmap_succeeded`로 확인합니다.

| 매핑 해제 전에 요청이 종료되는 경우 | 코드에 남는 기록 |
|---|---|
| 첫 APC의 컨텍스트 할당 또는 큐 삽입 실패 | `FirstApc.SchedulingFailures`가 증가합니다. `image.apc_schedule_failed`에 `apc=first`와 `stage=allocation` 또는 `stage=insertion`이 기록됩니다. |
| 두 번째 APC의 컨텍스트 할당 또는 큐 삽입 실패 | `SecondApc`에 예약 실패 횟수, 단계, 상태가 기록됩니다. 첫 APC의 kernel routine은 반환된 NTSTATUS를 `image.defer_failed apc=second`에 기록합니다. |
| 스레드 종료로 대기 중인 APC 정리 | 해당 APC의 rundown routine이 `ApcRundowns`를 증가시키고 컨텍스트를 해제합니다. `image.apc_rundown`의 `apc=first` 또는 `apc=second`로 어느 단계였는지 확인합니다. |

## 사례 2 - 첫 번째 사용자 APC가 스레드 종료로 정리되어 이미지 제거가 실행되지 않은 사례

**관찰.** 2026년 12월 11일, 기존 x86 ProbeLoader는 `LoadLibraryW` 호출 후 약 2초 동안 이미지 매핑을 검사하고 종료했습니다. 종료 과정에서 첫 번째 일반 사용자 APC의 rundown 루틴 진입을 관찰했습니다. 앞서 기록한 `STATUS_INVALID_PAGE_PROTECTION` 사례에서는 언매핑 API가 실패를 반환했지만, 이번 요청은 언매핑 호출에 도달하기 전에 끝났습니다.

### 원인

첫 번째 사용자 APC의 커널 루틴은 `DeferApplyImageProtections`를 호출해 두 번째 APC를 예약합니다. 첫 번째 APC가 대기 중인 상태에서 스레드가 종료되면 rundown 루틴이 `FirstApc.ApcRundowns`를 증가시키고 컨텍스트를 해제합니다. 이 분기에서는 두 번째 APC를 예약하지 않으므로 해당 요청이 언매핑 호출까지 도달하지 않습니다. [첫 번째 APC의 전달 및 rundown 분기](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L673)

### 보안 영향

해당 요청은 정책이 요구한 이미지 제거를 수행하지 못한 채 끝납니다. 이 요청은 언매핑 실패 횟수에도 포함되지 않습니다. 최초 rundown 관찰에서 확인한 것은 이미지 제거 미실행까지입니다. 별도 로더 시험에서는 차단 대상 DLL의 함수가 실행된 뒤 프로세스가 종료됐습니다. 아래에 해당 시험의 수정 전후 결과를 기록했습니다.

### 기록을 이용한 진단 재현 방법

1. 당시 ProbeLoader 출력과 Argus 커널 로그가 있다면 같은 실행 시간대의 PID와 이미지 기준 주소를 맞춥니다. PID 또는 주소가 재사용됐거나 같은 조합으로 여러 요청이 겹치면 개별 요청의 결과를 단정할 수 없습니다.
2. 일치하는 이벤트에서 아래 판정 기준을 적용합니다. 원본 로그가 없으면 예시 이벤트 `image.apc_rundown apc=first`로 첫 행의 판정만 연습할 수 있습니다. 이 예시는 실제 캡처가 아닙니다.

   | 관찰한 이벤트 | 판정 |
   |---|---|
   | `image.apc_rundown`, `apc=first` | 첫 번째 APC가 정리됐으므로 이 요청의 이미지 제거는 실행되지 않았습니다. |
   | `image.apc_rundown`, `apc=second` | 두 번째 APC까지 예약된 뒤 정리된 별도 경로입니다. |
   | `image.unmap_failed` | 언매핑을 시도했습니다. 기록된 NTSTATUS로 API 실패를 조사합니다. |

3. 언매핑 결과 로그가 없다는 사실만으로 첫 번째 APC의 rundown을 판정하지 않습니다. 같은 요청에서 `apc=first` 이벤트 또는 첫 번째 rundown 루틴 진입을 확인해야 합니다.

**해결 완료.** ProbeLoader 대기 시험에서는 로드 스레드가 2초간 매핑 검사를 마친 뒤 키 입력까지 살아 있었고, 키 입력 후 프로세스가 종료 코드 0으로 끝났습니다. 후속 시험에서 첫 번째 사용자 APC가 전달되고 두 번째 일반 커널 APC가 대상 이미지의 매핑을 해제하는 동작을 확인했습니다. [ProbeLoader 대기 구현](../../../ProbeLoader.cpp#L73)

### 별도 로더 시험 — 차단 대상 DLL 함수 실행 후 프로세스 종료

**해결 완료.** 재시험에서 x86 ProbeLoader는 차단 대상 DLL을 로드하는 단계에서 `LOAD_FAILED win32=193`을 기록했습니다. 로더가 해당 DLL의 함수를 호출하는 단계에 도달하기 전인 `LoadLibraryW`를 호출하는 과정에서 실패하였습니다.

**수정 전후 관찰 결과**

| 실행 단계 | 수정 전 시험 (2026년 12월 11일) | v1.5.16 재시험 (PID 1356) |
|---|---|---|
| DLL 로드 | ProbeLoader가 대상 DLL을 로드했습니다. | `LoadLibraryW` 호출이 실패했고 로더가 `LOAD_FAILED win32=193`을 출력했습니다. |
| DLL 함수 호출 | 로더가 호출한 대상 DLL의 함수가 실행됐습니다. | 로드 실패로 로더의 DLL 함수 호출 단계에 도달하지 않았습니다. |

#### 프로세스 종료와 APC 정리의 관계

Argus는 첫 사용자 APC가 전달돼야 그 커널 루틴에서 `DeferApplyImageProtections`를 호출합니다. 앞 절의 **별도 종료 시험**에서는 첫 APC가 큐에 남은 채 로드 스레드가 종료됐습니다. 이때 rundown 루틴은 `FirstApc.ApcRundowns`를 증가시키고 컨텍스트를 해제합니다. 두 번째 APC가 예약되지 않아 그 요청의 `UnmapAttempts`는 증가하지 않습니다. 수정 전 로더 시험에서는 DLL 함수 실행과 프로세스 종료를 관측했습니다. 당시 로더 출력에는 해당 요청의 APC 단계가 기록되지 않았습니다. PID 1356의 재시험에서는 로더가 `LOAD_FAILED win32=193`을 출력해 DLL 함수 호출 단계에 도달하기 전에 로드가 실패했음을 확인했습니다. [첫 APC 전달 및 종료 처리](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L673)

#### 조치와 재시험 결과

조사 과정에서 ProbeLoader가 2초간 매핑을 검사한 뒤 키 입력까지 살아 있도록 변경했습니다. 이 변경으로 검사 직후 자동 종료되던 로더를 관찰할 수 있게 됐고, 키 입력 후 종료 코드 0을 확인했습니다. [ProbeLoader 대기 구현](../../../ProbeLoader.cpp#L73)

재시험에서는 `C:\ArgusTest`에서 `image_probe.exe`를 실행해 로더가 차단 대상 DLL의 함수 호출까지 진행하는지 확인했습니다. PID 1356의 실행 결과는 다음과 같습니다.

```text
PS C:\ArgusTest> .\image_probe.exe
ProbeLoader x86 pid=1356 target=C:\ArgusTest\probe_dll.dll
LOAD_FAILED win32=193 (check policy and loader errors)
Press any key to exit.
```

## 사례 3 - Non-Alartable Wait 상태에서 사용자 APC 전달 지연

**해결 상태.** 2026년 12월 11일, `KeTestAlertThread(UserMode)`을 적용하여 해당 사례에서 전달이 지연되는 현상을 수정하였습니다.

### 수정 전 증상과 원인

차단 대상 DLL을 로드한 뒤 로드 스레드가 비경고 가능 대기(non-alertable wait)에 머무르는 사례를 확인했습니다. 프로세스는 살아 있었고 이미지 제거가 지연됐으며, DLL 함수도 실행됐습니다. 함수 진입과 대기 진입의 정확한 선후 관계는 시험 기록에 없습니다.

Argus에서 첫 사용자 APC가 맡는 일은 후속 제거 작업의 예약입니다. 첫 APC가 큐에만 머물면 `DeferApplyImageProtections`에 진입하지 않으므로 두 번째 APC도 예약되지 않습니다. 이 상태에서는 언매핑 API를 호출하기 전이므로, 언매핑 실패 로그만 찾아서는 지연 지점을 확인할 수 없습니다. [첫 APC의 커널 루틴](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L673)

### 해결 방법과 수정 후 처리 순서

1. **로드 스레드에 첫 APC를 등록합니다.** 드라이버는 현재 스레드를 대상으로 사용자 APC를 초기화합니다. 큐 삽입이 실패하면 `image.apc_schedule_failed`에 `apc=first stage=insertion`을 기록하고 해당 요청을 끝냅니다.
2. **큐 삽입 성공 직후 전달을 유도합니다.** 수정한 코드는 같은 스레드에서 `KeTestAlertThread(UserMode)`를 호출한 뒤 `Deferred`를 반환합니다. 이 위치에서 호출하는 목적은 로더가 나중에 경고 가능 대기에 들어가기를 기다리지 않고, 사용자 모드 복귀 시 대기 중인 APC가 전달되도록 하는 것입니다. [큐 삽입 성공 후 수정 위치](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L723)
3. **전달된 첫 APC가 제거 작업을 예약합니다.** 첫 APC의 커널 루틴은 사용자 콜백을 생략하고 `DeferApplyImageProtections`로 대상 프로세스와 이미지 기준 주소를 넘깁니다. 이 예약이 실패하면 `image.defer_failed`에 두 번째 APC의 상태 코드가 남습니다. [후속 작업 예약](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L673)
4. **두 번째 APC가 정책 상태를 확인합니다.** 정책이 활성 상태면 `UnmapAttempts`를 증가시키고 `ApplyImageProtectionsImpl`을 호출합니다. 정책이 이미 해제됐다면 `PolicyCancellations`를 증가시킵니다. 따라서 첫 단계의 `Deferred`와 실제 제거 결과는 서로 다른 시점의 기록입니다. [두 번째 APC의 정책 확인](../../Kernel/Private/Security/새%20폴더/SecurityManager.cpp#L793)

### 결과와 로그 판독

수정 후 비경고 가능 대기 사례에서 APC 전달 지연이 해소됐습니다. 소스에서도 큐 삽입 성공 분기와 호출 위치를 확인했습니다.

| 같은 요청에서 확인한 기록 | 확인 가능한 처리 단계 |
|---|---|
| `image.apc_schedule_failed`, `apc=first` | 첫 APC 준비 또는 등록이 실패했습니다. `stage`로 실패 위치를 확인합니다. |
| `image.defer_failed`, `apc=second` | 첫 APC는 전달됐고 후속 작업 예약에서 실패했습니다. |
| `image.unmap_failed` 또는 `image.unmap_succeeded` | 실제 언매핑 호출까지 진행됐습니다. 전자는 기록된 NTSTATUS로 실패 원인을 조사하고, 후자는 해당 뷰의 제거 성공으로 판독합니다. |

로그를 대조할 때는 실행 시각, PID, 이미지 기준 주소를 함께 확인합니다. 최종 언매핑 기록만으로 DLL의 첫 함수 실행과 제거 사이의 순서까지 판정할 수는 없습니다.

## 사례별 검증 결과

| 사례 | 해결을 확인한 결과 |
|---|---|
| 1. 이미지 매핑 도중 해제 실패 | 사용자 APC 전달 후 일반 커널 APC에서 대상 이미지의 매핑 해제를 확인했습니다. |
| 2. 로드 스레드 종료로 제거 미실행 | 로드 스레드를 유지한 후속 시험에서 첫 APC 전달과 두 번째 APC의 매핑 해제를 확인했습니다. 별도 로더 재시험(PID 1356)에서는 DLL 로드가 실패해 함수 호출 단계에 도달하지 않았습니다. |
| 3. 비경고 가능 대기 중 APC 전달 지연 | 첫 사용자 APC의 큐 삽입 직후 `KeTestAlertThread(UserMode)`를 호출한 뒤 전달 지연이 해소됐습니다. |
