# Argus

Argus는 Windows x64 환경에서 동작하는 커널 드라이버와 사용자 모드 Agent로 구성된 안티치트 프로젝트입니다. 커널에서 프로세스, 스레드, 이미지 로드, 레지스트리, 객체 핸들 및 파일 시스템 이벤트를 처리하고, Agent가 보호 대상을 등록하고 알림을 조회해 기록합니다.

전체 실행 흐름은 다음과 같습니다. 이벤트 수집과 알림 조회는 반복되며, 보호 대상 등록은 지정된 프로세스가 생성되었을 때만 수행합니다.

1. **드라이버·서비스 시작** — `ArgusKernel`이 제어 장치와 커널 콜백을 초기화하고 Minifilter 시작을 시도합니다. 그다음 `ArgusAgent` 서비스가 시작됩니다.
2. **Agent 등록** — Agent가 `\\.\Argus` 장치를 열고 등록 IOCTL을 호출합니다. 커널은 요청 프로세스 이름과 서비스 SID를 확인합니다.
3. **이벤트 수집·정책 처리** — 커널 콜백이 프로세스·스레드·이미지·레지스트리·객체 핸들 이벤트를 처리하고, Minifilter가 CREATE 작업을 패시브 모드로 수집합니다. 보호·격리 역할에 따라 일부 핸들 권한을 조정합니다.
4. **알림 조회** — 커널이 이벤트를 종류별 큐에 보관하고, Agent가 IOCTL로 각 큐를 폴링합니다.
5. **보호 대상 등록** — Agent가 `maruexe.local.exe`의 생성 알림을 받으면 PID와 생성 시각을 커널에 등록합니다. 커널은 이후 해당 프로세스를 보호 대상으로 취급합니다.
6. **기록·정리** — Agent가 알림과 큐 유실 건수를 로그에 기록합니다. 커널은 프로세스 종료 시 등록된 참조를 정리하고, Agent는 서비스 중지 시 폴링을 멈추고 장치 핸들을 닫습니다.

현재 Argus의 프로젝트 버전은 **1.5.6**입니다.

## 정책과 규칙 용어

프로세스 규칙의 범위는 `Actor → Target`으로 표기합니다. `P → Any`는 P가 요청자일 때, `Any → P`는 P가 대상일 때, `A → B`는 두 프로세스와 방향이 모두 일치할 때 적용합니다. 실제 제한은 일치한 규칙의 작업 플래그와 콜백의 예외 조건으로 결정합니다.

### Agent에서 프로세스 규칙 등록

서비스 시작 인수로 `sc.exe start ArgusAgent --process-rule <actor> <target> <flags>`를 전달할 수 있습니다. 이 명령은 중지된 서비스를 시작하며, 시작 시 규칙 한 건을 등록한 뒤 통상적인 폴링을 계속합니다. 각 끝점은 소문자 `any` 또는 `PID@CreatedAt`입니다. 생성 시각은 Windows FILETIME의 십진수 값으로, PowerShell에서는 `(Get-Process -Id $pid).StartTime.ToFileTimeUtc()`로 얻습니다. 지정한 프로세스가 종료되면 해당 규칙을 제거합니다.

| 범위 | actor | target | flags 예시(십진수) |
|---|---|---|---|
| A → B | A의 PID@CreatedAt | B의 PID@CreatedAt | 10 (주체·대상 프로세스 핸들 권한 축소 플래그) |
| A → Any | A의 PID@CreatedAt | any | 1 (자식 생성 차단) |
| Any → B | any | B의 PID@CreatedAt | 24 (대상 프로세스·스레드 핸들 권한 축소) |

인증된 Agent는 세 범위를 같은 `IoctlCodeRegisterProcessRule` 요청으로 보냅니다. 주체 플래그 값은 1·2·4, 대상 플래그 값은 8·16이며 필요한 값을 합산합니다. 주체의 스레드 핸들 플래그 4는 등록 가능하지만 해당 콜백의 권한 축소는 아직 미구현입니다. `Any → Any`와 지정하지 않은 쪽의 플래그는 거부합니다. 같은 방향과 끝점으로 다시 등록하면 기존 플래그를 유지하고 `AlreadyRegistered`를 반환합니다. 이 등록 경로는 아래의 Sigma 이벤트 규칙 등록과 별개입니다.

