# CREATE 콜백에서 `UNREFERENCED_PARAMETER(Filter)` 호출 후 커널 스택 고갈

## 증상

미니필터의 CREATE 사전 콜백에서 사용하지 않는 `FMinifilter& Filter`를 `UNREFERENCED_PARAMETER(Filter)`로 표시했다. 당시 빌드에서는 이 한 줄 때문에 커널 스택에 `0x3A80`바이트(14,976바이트)짜리 복사본이 생겼다. 스택이 고갈된 시점은 이후의 함수 호출이었다. 따라서 덤프를 볼 때는 중단된 함수와 함께 호출자 쪽 CREATE 콜백의 스택 프레임도 확인한다.

### 덤프에서 스택 고갈을 판별한 근거

중지 코드 `0x7F`의 첫 번째 인수 `8`은 더블 폴트(double fault)를 뜻한다. 이 코드만으로 원인을 특정할 수는 없다. 이번에는 WinDbg의 `!thread`에 표시된 스택 하한과 `KiDoubleFaultAbort` 직전 원래 스레드의 스택 포인터를 비교해 경계 이탈을 확인했다. [Microsoft의 0x7F 분석 지침](https://learn.microsoft.com/windows-hardware/drivers/debugger/bug-check-0x7f--unexpected-kernel-mode-trap)

| 당시 덤프에서 확인한 값 | 해석 |
|---|---|
| `Base ffffb987ca126000`, `Limit ffffb987ca120000` | 해당 스레드의 커널 스택 범위는 24 KiB였다. |
| `HalpApicRequestInterrupt`의 `Child-SP ffffb987ca11ffd0` | 스택 하한보다 48바이트 아래였다. |
| CREATE 콜백과 그 호출자의 `Child-SP` 차이 `0x3C00` | 콜백 하나의 프레임이 15 KiB를 차지했다. |

당시 `lsass.exe`의 파일 열기 요청이 Argus의 CREATE 사전 콜백에 들어왔다. 콜백이 큰 프레임을 유지한 상태에서 `CreateDescriptor → CaptureVolumeName → VerifierExAllocatePool2`로 호출이 이어졌고, 커널의 할당 처리 중 스택 하한을 넘었다. `CaptureVolumeName`에서 요청한 풀 버퍼와 콜백이 이미 확보한 스택 공간은 서로 다른 메모리다.

## 원인

당시 빌드에 적용된 WDK 매크로는 `UNREFERENCED_PARAMETER(Filter)`를 `(Filter)`로 확장했다. `FMinifilter`는 `volatile` 멤버를 포함했고, MSVC는 이 식을 평가하는 코드를 생성하면서 참조 대상 전체를 스택으로 복사했다. 디스어셈블리에서 관찰된 명령은 `rep movsb`였다.

`FMinifilter`는 복사 생성자와 복사 대입 연산자를 모두 `= delete`로 선언한다. 이 사례에서는 컴파일러가 바이트 복사 명령을 직접 생성했으므로 두 함수 중 어느 쪽도 호출되지 않았다. [FMinifilter 선언](../../Kernel/Private/Minifilter/Minifilter.h)

### 참조 전달과 객체 복사를 구별하는 법

다음은 장애 당시 콜백의 함수 진입부에서 관련 명령만 추린 것이다.

```asm
mov  [rsp+8], rcx          ; 첫 인자로 받은 Filter의 주소 저장
; ... rsi, rdi 저장 ...
mov  eax, 3BE8h
call __chkstk
sub  rsp, rax              ; 콜백의 지역 스택 공간 확보
lea  rdi, [rsp+160h]       ; 복사 목적지: 스택 내부
mov  rsi, [rsp+3C00h]      ; 복사 원본: 앞에서 저장한 Filter 주소
mov  ecx, 3A80h            ; 당시 sizeof(FMinifilter)와 일치
rep  movsb
```

첫 번째 `mov`가 저장한 것은 8바이트 주소다. 객체 전체를 읽는 지점은 이후의 `rep movsb`이며, 이 명령은 `CreateDescriptor` 호출보다 앞에 있다. 따라서 뒤쪽의 지역 변수 `Descriptor`와 `MoveTemp(Descriptor)`로는 이 복사를 설명할 수 없다.

현재 소스에서 `FilterMode` 등에 쓰는 원자 카운터는 내부에 `mutable volatile` 값을 갖는다. 같은 크기의 구조체를 비교한 MSVC 실험에서도 중첩 멤버를 일반 `long`에서 `volatile long`으로 바꾸면 `(Filter);`에서 전체 복사가 생겼다. 현재 Argus 타입으로 최적화 옵션만 바꾼 비교에서는 `/Od`가 `rep movsb`, `/O2`가 `movups` 반복으로 복사를 수행했다. 최적화 빌드를 검사할 때도 원본 주소에서 스택으로 옮기는 데이터 흐름을 확인한다. [원자 카운터 구현](../../Core/Public/Templates/Atomic.h)

## 수정

Argus 코드에서 이름 있는 미사용 매개변수는 다음과 같이 표시한다. 콜백 시그니처는 그대로 유지할 수 있다.

```diff
- UNREFERENCED_PARAMETER(Filter);
+ CORE_UNREFERENCED_PARAMETER(Filter);
```

프로젝트 전용 이름을 사용하면 WDK 헤더의 포함 순서에 관계없이 아래 정의가 적용된다. `sizeof`의 피연산자는 평가되지 않으므로 `Filter`의 값을 읽거나 복사하지 않는다. `__builtin_addressof`는 오버로드된 `operator&`를 거치지 않고 포인터를 얻는다. 크기를 구하는 대상이 포인터이므로 전방 선언된 타입의 참조에도 사용할 수 있다. [매크로 정의 및 당시 분석 기록](../../Core/Public/Misc/Defines.h)

```cpp
#define CORE_UNREFERENCED_PARAMETER(Param) ((void)sizeof(__builtin_addressof(Param)))
```

## 확인 방법

1. 문제가 발생한 드라이버와 일치하는 바이너리와 PDB를 사용한다. WinDbg에서 `!thread`로 스택 경계를 보고, `uf ArgusKernel!FCreateOperation::OnPreOperationFilterPassiveCallback`과 `?? sizeof(FMinifilter)`로 프레임 안의 복사 크기를 대조한다. 전처리 출력을 볼 때는 장애 빌드와 같은 헤더 및 설정을 사용한다. 수정 전에는 Argus에도 같은 이름의 조건부 매크로가 있었다.
2. 수정 전후의 `FCreateOperation::OnPreOperationFilterPassiveCallback`을 소스와 디스어셈블리로 대조한다. 수정 후에는 매개변수 표시 줄에서 `Filter`를 원본으로, 커널 스택을 대상으로 하는 객체 전체 복사가 사라져야 한다. `0x3A80`은 당시 빌드에서 관찰한 크기다. [CREATE 콜백 구현](../../Kernel/Private/Minifilter/Operation/CreateOperation.cpp)
3. 수정한 드라이버를 테스트 환경에 로드하고 미니필터가 연결된 볼륨에서 파일을 연다. 같은 CREATE 사전 콜백을 거치는지, 후속 호출이 스택 고갈 없이 완료되는지 확인한다.

### 수정 후 확인한 범위

로컬 x64 Debug에서 ArgusCore와 ArgusKernel을 빌드하고 콜백의 디스어셈블리를 비교했다. 이 빌드의 `FMinifilter`는 `0x228`바이트였다. 매크로 교체 후 함수 진입부의 `sub rsp` 예약량이 `0x398`에서 `0x168`바이트로 줄었고, 풀 할당 전에 수행하던 객체 전체 복사가 사라졌다. 이 수치는 같은 로컬 구성의 수정 전후 값이다. 장애 당시 타입 크기는 `0x3A80`바이트였다. 수정 후 실제 드라이버를 로드해 파일 열기까지 확인한 결과는 아직 기록되지 않았다.
