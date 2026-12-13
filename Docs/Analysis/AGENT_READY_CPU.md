# Agent 조회 스레드가 CPU를 기다리는 동안 실행된 작업

Windows Performance Analyzer(WPA)의 문맥 전환, CPU 샘플, 인터럽트 이벤트를 같은 시간 범위에서 비교해 미니필터 큐의 인출이 멈춘 원인을 살펴봅니다.

[큐 포화 분석](MINIFILTER_QUEUE_SCHEDULING.md) · [스레드별 실행 시간](../../../WPR%20Files/analysis-1212-200656/ready_cpu.csv) · [CPU 샘플 스택](../../../WPR%20Files/analysis-1212-200656/ready_samples.csv) · [심볼을 적용한 드롭 스택](../../../WPR%20Files/analysis-1212-200656/resolved_drops.csv)

## 분석 범위

2026년 12월 12일 20:06:15.326415부터 20:06:16.397116까지(KST) 발생한 드롭 1,613건 중 1,585건은 ArgusAgent.exe(PID 1416)의 조회 스레드(TID 2964)가 실행 준비를 마치고 CPU를 기다릴 때 발생했습니다. 이 글에서는 이 스레드가 **Ready 상태였던 56개 구간**만 집계합니다. 전체 녹화 시간은 79.445초이며, 97.47%는 첫 드롭과 마지막 드롭 사이에서 차지한 대기 시간의 비율입니다.

문맥 전환에서 이전 스레드가 2964이고 상태가 `Ready`인 시각부터 다음에 2964가 실행될 때까지를 첫 드롭과 마지막 드롭 사이로 제한했습니다. 대기 시간은 1,043.613ms, 두 논리 CPU의 합산 시간은 2,087.226ms입니다. 문맥 전환 시각은 µs 단위로 집계했으며 마지막 드롭이 기록된 1µs를 포함했습니다.

## CPU를 배정받은 스레드

| 프로세스 | CPU 0(ms) | CPU 1(ms) | 합계(ms) | 두 CPU에서 차지한 비율 |
| --- | ---: | ---: | ---: | ---: |
| Taskmgr.exe (6448) | 641.449 | 648.424 | 1,289.873 | 61.80% |
| dwm.exe (1116) | 110.660 | 114.134 | 224.794 | 10.77% |
| explorer.exe (4336) | 101.553 | 111.507 | 213.060 | 10.21% |
| svchost.exe (2648) | 59.416 | 70.253 | 129.669 | 6.21% |
| System (4) | 65.282 | 41.432 | 106.714 | 5.11% |

각 CPU의 연속된 `CSwitch` 사이 시간을 해당 스레드에 귀속했습니다. 그 사이 실행된 인터럽트 처리나 가상 CPU가 호스트에서 실행되지 못한 시간도 포함될 수 있습니다. 아래 ISR 및 DPC 시간은 이 표에 더하지 않습니다.

### 작업 관리자의 GPU 성능 카운터 초기화

작업 관리자 스레드 5872 하나가 816.867ms(39.14%)를 차지했습니다. 이 스레드의 CPU 샘플 815개 중 711개에 `WdcGpuMonitor::Initialize`가 있었습니다. 다음은 첫 드롭에서 확인한 호출 순서입니다. 중간 프레임 일부를 생략했습니다.

```text
Taskmgr!WdcGpuMonitor::Initialize
  → AdapterUtilization::CountersGpuAdapterFactory::Init
  → pdh!PdhAddCounterW → PERF_MACHINE::EnumerateCounterSet
  → PERF_MACHINE::EnsureCounterSetStrings
  → advapi32!PerfQueryCounterSetRegistrationInfo → PerflibciLoadString
  → KernelBase!LoadLibraryExW → ntdll!RtlDosSearchPath_Ustr
  → nt!NtQueryAttributesFile → FLTMGR!FltpCreate
  → ArgusKernel!PostCreate → PushAgentRecord → TDebugOperationContainer::Push
```