| 구분 | 용어 | 의미 |
|---|---|---|
| 적용 조건 | 주체(Actor), 대상(Target), 행위(Operation) | 누가 어떤 대상에 무슨 작업을 요청했는지 나타냅니다. 한 규칙에서 대상 조건과 행위 조건을 함께 쓸 수 있습니다. |
| 판단 결과 | 탐지 규칙, 접근 규칙 | 탐지 규칙은 이벤트와의 일치 여부를 반환합니다. 접근 규칙은 요청에 적용할 거부·권한 축소 등의 효과를 정의합니다. |
| 공급 방식 | 내장 규칙, 동적 등록 규칙 | 내장 규칙은 빌드 시 드라이버에 포함됩니다. 동적 등록 규칙은 실행 중 Agent가 IOCTL로 규칙 정의를 전달하는 방식입니다. |

현재 프로세스 생성 콜백은 내장 Sigma 탐지 규칙을 순서대로 평가하고, 첫 일치를 찾으면 콜백의 정책 상태를 `AccessBlocked`로 설정합니다. 단일 이벤트 규칙의 동적 등록은 프로토콜과 Agent 송신까지 구현돼 있고 커널 수신·평가는 미구현입니다. 이미 동작하는 보호·격리 **인스턴스 등록** IOCTL은 특정 프로세스를 지정합니다. 격리 등록 시에는 그 인스턴스에 적용할 기존 제약 플래그도 전달합니다.

Graph는 조건식을 표현하고 실행하기 위한 설계입니다. 현재 내장 탐지 규칙은 커널에서 후위식 연산 목록을 직접 평가합니다. [접근 정책 설계](Docs/SECURITY_MANAGER_DESIGN.md) · [Graph 구현 설계](Docs/GRAPH_RUNTIME_DESIGN_DRAFT.md)

---

## 1. System Requirements

### 1.1 Test environment

드라이버 패키지는 테스트 인증서와 테스트 altitude를 사용합니다. 테스트 VM에서 `ArgusTest.cer`를 신뢰하도록 설정해야 드라이버를 로드할 수 있습니다. MSI와 개발용 설치 도우미는 인증서를 자동 등록하지 않습니다. 정식 배포용 서명·설치 절차는 아직 준비되지 않았습니다.

---

## 2. Quick Start

1. `Argus/` 디렉터리에서 CMake 환경을 구성하고 Debug 빌드를 실행합니다.

   ```powershell
   cmake --preset windows-msvc-x64
   cmake --build --preset debug
   ```

   빌드 결과는 `.build/windows-msvc-x64` 아래에 생성됩니다.
</br>
2. Build a Release bundle

   ```powershell
   cmake --build --preset release --target ArgusBundle
   ```

   Agent, 설치 도우미, 드라이버 패키지와 테스트 인증서는 `.build/windows-msvc-x64/Bundle/Release`에 모입니다.
</br>
3. WiX 4.0.5를 설치한 뒤 CMake를 다시 구성하고 Release 빌드를 실행합니다.

   ```powershell
   dotnet tool install wix --version 4.0.5 --tool-path .build/wix4-tools
   cmake --preset windows-msvc-x64
   cmake --build --preset release
   ```

   WiX가 발견되면 Release 빌드에 `ArgusMsi`가 포함됩니다. 생성 경로는 `.build/windows-msvc-x64/Msi/Release/Argus-1.5.6-x64.msi`입니다.

---

## 3. Run the Kernel Driver

Argus 프로젝트는 `.sys` 파일을 직접 실행하지 않고, INF로 설치한 `ArgusKernel` 서비스를 시작해 로드합니다. 현재 [INF 설정 파일](Kernel/ArgusKernel.inf)은 **Windows 11 24H2 이상 x64**를 대상으로 하며 테스트용 altitude를 사용합니다. 다음 절차는 테스트 VM에서 수행합니다.

