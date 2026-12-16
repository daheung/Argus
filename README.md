# Argus

Argus는 Windows x64에서 게임 프로세스를 보호하고 시스템 활동을 기록하는 안티치트 프로젝트입니다. 커널 드라이버인 `ArgusKernel`은 접근 요청을 검사하고 이벤트를 수집합니다. 사용자 모드에서 실행되는 `ArgusAgent`는 보호할 게임 인스턴스를 찾아 드라이버에 등록하고, 수집한 이벤트를 로그에 기록합니다.

현재 프로젝트 버전은 **1.6.14**입니다.

## ArgusGUI (Argus Policy Studio)

![Argus Policy Studio의 이벤트 조회 화면](Docs/policy-studio-events.png)

ArgusGUI는 현재 비공개로 개발 중이며, 추후 공개할 예정입니다. 현재 개발 버전에서는 로그를 조회하고 규칙을 편집할 수 있습니다. 편집한 규칙은 아직 Agent나 드라이버에 적용되지 않습니다.

**공개 버전에서 지원할 예정인 기능**

- **로그 확인**: `%ProgramData%\Argus\Agent.bin`에 새로 기록되는 이벤트를 실시간으로 확인하고, 유형과 등급별로 필터링하거나 프로세스 이름과 경로로 검색할 수 있습니다.
- **규칙 확인**: 규칙별 감시 대상과 탐지 조건을 확인할 수 있습니다. 지금까지의 탐지 이력에서 각 이벤트를 어떤 규칙이 탐지했는지도 조회할 수 있도록 지원할 예정입니다.
- **규칙 추가**: 감시할 이벤트 유형과 탐지 조건을 지정해 새 규칙을 목록에 추가할 수 있습니다.
- **그래프 기반 규칙 생성**: 화면에서 조건을 나타내는 노드를 연결해 복잡한 규칙을 만들고 조건 간의 관계를 한눈에 확인할 수 있습니다.

## 실행 환경

- 운영체제는 Windows 10 22H2(빌드 19045) 또는 **Windows 11(권장)**
- **x64 전용** (x86 및 ARM64 미지원)
- 테스트 VM의 Secure Boot는 **비활성화**

현재 Argus의 주 개발 및 검증 환경은 **Windows 11 24H2 x64**입니다.

## 주요 기능

| 기능 | 동작 |
|---|---|
| 게임 프로세스 보호 | Agent는 시작 시 이미 실행 중인 `maruexe.local.exe`를 찾고, 이후에는 프로세스 생성 알림으로 새 인스턴스를 등록합니다. PID와 생성 시각으로 각 보호 대상을 구분합니다. |
| 핸들 접근 제한 | 보호 대상 프로세스나 그 스레드의 핸들을 생성·복제할 때 드라이버가 보호 규칙에 따라 요청 권한을 줄입니다. 프로세스 핸들에서는 프로세스 종료·메모리 쓰기·스레드 생성 권한 등을, 스레드 핸들에서는 스레드 종료·일시 중단·재개·실행 컨텍스트 변경 권한 등을 제거합니다. |
| 프로세스 격리 | 격리 대상으로 등록한 프로세스에 자식 프로세스 생성 제한을 설정하면 드라이버가 해당 프로세스의 자식 생성 요청을 거부합니다. |
| 프로세스 생성 탐지 | 드라이버는 실행 파일 경로와 명령줄을 내장 Sigma 규칙과 대조합니다. 처음 일치한 규칙의 인덱스를 커널 로그에 남기고 생성 이벤트에 탐지 결과를 표시합니다. |
| 이미지 로드 보호 | 드라이버는 이미지 규칙에 일치하는 이미지의 서명 신뢰 수준을 확인합니다. Agent는 시작할 때 모든 프로세스에 적용되는 파일명 테스트 규칙(`MatchFileNameOnly`)을 등록합니다. 드라이버는 폴더와 관계없이 파일명이 `probe_dll.dll`과 일치하면 매핑 해제를 시도합니다. 대소문자는 구분하지 않습니다. |
| 이벤트 수집 및 감사 로그 | 드라이버는 프로세스와 스레드의 생성·종료, 이미지 로드, 핸들 작업, 레지스트리 작업 및 파일 작업을 수집합니다. 서비스 모드에서 Agent는 `%ProgramData%\Argus` 폴더의 `Agent.bin`에 이벤트를, `Agent.log`에 진단 메시지를 기록합니다. |

관련 문제와 해결 과정은 [게임 시작 시 스레드 핸들 권한 축소로 인한 SXS 오류](Docs/Troubleshooting/PROCESS_HANDLE_PROTECTION.md)와 [이미지 매핑 해제 트러블슈팅](Docs/Troubleshooting/IMAGE_VIEW_UNMAP.md)에서 확인할 수 있습니다.