성능 카운터 문자열을 불러오는 과정에서 파일 경로와 속성을 조회했습니다. 전체 드롭 1,321건에 이 GPU 모니터 초기화 함수가 있었고, 그중 1,293건이 조회 스레드의 Ready 구간과 겹쳤습니다. 이 스택만으로 GPU 장치의 연산 부하를 알 수는 없습니다.

## 문맥 전환을 일으킨 작업과 그 뒤에 실행된 작업

조회 스레드의 실행이 끊긴 56회 중 27회는 `WrDispatchInt`, 26회는 `WrPreempted`, 3회는 `WrQuantumEnd`였습니다. 실행 할당 시간이 끝난 세 구간만 합쳐도 507.485ms입니다. 아래 표는 인출 공백 중 대표 사례입니다. [조회 스레드 복귀 시점의 스택](../../../WPR%20Files/analysis-1212-200656/ready_switch.csv)

| 실행 중단 시각 | 조회 스레드에서 확인한 경로 | 같은 CPU에서 다음에 실행된 스레드 | 실행 공백 |
| --- | --- | --- | ---: |
| 20:06:15.468911 | `FFileLogWorker` → `notify_one` → `NtAlertThreadByThreadId` | Agent 로그 스레드 11724 | 150.041ms |
| 20:06:15.622304 | `EtwWriteTransfer` → `EtwpReserveTraceBuffer` → `KeSetEvent` | System 4816 | 128.931ms |
| 20:06:15.793879 | Cleanup 인출 → `EtwWriteTransfer` → `RtlpWalkFrameChain` → `KiQuantumEnd` | System 11904 | 223.057ms |
| 20:06:16.170899 | Create 레코드 소멸 → `FreePoolBlock` → `KiQuantumEnd` | System 496 | 200.577ms |

스택을 읽을 때는 새로 실행된 TID를 확인합니다. 조회 스레드가 CPU에서 내려간 이벤트에 붙은 스택은 다음 스레드의 것입니다. 조회 스레드가 다시 실행될 때의 스택에서 `KiSwapContext` 아래쪽을 따라가면 중단됐던 호출 경로가 보입니다.

가장 긴 공백에서 다음에 실행된 System 11904의 스택에는 `EtwpLogger`가 있었습니다. 이 스레드가 56개 구간 전체에서 배정받은 시간은 0.121ms입니다. 28회 뒤이어 실행된 System 4816도 합계 5.154ms였습니다. 전환 직후의 스레드 하나에 공백 전체를 귀속하면 대기 원인을 잘못 판단하게 됩니다.

## ETW 스택 수집과 APC

CPU 샘플 1,975개 중 1,891개에서 스택을 확인했습니다. 아래 값은 해당 함수가 한 번 이상 나타난 샘플 수입니다. 같은 샘플에 작업 관리자, ETW, APC가 모두 나타날 수 있습니다.

| 호출 경로 | 샘플 수 | 확인한 작업 |
| --- | ---: | --- |
| `EtwpTraceStackWalk`, `EtwpExpandedStackWalk`, `EtwpExpandStackAndWalkFrameChain` 중 하나 이상 | 894 | ETW 호출 스택 수집 |
| `EtwTracePool` | 399 | 커널 풀 할당 및 해제 추적 |
| `EtwpTraceFltIo` | 280 | 미니필터 I/O 추적 |
| `KiDeliverApc` | 193 | APC 전달 |
| `KiDeliverApc`와 `EtwpApcPoolThunk` | 184 | ETW의 APC 처리 |

20:06:15.337670에 다음 경로가 기록됐습니다.

```text
EtwTracePool → EtwpLogKernelEvent → KeLeaveCriticalRegionThread
  → KiCheckForKernelApcDelivery → KiDeliverApc → EtwpApcPoolThunk
  → EtwpTraceStackWalk → EtwpExpandedStackWalk → RtlWalkFrameChain
  → RtlpLookupFunctionEntryForStackWalks
```