1. VMWare에서 실행 파일 준비하기

   먼저 Quick Start의 2번에서 만든 Release 번들을 테스트 VM으로 복사합니다. 번들에는 `ArgusSetup.exe`, `ArgusAgent.exe`, `ArgusTest.cer`와 `Driver\ArgusKernel.inf`·`.sys`·`.cat`이 포함됩니다.

   관리자 권한 PowerShell에서 [Windows 테스트 서명 모드](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/the-testsigning-boot-configuration-option)를 켜고 VM을 재시작합니다.

   ```powershell
   bcdedit.exe /set TESTSIGNING ON
   ```

   Secure Boot 정책 때문에 명령이 거부되면 테스트 VM의 Secure Boot 설정을 확인해야 합니다. 테스트 서명 모드 변경은 **재시작 후** 적용됩니다.

   재시작 후 번들 디렉터리에서 테스트 인증서를 로컬 컴퓨터의 신뢰할 수 있는 루트 및 게시자 저장소에 등록합니다. [Microsoft의 테스트 인증서 설치 안내](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/installing-test-certificates)에 따라 인증서가 신뢰되어야 드라이버 패키지 서명을 검증할 수 있습니다.

   ```powershell
   Import-Certificate -FilePath .\ArgusTest.cer -CertStoreLocation Cert:\LocalMachine\Root
   Import-Certificate -FilePath .\ArgusTest.cer -CertStoreLocation Cert:\LocalMachine\TrustedPublisher
   ```

   `ArgusTest.cer`는 공개 인증서입니다. 서명용 개인 키와 `.pfx` 파일은 빌드 환경의 `.build/signing`에 두고 테스트 VM으로 복사하지 않습니다.

2. Install and start

   번들 디렉터리에서 관리자 권한으로 개발용 설치 도우미를 실행합니다.

   ```powershell
   .\ArgusSetup.exe install
   ```

   설치 도우미는 파일을 `%ProgramFiles%\Argus`에 복사하고, `ArgusKernel.inf`를 설치합니다. `ArgusKernel`과 `ArgusAgent`는 모두 수동 시작으로 등록되며 설치 직후에는 중지 상태입니다. `ArgusAgent`는 `ArgusKernel`에 의존합니다.

   설치 도우미가 **`Restart Windows before starting the services`**를 출력하면 먼저 VM을 재시작합니다. 재시작 후 서비스를 조회하고 실행 중이 아니라면 관리자 권한으로 시작합니다.

   ```powershell
   sc.exe query ArgusKernel
   sc.exe query ArgusAgent
   ```

   실행 중이 아닌 서비스가 있다면 다음 명령으로 시작합니다.

   ```powershell
   sc.exe start ArgusKernel
   sc.exe start ArgusAgent
   ```

   `start` 명령은 해당 서비스가 실행 중이 아닐 때만 사용합니다. 드라이버가 이미 설치되어 있다면 `sc.exe start ArgusKernel` 또는 [`fltmc load ArgusKernel`](https://learn.microsoft.com/en-us/windows-hardware/drivers/ifs/loading-and-unloading)로 다시 로드할 수 있습니다.

3. Verify the driver

   관리자 권한 PowerShell에서 드라이버 서비스 상태와 Minifilter 등록 여부를 확인합니다.

   ```powershell
   sc.exe query ArgusKernel
   fltmc filters
   sc.exe query ArgusAgent
   Get-Content "$env:ProgramData\Argus\Agent.log" -Tail 50
   ```

   `ArgusKernel`의 서비스 상태가 `RUNNING`이고 `fltmc filters`에 이름이 표시되면 드라이버가 로드된 것입니다. Agent 로그는 이벤트 조회 경로를 추가로 확인하는 데 사용합니다. 드라이버 로드와 Minifilter 확인에 관한 명령은 [Microsoft의 Minifilter 테스트 도구 안내](https://learn.microsoft.com/en-us/windows-hardware/drivers/ifs/development-and-testing-tools)를 참고하십시오.

   MSI를 사용한다면 같은 VM에서 개발용 설치 도우미의 `install` 명령을 함께 실행하지 마십시오. MSI도 드라이버와 Agent 서비스를 수동 시작으로 등록합니다. 드라이버 설치에 재시작이 필요하면 현재 MSI 설치는 실패하고 롤백됩니다.