---

## 1. 빌드 및 패키징

### 빌드 도구

- CMake 3.23 이상
- Visual Studio 2022 및 C++ 빌드 도구
- `MSVC v143 - VS 2022 C++ x64/x86 Spectre-mitigated libs (v14.42-17.12)`
- `Windows Driver Kit` (WDK)
- OpenSSL Win64 (테스트 인증서 생성용)
- WiX Toolset 4.0.5 (MSI를 만들 때만 필요)

### 빌드

Visual Studio 2022의 Community, Professional, Enterprise 에디션 모두 같은 `windows-msvc-x64` 프리셋을 사용합니다. CMake가 처음 구성할 때 Visual Studio 2022 설치 경로를 자동으로 선택합니다.

여러 에디션이 설치된 PC에서 특정 설치본을 선택하려면 아래 구성 명령에 `-DCMAKE_GENERATOR_INSTANCE="<Visual Studio 설치 경로>"`를 추가합니다. 기존 빌드 폴더에 다른 에디션이 설정되어 있다면 먼저 `.build/windows-msvc-x64` 폴더의 이름을 바꾼 뒤 다시 구성합니다.

1. `Argus/` 디렉터리에서 CMake 환경을 구성하고 Debug 빌드를 실행합니다.

   ```powershell
   cmake --preset windows-msvc-x64
   cmake --build --preset debug
   ```

   빌드 결과는 `.build/windows-msvc-x64` 아래에 생성됩니다.

2. Release 번들을 생성합니다. CMake 구성 시 `wix.exe`를 찾았다면 번들에 MSI도 포함됩니다.

   ```powershell
   cmake --build --preset release --target ArgusBundle
   ```

   Agent, 설치 도우미, 드라이버 패키지와 테스트 인증서는 `.build/windows-msvc-x64/Bundle/Release`에 모입니다.

3. 번들에 MSI가 없다면 WiX를 설치한 뒤 CMake를 다시 구성하고 MSI를 생성합니다.

   ```powershell
   cmake --preset windows-msvc-x64
   cmake --build --preset release --target ArgusMsi
   ```

   `Argus-1.6.14-x64.msi`는 `.build/windows-msvc-x64/Msi/Release`와 `.build/windows-msvc-x64/Bundle/Release`에 생성됩니다.

---

## 2. 테스트 VM에서 드라이버와 Agent 실행

테스트 대상은 **Windows 10 22H2(빌드 19045) x64와 Windows 11 x64**입니다. 두 OS에서 같은 Release 번들을 사용합니다. [드라이버 INF](Kernel/ArgusKernel.inf)는 Windows 11 24H2(빌드 26100)부터 `Parameters\Instances`에, 이전 버전에서는 `Instances`에 미니필터를 등록합니다. 현재 altitude는 테스트용입니다.

각 테스트 VM에서 아래 절차를 수행합니다. INF로 설치한 `ArgusKernel` 서비스를 시작하면 드라이버가 로드됩니다.

1. 테스트 VM 준비

   앞에서 만든 Release 번들을 테스트 VM으로 복사합니다. 번들에는 `ArgusSetup.exe`, `ArgusAgent.exe`, `ArgusTest.cer`와 `Driver\ArgusKernel.inf`·`.sys`·`.cat`이 포함됩니다.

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

2. 설치 및 서비스 시작

   > MSI를 사용한다면 같은 VM에서 개발용 설치 도우미의 `install` 명령을 함께 실행하지 마십시오. MSI도 드라이버와 Agent 서비스를 수동 시작으로 등록합니다. 드라이버 설치에 재시작이 필요하면 현재 MSI 설치는 실패하고 롤백됩니다.

   개발용 설치 도우미를 사용하는 경우 번들 디렉터리에서 관리자 권한으로 다음 명령을 실행합니다.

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

3. 서비스 상태 및 로그 확인

   관리자 권한 PowerShell에서 드라이버 서비스 상태와 Minifilter 등록 여부를 확인합니다.

   ```powershell
   sc.exe query ArgusKernel
   fltmc filters
   fltmc instances -f ArgusKernel
   sc.exe query ArgusAgent
   Get-Content "$env:ProgramData\Argus\Agent.log" -Tail 50
   ```

   두 서비스가 모두 `RUNNING`인지, `fltmc instances`에 테스트 대상 볼륨이 표시되는지 확인합니다. `Agent.log`에서 이벤트 수집 오류를 확인하고, 수집한 이벤트는 Argus Policy Studio에서 `Agent.bin`을 열어 확인합니다. [Microsoft의 Minifilter 테스트 도구 안내](https://learn.microsoft.com/en-us/windows-hardware/drivers/ifs/development-and-testing-tools)를 참고하십시오.