ETW 스택 수집 경로가 보이는 894개 중 464개는 GPU 모니터 초기화 경로에도 해당합니다. 전체 샘플 중 707개는 ETW 함수가 스택에 있고 샘플 시점의 실행 함수가 `RtlpUnwindPrologue`, `RtlpLookupFunctionEntryForStackWalks`, `RtlpxVirtualUnwind`, `RtlpWalkFrameChain` 중 하나였습니다. 계측 자체가 CPU 부하에 기여했다는 근거입니다. 전체 샘플에서 차지하는 비율로 계측을 끈 뒤의 성능 개선 폭을 예측할 수는 없습니다.

## 인터럽트와 락 경합

| 처리 유형 | 관측 건수 | Ready 구간과 겹친 시간 합계 | 한 건의 최대 겹침 |
| --- | ---: | ---: | ---: |
| ISR | 533 | 7.409ms | 2.279ms |
| 일반 DPC | 754 | 29.035ms | 0.764ms |
| 타이머 DPC | 211 | 5.305ms | 0.731ms |

이벤트 종료 시각에서 `ElapsedTime`을 빼 시작 시각을 구했습니다. 같은 CPU에서 중첩된 구간을 한 번씩만 세면 CPU 0은 35.029ms, CPU 1은 6.590ms로 합계 **41.619ms(1.99%)**입니다. 일반 DPC에서는 `Wdf01000!FxInterrupt::_InterruptDpcThunk`가 13.338ms, `storport!RaidpAdapterRedirectDpcRoutine`이 8.366ms였습니다. 최장 ISR은 USBPORT.SYS에서 관측됐습니다. [인터럽트와 DPC별 시간](../../../WPR%20Files/analysis-1212-200656/ready_interrupts.csv)

프로세서 간 인터럽트(IPI) 대기 함수 `KiIpiWaitForRequestBarrier`가 나타난 21개 샘플에는 모두 `MiFlushTbList`가 있었습니다. 주소 변환 캐시를 무효화하는 과정에서 다른 CPU와 동기화한 흔적입니다. 이 표본으로 가상 CPU가 호스트에서 대기한 시간을 환산할 수는 없습니다.

Ready 구간에서 `TryPush`의 `LockWaitUs`가 0보다 큰 경우는 4건이고 최댓값은 313µs입니다. 조회 스레드의 56개 공백은 모두 실행 가능한 상태였습니다. 큐 락을 기다리며 잠든 동작으로 이 공백을 설명할 근거는 부족합니다. 이 결과는 다른 스레드의 모든 락 경합을 배제하지 않습니다.

## 가상화와 계측 비용 구분하기

게스트의 VMware 그래픽 드라이버 `vm3dmp.sys`가 27개 샘플에 나타났습니다. 호스트의 vCPU 실행 대기와 VM exit 시간은 이 ETL에서 확인할 수 없습니다. Windows 스레드의 Ready 시간과 호스트가 vCPU에 실행 기회를 주지 못한 시간은 각각 따로 측정해야 합니다.

1. 같은 파일 부하와 논리 CPU 수를 유지하고 조회 스레드의 우선순위를 고정합니다. 먼저 `CSwitch`와 큐별 누적 카운터를 유지하면서 풀, 미니필터 I/O, Argus 상세 이벤트의 스택 수집을 줄여 비교합니다.
2. 스택 수집 범위만 달리한 실행에서 같은 작업 구간의 `DroppedTotal` 증가량, 최장 Ready 시간, 인출량을 비교합니다. 이후 동일한 기록 설정에서 스레드 우선순위만 바꿉니다.
3. 호스트의 가상 머신 성능 기록과 게스트 시각을 맞춰 vCPU별 실행 대기와 중단 구간의 중첩을 확인합니다. 호스트 기록의 시간 해상도가 낮으면 개별 200ms 공백에 대한 판정은 보류합니다.

[집계 스크립트](../../../WPR%20Files/analysis-1212-200656/ready.py) · [심볼 적용 이벤트](../../../WPR%20Files/analysis-1212-200656/resolved.txt) · [집계 결과](../../../WPR%20Files/analysis-1212-200656/ready_results.txt)
