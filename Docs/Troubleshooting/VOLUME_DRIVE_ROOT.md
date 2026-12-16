# 볼륨 등록 후 드라이브 문자 변경이 반영되지 않는 문제

[변경 이력](../../CHANGELOG.md) · [미니필터 시작과 종료](../../Kernel/Private/Minifilter/Minifilter.cpp#L253) · [볼륨 관리 구조체](../../Kernel/Private/Minifilter/Volume/Volume.h#L24) · [볼륨 조회 구현](../../Kernel/Private/Minifilter/Volume/Volume.cpp)

드라이브 문자 없이 등록된 섀도 복사본(Shadow Copy)에 나중에 `X:`를 할당하면 Argus는 언제 새 경로를 알 수 있을까요? 볼륨을 등록할 때 한 번만 조회하면 같은 볼륨을 계속 사용해도 `DriveRoot`는 빈 상태로 남습니다. 반대로 문자를 해제하면 이전 경로가 계속 표시될 수 있습니다.

Argus 1.6.13에서는 초기 등록된 볼륨들이 Mount Manager의 전체 조회 결과를 공유합니다. 이후에는 볼륨 이름 변경 알림을 받은 볼륨의 드라이브 문자만 다시 조회합니다. 1.6.14에서는 장치 이름을 얻지 못했을 때 실패한 단계와 원래의 상태 코드를 기록하고, 조회 도중 제거된 볼륨의 마지막 참조를 어떻게 판정하는지 코드에 명시했습니다.

> **적용 범위**
>
> 현재 [InstanceSetup](../../Kernel/Private/Minifilter/Minifilter.cpp#L161)은 NTFS 볼륨에만 연결됩니다. 여기서 **전체 조회**는 Mount Manager가 반환하는 전체 목록을 읽는다는 뜻입니다. 미니필터가 모든 파일 시스템에 연결되거나 사용자 세션의 네트워크 드라이브까지 수집한다는 뜻은 아닙니다.

## 버전별 변경 사항

| 버전 | 코드에서 달라진 점 | 확인할 동작 |
| --- | --- | --- |
| 1.0.3 | 볼륨마다 작업 항목을 예약하고 전역 DOS 링크를 순회합니다. | 문자열을 할당할 수 없으면 등록에 어떤 영향이 있을까요? |
| 1.6.11 | 경로와 GUID를 읽을 때 `FStringView`를 사용하고 복사가 끝난 뒤 출력값을 교체합니다. | 두 번째 문자열 복사가 실패하면 어떤 값이 남을까요? |
| 1.6.12 | 장치 이름으로 Mount Manager에 질의하고 파티션과 스냅샷 정보를 별도로 기록합니다. | 문자가 없는 볼륨과 조회 실패를 구별할 수 있을까요? |
| 1.6.13 | 공용 워커가 초기 목록을 공유하고 이후에는 알림을 받은 볼륨만 갱신합니다. | 조회 중 다시 알림이 오거나 볼륨이 제거되면 어떻게 될까요? |
| 1.6.14 | 장치 경로 조회 상태를 호출부까지 전달하고 내부 객체의 참조 횟수를 원자 카운터로 관리합니다. | 재시도에도 실패하면 어느 경고가 남고, 누가 마지막 참조를 해제할까요? |

**코드 읽는 법** — [기존 이슈 문서](IMAGE_NOTIFY_DECISION.md)와 같이 관련 구문을 발췌하고 생략한 구간은 `...`, 설명을 위해 추가한 주석은 `/** ... */`로 표시했습니다. 소스 링크는 1.6.14 기준입니다. 1.6.13으로 표시한 발췌의 줄 번호는 `Argus-1.6.13-source.zip`의 `Volume.cpp` 기준입니다. 1.0.3 코드는 Git 커밋 `bca34a4`에서 발췌했습니다. 1.6.11과 1.6.12는 로컬 Git 이력에 별도 커밋이 없어 변경 이력과 당시 실행 로그로 동작을 확인하고, 해당 동작이 남아 있는 **현재 코드**를 함께 제시합니다.

## 원래 설계

### 1.0.3 — 전역 DOS 장치 링크에서 드라이브 문자 찾기

[1.0.3의 초기 구현](../../CHANGELOG.md#L246)에서는 미니필터가 볼륨을 등록할 때 GUID, NT 장치 경로, 파일 시스템 속성을 수집했습니다. 드라이브 문자는 별도 작업 항목(Work Item)에서 전역 DOS 장치 심볼릭 링크의 대상과 장치 이름을 대조해 찾았습니다.

예를 들어 `C:` 링크가 `\Device\HarddiskVolume3`을 가리키면 같은 볼륨에 두 경로를 기록했습니다.

| 필드 | 값 | 용도 |
| --- | --- | --- |
| `DeviceRoot` | `\Device\HarddiskVolume3\` | 커널이 사용하는 NT 장치 경로 |
| `DriveRoot` | `C:\` | 드라이브 문자로 시작하는 경로 |

드라이브 문자가 없어도 볼륨은 등록했습니다. 당시에는 조회할 수 없는 경로를 나타내기 위해 `DriveRoot`에 `Unavailable` 문자열을 저장했습니다.

#### 볼륨 하나에 작업 항목 하나를 예약합니다

`RegisterVolume`은 먼저 표시용 문자열을 할당하고, 배열에 항목을 추가한 뒤 `QueueDriveRootQuery(Instance, Volume)`을 호출했습니다.

`bca34a4` · Volume.cpp:314

```cpp
/** 문자가 결정되기 전에 기본 표시값을 할당합니다. */
if (!VolumeDescriptor.DriveRoot.InitializeWithLength(
	UnavailableDriveRoot, RTL_NUMBER_OF(UnavailableDriveRoot) - 1))
{
	...
	return STATUS_INSUFFICIENT_RESOURCES;
}
```

`Unavailable`은 단순한 로그 표시값이었지만, 할당 실패 시 함수가 여기서 반환되므로 해당 볼륨은 등록되지 않았습니다. 현재 [LogVolumeEvent](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L475)는 빈 문자열을 출력할 때만 `<unavailable>`로 표시합니다.

`bca34a4` · Volume.cpp:374

```cpp
NTSTATUS Status = FltObjectReference(Query->Volume);
if (NT_SUCCESS(Status))
{
	/** 각 인스턴스의 작업 항목에 해당 볼륨의 조회 컨텍스트를 전달합니다. */
	Status = FltQueueGenericWorkItem(WorkItem, Instance,
		DriveRootQueryWorker, DelayedWorkQueue, Query);
	if (!NT_SUCCESS(Status))
	{
		FltObjectDereference(Query->Volume);
	}
}
```

#### 링크가 가리키는 장치 이름을 비교합니다

`bca34a4` · Volume.cpp:122

```cpp
WCHAR LinkNameBuffer[] = L"\\DosDevices\\Global\\A:";
constexpr ULONG LetterIndex = RTL_NUMBER_OF(LinkNameBuffer) - 3;
...
for (WCHAR Letter = L'A'; Letter <= L'Z'; ++Letter)
{
	LinkNameBuffer[LetterIndex] = Letter;
	...
	HANDLE LinkHandle = nullptr;
	const NTSTATUS OpenStatus = ZwOpenSymbolicLinkObject(&LinkHandle, SYMBOLIC_LINK_QUERY, &Attributes);
	if (!NT_SUCCESS(OpenStatus))
	{
		continue;
	}
	...
	UNICODE_STRING Target{};
	Target.Buffer = TargetBuffer;
	Target.MaximumLength = TargetBytes;
	const NTSTATUS QueryStatus = ZwQuerySymbolicLinkObject(LinkHandle, &Target, nullptr);
	...
	ZwClose(LinkHandle);

	/** 링크 대상과 현재 볼륨의 장치 이름을 대소문자 구분 없이 비교합니다. */
	const bool bIsTargetVolume = RtlEqualUnicodeString(&Target, DeviceName, TRUE);
	if (!NT_SUCCESS(QueryStatus) || !bIsTargetVolume)
	{
		continue;
	}

	const WCHAR Root[4]{ Letter, L':', L'\\', L'\0' };
	Status = OutDriveRoot.InitializeWithLength(Root, 3)
		? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;

	break;
}
```

`E:`가 처음 일치하는 문자라면 A부터 E까지 최대 다섯 번 링크 열기를 시도합니다. 일치하는 링크가 없으면 Z까지 진행합니다. 링크 열기 실패와 다른 장치를 가리키는 경우가 모두 `continue`로 이어지므로, 최종 `STATUS_NOT_FOUND`만으로 모든 링크를 정상적으로 검사했는지는 알 수 없었습니다.

> **이전 소스 확인**  
> Argus 저장소에서 `git show bca34a4:Kernel/Private/Minifilter/Volume/Volume.cpp`로 전체 구현을 볼 수 있습니다. 1.4.8의 `9f53d0b`에서는 이 파일의 미사용 인자 매크로 두 곳만 바뀌었습니다. 1.6.10의 `b3490b2`까지 링크 조회 방식은 유지됐습니다.

### 1.6.11 — 문자열을 읽는 시점과 복사 결과를 반영하는 시점 분리하기

[1.6.11 변경 이력](../../CHANGELOG.md#L19)에는 GUID와 경로 조회에 `FStringView`를 사용한 변경과 복사 실패 시 출력값을 유지한 변경이 함께 기록되어 있습니다.

#### GUID의 시작과 끝 찾기

초기 `CaptureGuid`는 버퍼를 한 글자씩 이동하며 38자 구간의 양 끝이 중괄호인지 검사했습니다.

`bca34a4` · Volume.cpp:254

```cpp
const USHORT CharacterCount = Name.Length / sizeof(WCHAR);
Status = STATUS_INVALID_PARAMETER;
for (USHORT Index = 0; Index + GuidTextChars <= CharacterCount; ++Index)
{
	if (Buffer[Index] != L'{' || Buffer[Index + GuidTextChars - 1] != L'}')
	{
		continue;
	}
	...
	break;
}
```

현재 구현은 `UNICODE_STRING`의 길이로 뷰를 만들고 첫 여는 괄호와 마지막 닫는 괄호 사이의 길이를 확인합니다.

[Volume.cpp:558](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L558)

```cpp
const FStringView NameView(&Name);
int64 StartIndex = INDEX_NONE;
int64 EndIndex   = INDEX_NONE;
const bool bStartFound  = NameView.FindChar(L'{', StartIndex);
const bool bEndFound    = NameView.FindLastChar(L'}', EndIndex);
const bool bIsValidGuid = bStartFound && bEndFound && (EndIndex - StartIndex + 1 == GuidTextChars);

Status = STATUS_INVALID_PARAMETER;
if (bIsValidGuid)
{
	UNICODE_STRING GuidText{};
	GuidText.Buffer = Buffer + StartIndex;
	GuidText.Length = GuidTextChars * sizeof(WCHAR);
	GuidText.MaximumLength = GuidText.Length;

	GUID Guid{};
	/** 괄호와 길이가 맞더라도 실제 GUID 변환에 성공해야 합니다. */
	Status = RtlGUIDFromString(&GuidText, &Guid);
	...
}
```

Argus 1.4.8에서는 문자열을 읽거나 검색할 때 임시 `FString`을 만들면서 발생하는 메모리 할당과 복사를 줄이기 위해 [FStringView](../API/Containers/FStringView.md)를 도입했습니다. 1.6.11에서는 `CaptureGuid`에도 이 방식을 적용했습니다. 

기존 `for`문에서 중괄호 위치를 직접 검사하던 코드를 `FStringView`의 `FindChar`와 `FindLastChar` 호출로 바꿔, 볼륨 이름 버퍼에서 GUID 구간을 바로 찾습니다.

예를 들어 `\??\Volume{…}\`에서 `StartIndex`는 여는 괄호를 가리킵니다. 뷰의 인덱스는 문자 단위이고 `UNICODE_STRING.Length`는 바이트 단위이므로 `sizeof(WCHAR)`를 곱합니다. 이 뷰는 버퍼를 소유하지 않습니다. 버퍼 해제 후에도 사용하는 값은 변환된 GUID입니다.

#### 두 번째 경로 복사가 실패하는 경우

초기 `CloneVolumeDescriptor`는 대상의 필드를 직접 변경했습니다. `DeviceRoot` 복사가 성공한 뒤 `DriveRoot` 할당이 실패하면 함수가 `false`를 반환해도 대상에는 일부 변경이 남습니다.

`bca34a4` · Volume.cpp:169

```cpp
Destination.VolumeContext = Source.VolumeContext;
Destination.Identity      = Source.Identity;
...
const bool bDeviceRootInitSucceed = Destination.DeviceRoot.InitializeWithLength(*Source.DeviceRoot, Source.DeviceRoot.Len());
if (Source.DeviceRoot.Len() != 0 && !bDeviceRootInitSucceed)
{
	return false;
}

/** 이 위치에서 실패하면 앞서 기록한 필드는 그대로 남습니다. */
const bool bDriveRootInitSucceed = Destination.DriveRoot.InitializeWithLength(*Source.DriveRoot, Source.DriveRoot.Len());
if (Source.DriveRoot.Len() != 0 && !bDriveRootInitSucceed)
{
	return false;
}
```

당시에도 `GetVolumeDescriptor`는 지역 변수 `Snapshot`으로 복사한 뒤 성공한 경우에만 외부 출력값을 교체했습니다(`bca34a4`, 553~575행). 달라진 점은 이제 **복사 함수 자체**도 이 조건을 지킨다는 것입니다.

[Volume.cpp:420](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L420)

```cpp
bool CloneVolumeDescriptor(const FMinifilterVolumeDescriptor& Source, FMinifilterVolumeDescriptor& Destination) noexcept
{
	FMinifilterVolumeDescriptor Temp{};

	if (Source.DeviceRoot.Len() != 0)
	{
		const bool bDeviceRootInitSucceed = Temp.DeviceRoot.InitializeWithLength(*Source.DeviceRoot, Source.DeviceRoot.Len());
		if (!bDeviceRootInitSucceed)
		{
			return false;
		}
	}

	if (Source.DriveRoot.Len() != 0)
	{
		const bool bDriveRootInitSucceed = Temp.DriveRoot.InitializeWithLength(*Source.DriveRoot, Source.DriveRoot.Len());
		if (!bDriveRootInitSucceed)
		{
			return false;
		}
	}
	...
	/** 문자열과 나머지 필드를 준비한 후에만 대상을 교체합니다. */
	Destination = MoveTemp(Temp);

	return true;
}
```

원본의 경로가 비어 있을 때도 차이가 있습니다. 기본 생성된 `Temp`의 빈 문자열이 대상에 들어가므로, 재사용한 대상의 이전 경로가 남지 않습니다.

### 1.6.12 — 장치 이름으로 Mount Manager에 질의하기

[1.6.12](../../CHANGELOG.md#L14)에서는 볼륨별 작업 항목이 `FltGetVolumeName`으로 장치 이름을 얻은 뒤, 이를 검색 조건으로 지정해 `IOCTL_MOUNTMGR_QUERY_POINTS`를 보냈습니다. 반환된 심볼릭 링크 중 `MOUNTMGR_IS_DRIVE_LETTER`를 만족하는 항목에서 문자를 선택했습니다.

특정 볼륨을 조회할 때는 이 방식이 간단합니다. Mount Manager가 이미 대상 장치로 결과를 좁혀 주므로, 다른 볼륨의 문자가 섞일 일이 없고 출력 버퍼도 해당 장치의 결과만 담으면 됩니다.

#### 장치 이름을 입력 버퍼에 추가합니다

현재의 [QueryMountPoints](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L205)에서도 이름이 있는 분기가 이 요청 형식을 사용합니다. 빈 이름을 허용하는 분기는 1.6.13의 전체 조회에서 사용합니다.

[Volume.cpp:221](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L221)

```cpp
const USHORT NameBytes = static_cast<USHORT>(DeviceName.Len() * sizeof(WCHAR));
const ULONG InputBytes = sizeof(MOUNTMGR_MOUNT_POINT) + NameBytes;
...
auto* Request = reinterpret_cast<PMOUNTMGR_MOUNT_POINT>(Input.GetData());
ConstructItem<MOUNTMGR_MOUNT_POINT>(Request);

if (NameBytes != 0)
{
	/** 오프셋은 입력 버퍼 시작점 기준이고 길이는 바이트 단위입니다. */
	Request->DeviceNameOffset = sizeof(MOUNTMGR_MOUNT_POINT);
	Request->DeviceNameLength = NameBytes;
	RtlCopyMemory(Input.GetData() + Request->DeviceNameOffset, DeviceName.GetData(), NameBytes);
}
```

예를 들어 `\Device\HarddiskVolume3`은 23자입니다. `DeviceNameLength`는 끝의 널 문자를 제외한 46바이트이고, 장치 이름은 고정 크기 구조체 바로 뒤에서 시작합니다. 입력 버퍼를 넘길 때는 구조체와 이름 길이를 합한 `InputBytes`를 사용합니다.

#### 파티션과 스냅샷 결과를 별도로 저장합니다

[Volume.cpp:610](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L610)

```cpp
BOOLEAN IsSnapshot = FALSE;
const NTSTATUS SnapshotStatus = FltIsVolumeSnapshot(Volume, &IsSnapshot);
VolumeDescriptor.bSnapshotAvailable = NT_SUCCESS(SnapshotStatus);
VolumeDescriptor.bIsSnapshot = VolumeDescriptor.bSnapshotAvailable && IsSnapshot != FALSE;
```

[Volume.cpp:830](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L830)

```cpp
PARTITION_INFORMATION_EX Partition{};
const NTSTATUS Status = QueryPartitionInformation(Entry.VolumeContext, Partition);
if (NT_SUCCESS(Status))
{
	KeEnterCriticalRegion();
	ExAcquirePushLockExclusive(&VolumesLock);
	...
	if (Entry.bAttached)
	{
		Entry.PartitionStyle = Partition.PartitionStyle;
		Entry.PartitionType = ClassifyPartition(Partition);
		Entry.bPartitionAvailable = true;
	}

	ExReleasePushLockExclusive(&VolumesLock);
	KeLeaveCriticalRegion();
}
else if (Status != STATUS_INVALID_DEVICE_REQUEST && Status != STATUS_NOT_SUPPORTED)
{
	ARGUS_LOG(LogVolume, Warning, "Partition query failed Volume=%p Status=0x%08X",
		Entry.VolumeContext, static_cast<unsigned int>(Status));
}
```

`bIsSnapshot == false`만 확인하면 일반 볼륨과 스냅샷 여부 조회에 실패한 볼륨을 구분할 수 없습니다. 먼저 `bSnapshotAvailable`을 확인해야 합니다. 마찬가지로 파티션 조회가 실패하면 기본값인 `PARTITION_STYLE_RAW`를 실제 조회 결과로 해석하지 않습니다. 1.6.12 로그에서는 미지원 파티션 요청도 경고로 기록했습니다. 위 코드의 두 미지원 상태를 제외하는 처리는 현재 구현입니다.

## 문제점

### 등록 시점과 문자 할당 시점이 다릅니다

다음 예시는 드라이브 문자가 없는 섀도 복사본을 로컬 드라이브로 노출한 뒤 다시 해제하는 과정입니다. 드라이브 문자만 바뀌면 볼륨은 계속 연결된 상태이므로 `InstanceSetup`이 다시 호출된다는 보장이 없습니다.

| 시점 | Windows에서 보이는 문자 | 등록 시 한 번만 조회한 경우 | 변경 알림 후 다시 조회한 경우 |
| --- | --- | --- | --- |
| 섀도 복사본 등록 | 없음 | 비어 있음 | 비어 있음 |
| 로컬 드라이브로 노출 | `X:` | 비어 있음 | `X:\` |
| 드라이브 문자 변경 | `Y:` | 비어 있음 | `Y:\` |
| 드라이브 문자 해제 | 없음 | 비어 있음 | 비어 있음 |

> **참고**
>
> VSS는 섀도 복사본을 드라이브 문자, 탑재 폴더 또는 공유로 노출할 수 있습니다. 이 중 드라이브 문자로 노출한 경우만 `DriveRoot`에 해당합니다. 자세한 내용은 [IVssBackupComponents::ExposeSnapshot](https://learn.microsoft.com/en-us/windows/win32/api/vsbackup/nf-vsbackup-ivssbackupcomponents-exposesnapshot)을 참고하세요.

### 파티션 정보만으로 드라이브 문자를 판단할 수 없습니다

1.6.12 실행 로그에서 같은 섀도 복사본에 대해 다음 두 경고가 연이어 나타났습니다. 아래는 시간과 볼륨 주소를 생략한 발췌입니다.

```text
LogVolume: Warning: Partition query failed ... status=0xC0000010
LogVolume: Warning: Drive root query failed ... stage=mount_manager status=0xC000000D
```

| 조회 | 로그가 알려 주는 사실 | 처리 기준 |
| --- | --- | --- |
| 파티션 정보 | `STATUS_INVALID_DEVICE_REQUEST`로 요청을 처리하지 못했습니다. | 파티션 정보는 미확인 상태로 두고 문자 조회를 계속합니다. |
| Mount Manager | `STATUS_INVALID_PARAMETER`가 반환되었습니다. | 장치가 등록 목록에 없거나 입력 버퍼에 문제가 있을 수 있으므로 이 값만으로 문자 해제를 확정하지 않습니다. |

[파티션 조회](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L342)는 디스크에 파티션 정보를 요청합니다. [드라이브 문자 조회](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L205)는 Mount Manager에 장치와 이름의 연결을 요청합니다. 두 결과는 독립적입니다. 복구 파티션에 문자가 없을 수 있고, 반대로 파티션 정보를 제공하지 않는 섀도 복사본에도 문자가 있을 수 있습니다.

### 초기 등록과 단일 변경에 필요한 조회 범위가 다릅니다

초기에 볼륨 10개가 등록되면 기존 구조에서는 작업 항목 10개가 각각 Mount Manager를 엽니다. 각 작업 항목에서 검색 조건만 비우면 동일한 전체 목록을 10번 읽게 됩니다. 반대로 문자 하나가 바뀔 때마다 전체 목록을 읽으면 변경되지 않은 장치의 정보도 매번 가져옵니다.

그래서 초기 등록에서는 **한 번 읽은 목록을 여러 볼륨이 공유**하고, 변경 시에는 **알림이 가리키는 장치 이름으로 개별 조회**하도록 작업 단위를 바꿨습니다.

## 1.6.13 — 초기 전체 조회와 볼륨별 갱신

```mermaid
flowchart TD
    A["볼륨 등록"] --> B["SetupVolume · 알림 등록과 파티션 조회"]
    B --> C{"초기 전체 조회 전인가요?"}
    C -->|예| D["InitialLookup · 전체 목록 공유"]
    C -->|아니요| E["IndividualLookup · 장치 이름으로 조회"]
    F["VolumeNameChanged"] --> G["bRefreshPending 설정"]
    G --> H["변경된 장치만 조회"]
    D --> I["문자 선택 결과에 따라 DriveRoot 갱신"]
    E --> I
    H --> I
```

### 1. 초기 등록을 모으고 알림을 먼저 등록합니다

[RegisterVolume](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L589)은 볼륨의 기본 정보를 수집하고 관리 배열에 추가합니다. `FltStartFiltering`이 반환되기 전에 등록된 볼륨은 `ActiveFilter`가 설정될 때까지 대기합니다. 필터 시작에 성공하면 [StartDriveRootQueries](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L676)가 공용 워커를 예약합니다.

[Volume.cpp:707](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L707)

```cpp
if (!ActiveFilter || bWorkerQueued || Volumes.Num() == 0)
{
	return;
}

/** 기존 Instance 대신 ActiveFilter에 공용 작업 항목을 연결합니다. */
PFLT_GENERIC_WORKITEM WorkItem = FltAllocateGenericWorkItem();
const NTSTATUS Status = WorkItem
	? FltQueueGenericWorkItem(WorkItem, ActiveFilter, DriveRootQueryWorker, DelayedWorkQueue, this)
	: STATUS_INSUFFICIENT_RESOURCES;
if (NT_SUCCESS(Status))
{
	bWorkerQueued = true;
}
```

`bWorkerQueued`는 대기 중이거나 실행 중인 워커가 있는지를 나타냅니다. 워커가 작업을 찾지 못했을 때 같은 `VolumesLock` 안에서 이 값을 해제하므로, 콜백은 기존 워커에 작업을 남기거나 새 워커를 예약할 수 있습니다.

[SetupVolume](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L774)은 필요하면 장치 경로를 다시 얻고, 각 볼륨에 `EventCategoryTargetDeviceChange` 알림을 등록합니다. 이후 파티션을 조회합니다. **문자를 읽기 전에 알림을 등록**하므로, 최초 조회 도중 이름이 바뀌면 후속 조회를 요청할 수 있습니다.

[Volume.cpp:807](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L807)

```cpp
PFILE_OBJECT File = nullptr;
PDEVICE_OBJECT Device = nullptr;
NTSTATUS Status = IoGetDeviceObjectPointer(&Name, FILE_READ_ATTRIBUTES, &File, &Device);
if (NT_SUCCESS(Status))
{
	PVOID Registration = nullptr;
	/** 콜백에서 대상을 바로 찾도록 현재 항목의 주소를 전달합니다. */
	Status = IoRegisterPlugPlayNotification(EventCategoryTargetDeviceChange, 0, File, NotificationDriver, VolumeNameChanged, &Entry, &Registration);

	// The callback only uses its stable context, never the file object.
	ObDereferenceObject(File);

	if (NT_SUCCESS(Status))
	{
		Entry.Notification = Registration;
	}
}
```

워커는 `Setup` 항목을 고를 때 다음 조회 방식을 정합니다. 최초 전체 조회를 시작하는 경계는 `FltStartFiltering`의 반환 시각과 다릅니다. 워커가 더 이상 `Setup` 항목을 찾지 못해 `bInitialQueryPending`을 내리는 시점이 경계입니다.

[Volume.cpp:876](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L876)

```cpp
for (int32 Index = 0; Index < Owner->Volumes.Num(); ++Index)
{
	auto* Candidate = Owner->Volumes[Index];
	if (Candidate->State == EState::Setup)
	{
		Entry  = Candidate;
		bSetup = true;
		Entry->State = Owner->bInitialQueryPending ? EState::InitialLookup : EState::IndividualLookup;
		break;
	}
	...
}
if (!Entry && Owner->bInitialQueryPending && Owner->Volumes.Num() != 0)
{
	Owner->bInitialQueryPending = false;
	bReadAll = true;
}
```

전체 조회가 진행되는 동안 등록된 볼륨은 `IndividualLookup`으로 넘어갑니다. 이 시점에는 이미 읽기 시작한 목록에 새 볼륨이 포함된다는 보장이 없기 때문입니다.

### 2. 전체 목록을 드라이브 문자별로 정리합니다

초기 설정을 마친 [DriveRootQueryWorker](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L855)는 빈 장치 이름을 전달합니다.

```cpp
const NTSTATUS Status = QueryMountPoints(FStringView{}, InitialPoints);
```

[QueryMountPoints](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L205)는 검색 조건이 비어 있는 `MOUNTMGR_MOUNT_POINT` 구조체를 전달합니다. [IOCTL_MOUNTMGR_QUERY_POINTS](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/mountmgr/ni-mountmgr-ioctl_mountmgr_query_points)는 이 경우 전체 목록을 반환합니다. 출력 버퍼가 부족하면 크기를 늘려 다시 요청할 수 있으므로 논리적인 전체 조회 한 번에 여러 번의 IOCTL 호출이 발생할 수 있습니다.

[IndexDriveLetters](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L113)는 응답의 길이와 오프셋을 검사하고 A부터 Z까지 26개 슬롯에 장치 이름을 연결합니다. 다음은 예시입니다.

| Mount Manager 심볼릭 링크 | 장치 이름 | 저장 위치 |
| --- | --- | --- |
| `\DosDevices\C:` | `\Device\HarddiskVolume3` | `Devices[2]` |
| `\DosDevices\E:` | `\Device\HarddiskVolume6` | `Devices[4]` |
| `\DosDevices\X:` | `\Device\HarddiskVolumeShadowCopy10` | `Devices[23]` |
| `\??\Volume{…}` | `\Device\HarddiskVolume4` | 드라이브 문자가 아니므로 제외 |

각 슬롯은 원본 응답 버퍼를 가리키는 [FStringView](../API/Containers/FStringView.md)입니다. 워커가 종료되면 버퍼도 사라지므로 볼륨에는 최종 선택한 `C:\` 같은 경로만 소유 문자열로 저장합니다. 같은 장치에 여러 문자가 있으면 [SelectMountManagerDriveRoot](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L174)가 알파벳순으로 첫 문자를 선택합니다.

[Volume.cpp:144](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L144)

```cpp
const bool bIsDriveLetter = MOUNTMGR_IS_DRIVE_LETTER(&SymbolicLinkName);
if (bIsDriveLetter)
{
	const ULONG DeviceOffset = Point.DeviceNameOffset;
	const USHORT DeviceLength = Point.DeviceNameLength;
	/** 장치 이름이 헤더를 가리키거나 응답 버퍼를 벗어나면 사용하지 않습니다. */
	if (DeviceLength == 0 || DeviceOffset < NamesOffset || DeviceOffset > Points->Size ||
		DeviceLength > Points->Size - DeviceOffset || DeviceOffset % sizeof(WCHAR) != 0 ||
		DeviceLength % sizeof(WCHAR) != 0)
	{
		return STATUS_INVALID_BUFFER_SIZE;
	}

	const auto* Name = reinterpret_cast<const WCHAR*>(reinterpret_cast<const UCHAR*>(Points) + DeviceOffset);
	/** 드라이브 문자 형식을 통과한 링크에서만 A~Z 인덱스를 계산합니다. */
	const ULONG IndexOfLetter = SymbolicLinkName.Buffer[12] - L'A';
	Result.Devices[IndexOfLetter] = FStringView(Name, DeviceLength / sizeof(WCHAR));
}
```

#### 왜 장치 이름을 한 번 더 비교하나요?

1.6.12의 개별 응답에는 요청한 장치의 링크만 들어 있었습니다. 전체 목록에 같은 선택 방식을 적용하면 `HarddiskVolume6`의 경로를 찾을 때 앞에 있는 `C:`를 선택할 수 있습니다. 현재 코드는 문자 순서로 슬롯을 읽되 장치 이름이 일치할 때만 반환합니다.

[Volume.cpp:182](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L182)

```cpp
for (ULONG Index = 0; Index < RTL_NUMBER_OF(Points.Devices); ++Index)
{
	if (Points.Devices[Index].Equals(DeviceName, ESearchCase::IgnoreCase))
	{
		const WCHAR Root[]{ static_cast<WCHAR>(L'A' + Index), L':', L'\\', L'\0' };
		return OutDriveRoot.InitializeWithLength(Root, 3) ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
	}
}
return STATUS_NOT_FOUND;
```

위 표에서 `HarddiskVolume6`을 찾으면 `Devices[2]`의 장치 이름이 달라 건너뛰고 `Devices[4]`에서 `E:\`를 만듭니다. 비교에 사용하는 장치 이름은 [워커에서 마지막 역슬래시를 제거한 뷰](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L949)입니다.

### 3. 변경된 볼륨만 다시 조회합니다

[VolumeNameChanged](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L732)는 `GUID_IO_VOLUME_NAME_CHANGE`를 받으면 등록 시 전달한 볼륨의 `bRefreshPending`을 설정합니다. 콜백에서 Mount Manager에 직접 질의하지 않습니다. 이미 워커가 실행 중이면 다음 반복에서 요청을 처리합니다.

[Volume.cpp:732](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L732)

```cpp
NTSTATUS NTAPI FMinifilterVolumeContext::VolumeNameChanged(PVOID Notification, PVOID Context) noexcept
{
	const auto* Event = static_cast<const PLUGPLAY_NOTIFICATION_HEADER*>(Notification);
	if (!IsEqualGUID(Event->Event, GUID_IO_VOLUME_NAME_CHANGE))
	{
		return STATUS_SUCCESS;
	}

	auto* Entry = static_cast<FMinifilterVolumeInternal*>(Context);
	auto* Owner = Entry->Owner;
	KeEnterCriticalRegion();
	ExAcquirePushLockExclusive(&Owner->VolumesLock);

	if (Entry->bAttached)
	{
		/** 콜백에서는 변경 사실만 기록하고 실제 질의는 워커로 넘깁니다. */
		Entry->bRefreshPending = true;
		Owner->QueueDriveRootQueryLocked();
	}

	ExReleasePushLockExclusive(&Owner->VolumesLock);
	KeLeaveCriticalRegion();
	return STATUS_SUCCESS;
}
```

| 상황 | 워커가 사용하는 데이터 |
| --- | --- |
| 초기 등록된 볼륨 | 공용 `InitialPoints` |
| 초기 목록 조회 실패 | 각 볼륨의 장치 이름으로 개별 조회 |
| 최초 전체 조회 이후 등록된 볼륨 | 새 볼륨의 장치 이름으로 개별 조회 |
| 이름 변경 알림 수신 | 해당 볼륨의 장치 이름으로 개별 조회 |

워커는 개별 조회를 시작할 때 대기 플래그를 지웁니다. 조회 도중 다시 알림이 오면 플래그가 다시 설정되어 다음 반복에서 최신 연결 상태를 읽습니다.

[Volume.cpp:886](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L886)

```cpp
if (!Owner->bInitialQueryPending && (Candidate->State != EState::Ready || Candidate->bRefreshPending))
{
	Entry = Candidate;
	bRegistered = Entry->State != EState::Ready;
	bUseInitial = Entry->State == EState::InitialLookup;
	Entry->State = EState::Ready;
	...
	/** 초기 목록을 적용할 때에는 이미 도착한 변경 알림을 소비하지 않습니다. */
	if (!bUseInitial)
	{
		Entry->bRefreshPending = false;
	}
	break;
}
```

예를 들어 워커가 `X:`를 포함한 초기 목록을 읽은 직후 문자가 `Y:`로 바뀌었다고 가정합니다. 콜백은 `bRefreshPending`을 설정합니다. 워커가 이전 목록의 `X:`를 먼저 기록하더라도 `bUseInitial`이 참이므로 플래그는 남습니다. 다음 반복에서 해당 장치만 다시 조회해 `Y:`를 반영합니다. 같은 조회를 기다리는 동안 알림이 여러 번 오면 최종 연결 상태를 한 번 읽습니다.

> **왜 EpicNumber를 저장하지 않나요?**
>
> [IOCTL_MOUNTMGR_CHANGE_NOTIFY](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/mountmgr/ni-mountmgr-ioctl_mountmgr_change_notify)의 `EpicNumber`는 Mount Manager 데이터베이스가 변경됐는지 알려 줍니다. 어떤 볼륨이 바뀌었는지는 따로 확인해야 합니다. Argus는 볼륨별 PnP 등록 컨텍스트로 대상을 식별하므로 전역 변경 번호를 관리하지 않습니다.

### 4. 문자 해제와 조회 실패를 구분합니다

[ResolveDriveRoot](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L305)의 `bResolved`는 기존 경로를 교체할 수 있는지를 나타냅니다. 같은 `STATUS_NOT_FOUND`라도 어디서 반환했는지에 따라 결과가 달라집니다.

[Volume.cpp:307](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L307)

```cpp
bResolved = false;
if (DeviceName.IsEmpty())
{
	return STATUS_OBJECT_NAME_NOT_FOUND;
}

FMountPoints LocalPoints{};
if (!InitialPoints)
{
	const NTSTATUS Status = QueryMountPoints(DeviceName, LocalPoints);
	/** 질의 자체가 실패했다면 기존 경로를 유지합니다. */
	if (!NT_SUCCESS(Status))
	{
		return Status;
	}
	InitialPoints = &LocalPoints;
}

const NTSTATUS Status = SelectMountManagerDriveRoot(*InitialPoints, DeviceName, OutDriveRoot);
// Only a completed lookup can establish that the previous letter is gone.
/** 목록에서 일치하는 문자가 없었던 경우에만 빈 경로를 반영합니다. */
bResolved = NT_SUCCESS(Status) || Status == STATUS_NOT_FOUND;
return Status;
```

기존 값이 `X:\`인 볼륨을 예로 들어 보겠습니다.

| 결과 | `bResolved` | 갱신 후 `DriveRoot` |
| --- | --- | --- |
| 목록에서 같은 장치의 `Y:`를 찾음 | `true` | `Y:\` |
| 목록을 정상적으로 읽었으나 일치하는 문자가 없음 | `true` | 빈 문자열 |
| 장치 이름을 얻지 못했거나 IOCTL 또는 메모리 할당에 실패함 | `false` | 기존 `X:\` 유지 |

[Volume.cpp:967](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L967)

```cpp
bAttached = Entry->bAttached;
if (bAttached)
{
	if (bResolved)
	{
		...
		/** 새 경로가 비어 있으면 이 교환으로 이전 문자가 제거됩니다. */
		FString<EPoolType::NonPaged>::Swap(Entry->DriveRoot, DriveRoot);
	}
	bLog = CloneVolumeDescriptor(*Entry, Snapshot);
}
```

`CloneVolumeDescriptor`는 교환이 끝난 뒤 로그용 복사본을 만듭니다. 따라서 `Log snapshot incomplete`가 발생해도 이미 반영한 경로는 유지됩니다. 이 로그에서 말하는 스냅샷은 로그 출력용 복사본입니다. VSS의 섀도 복사본 여부는 `bIsSnapshot`에 별도로 기록합니다.

> **주의**
>
> 조회 자체가 실패하면 마지막으로 확인한 값이 남습니다. 특히 장치가 Mount Manager 목록에서 사라져 개별 질의가 `STATUS_INVALID_PARAMETER`로 끝나면 이전 문자가 남을 수 있습니다. 로그의 `DriveRoot`만으로 최신 상태를 판단하지 말고 같은 볼륨의 조회 경고도 확인하세요.

### 5. 볼륨 정보의 수명

[Volume.h](../../Kernel/Private/Minifilter/Volume/Volume.h#L24)의 `FMinifilterVolumeInternal`은 [FMinifilterVolumeDescriptor](../../Kernel/Private/Minifilter/Descriptor/ObjectDescriptor.h#L19)에 알림 등록 정보, 참조 횟수와 작업 상태를 추가합니다. 배열에는 내부 객체의 포인터를 저장합니다. 배열의 크기가 바뀌어도 PnP 콜백에 전달한 주소가 유지됩니다.

- **읽기** — [GetVolumeDescriptor](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L1080)는 공유 잠금 안에서 두 경로를 복사합니다. 복사가 성공한 경우에만 호출자의 출력값을 교체합니다. 복사본의 `VolumeContext`는 별도의 Filter Manager 참조를 소유하지 않습니다.
- **갱신** — 워커는 잠금을 풀고 장치에 질의합니다. 결과를 반영할 때 다시 잠금을 얻어 `bAttached`를 확인합니다. `Ready`는 워커의 작업 상태입니다. 파티션과 스냅샷 결과의 유효성은 각각 `bPartitionAvailable`과 `bSnapshotAvailable`로 확인합니다.
- **제거** — [UnregisterVolume](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L1005)은 `bAttached`를 해제하고 배열에서 항목을 제거합니다. 워커가 참조 중이면 해당 작업이 끝난 뒤 `ReleaseEntry`(1.6.14의 [ReleaseVolumeInternal](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L757))가 잠금 밖에서 PnP 알림 등록을 해제하고 객체를 반환합니다.

#### 조회 도중 볼륨이 제거되면 어떻게 되나요?

`1.6.13` · Volume.cpp:802

```cpp
if (Entry)
{
	/** Filter Manager 볼륨 객체의 수명을 보호합니다. */
	ReferenceStatus = FltObjectReference(Entry->VolumeContext);
	if (NT_SUCCESS(ReferenceStatus))
	{
		/** 배열에서 제거될 수 있는 Argus 내부 객체도 별도로 보호합니다. */
		InterlockedIncrement(&Entry->References);
	}
}
```

| 시점 | 내부 참조 수 | 처리 결과 |
| --- | --- | --- |
| 등록 직후 | 1 | 배열이 항목을 소유합니다. |
| 워커가 항목 선택 | 2 | `bAttached`가 참이면 결과를 반영합니다. |
| 볼륨 제거 후 배열 참조 반환 | 1 | `bAttached`가 거짓이므로 결과를 버립니다. |
| 워커가 마지막 참조 반환 | 0 | 알림 등록을 해제하고 메모리를 반환합니다. |

`1.6.13` · Volume.cpp:658

```cpp
void FMinifilterVolumeContext::ReleaseEntry(FMinifilterVolumeInternal* Entry) noexcept
{
	using namespace Argus::Minifilter::Volume;
	if (InterlockedDecrement(&Entry->References) == 0)
	{
		// Never wait for an in-flight callback while holding VolumesLock.
		if (Entry->Notification)
		{
			/** 진행 중인 콜백이 같은 잠금을 요청할 수 있어 VolumesLock 밖에서 해제합니다. */
			IoUnregisterPlugPlayNotificationEx(Entry->Notification);
		}
		DestructItem(Entry);
		ExFreePoolWithTag(Entry, DriveRootWorkTag);
	}
}
```

1.6.13의 `FltObjectDereference`와 `ReleaseEntry`는 서로 다른 객체를 해제합니다. [워커의 마지막 두 호출](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L997)을 함께 확인하면 참조를 얻은 위치와 반환한 위치를 대응시킬 수 있습니다.

## 1.6.14 — 장치 경로 조회 실패와 드라이브 문자 미할당 구분하기

[1.6.14 변경 이력](../../CHANGELOG.md#L5) · [볼륨 관리 API](../../Kernel/Private/Minifilter/Volume/Volume.h#L104) · [원자 카운터](../../Core/Public/Templates/Atomic.h#L141)

1.6.13 실행 로그에서 같은 섀도 복사본에 대해 두 경고가 연달아 나타났습니다. 아래는 시간과 일련번호를 생략한 발췌입니다.

```text
LogVolume: Warning: Volume name notification registration failed Volume=FFFFC88B94AD8270 Status=0xC0000034
LogVolume: Warning: Drive root query failed Volume=FFFFC88B94AD8270 Status=0xC0000034
LogVolume:   DeviceRoot="<unavailable>" DriveRoot="<unavailable>"
```

두 경고만 보면 PnP 알림 등록과 Mount Manager 조회가 각각 실패한 것처럼 보입니다. 하지만 두 작업에 공통으로 필요한 값은 **NT 장치 이름**입니다. 그 이름을 얻지 못했다면 두 API를 호출하기 전에도 같은 경고가 발생할 수 있었습니다.

### 1. 원래 오류가 사라진 위치

1.6.13의 `CaptureDeviceRoot`는 실패 시 값을 반환하지 않았습니다. 다음 두 경로 모두 호출부에는 빈 문자열만 남겼습니다.

`1.6.13` · Volume.cpp:15

```cpp
void CaptureDeviceRoot(PFLT_VOLUME Volume, FString<EPoolType::NonPaged>& OutDeviceRoot) noexcept
{
	ULONG RequiredBytes = 0;
	if (FltGetVolumeName(Volume, nullptr, &RequiredBytes) != STATUS_BUFFER_TOO_SMALL ||
		RequiredBytes == 0 || RequiredBytes > MAXUSHORT)
	{
		return;
	}

	PWCH Buffer = static_cast<PWCH>(ExAllocatePool2(POOL_FLAG_PAGED, static_cast<size_t>(RequiredBytes) + sizeof(WCHAR), VolumeNameTag));
	if (Buffer == nullptr)
	{
		return;
	}
	...
}
```

워커에서 한 번 더 시도해도 경로가 비어 있으면 `SetupVolume`은 장치 열기와 PnP 등록을 건너뛰었습니다. 그런데 경고를 출력하는 조건은 장치 이름을 검사하는 블록 밖에 있었습니다.

`1.6.13` · Volume.cpp:694

```cpp
/** 경로가 비어 있으면 이 초깃값이 경고에 사용됩니다. */
NTSTATUS Status = STATUS_OBJECT_NAME_NOT_FOUND;
if (Entry.DeviceRoot.Len() > 1)
{
	...
}
if (!NT_SUCCESS(Status))
{
	ARGUS_LOG(LogVolume, Warning, "Volume name notification registration failed Volume=%p Status=0x%08X",
		Entry.VolumeContext, static_cast<unsigned int>(Status));
}
```

이때 첫 번째 경고는 지역 변수의 초깃값인 `STATUS_OBJECT_NAME_NOT_FOUND`에서 나옵니다. 두 번째 경고는 [ResolveDriveRoot](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L305)가 빈 이름을 거부하면서 발생합니다. 원래 실패한 작업이 이름 조회인지 메모리 할당인지는 위 로그만으로 구분할 수 없습니다.

### 2. CaptureDeviceRoot가 실패 원인을 반환합니다

반환형을 `void`에서 `NODISCARD NTSTATUS`로 변경했습니다. 호출부는 출력 문자열을 검사하는 대신 반환 상태로 이번 호출의 성공 여부를 판단합니다. 실패하면 `OutDeviceRoot`에 이미 들어 있던 경로가 유지되기 때문입니다.

[Volume.cpp:38](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L38)

```cpp
_IRQL_requires_max_(APC_LEVEL)
NODISCARD NTSTATUS CaptureDeviceRoot(PFLT_VOLUME Volume, FString<EPoolType::NonPaged>& OutDeviceRoot) noexcept
{
	if (Volume == nullptr)
	{
		return STATUS_INVALID_PARAMETER;
	}
	if (KeGetCurrentIrql() > APC_LEVEL)
	{
		return STATUS_INVALID_DEVICE_STATE;
	}

	ULONG RequiredBytes = 0;
	/** 첫 호출은 이름을 저장할 공간의 크기를 구합니다. */
	const NTSTATUS FirstStatus = FltGetVolumeName(Volume, nullptr, &RequiredBytes);
	if (FirstStatus != STATUS_BUFFER_TOO_SMALL)
	{
		return NT_SUCCESS(FirstStatus)
			? STATUS_INVALID_BUFFER_SIZE : FirstStatus;
	}
	if (RequiredBytes == 0 || RequiredBytes > TNumericLimits<uint16>::Max() || RequiredBytes % sizeof(WCHAR) != 0)
	{
		return STATUS_INVALID_BUFFER_SIZE;
	}
	...
}
```

첫 번째 `FltGetVolumeName`은 필요한 바이트 수만 묻습니다. 이때 `STATUS_BUFFER_TOO_SMALL`은 다음 단계로 진행하라는 신호입니다. 크기가 0이거나 `UNICODE_STRING.MaximumLength`에 담을 수 없거나 `WCHAR` 단위로 나누어떨어지지 않으면 할당 전에 중단합니다.

[Volume.cpp:72](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L72)

```cpp
const NTSTATUS SecondStatus = FltGetVolumeName(Volume, &Name, nullptr);
if (!NT_SUCCESS(SecondStatus))
{
	ExFreePoolWithTag(Buffer, VolumeNameTag);
	return SecondStatus;
}

if (Name.Length == 0 || Name.Length > Name.MaximumLength || Name.Length % sizeof(WCHAR) != 0)
{
	ExFreePoolWithTag(Buffer, VolumeNameTag);
	return STATUS_INVALID_BUFFER_SIZE;
}
...
/** 소유 문자열에 복사하지 못한 경우에도 임시 버퍼를 해제합니다. */
const bool bInitSucceed = OutDeviceRoot.InitializeWithLength(Buffer, CharacterCount);
if (!bInitSucceed)
{
	ExFreePoolWithTag(Buffer, VolumeNameTag);
	return STATUS_INSUFFICIENT_RESOURCES;
}

ExFreePoolWithTag(Buffer, VolumeNameTag);
return STATUS_SUCCESS;
```

예를 들어 장치 이름이 23자라면 이름 자체는 46바이트입니다. [임시 버퍼 할당](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L62)에서 역슬래시 한 글자만큼 더 확보하지만, 조회에 전달하는 `MaximumLength`에는 요청받은 크기만 넣습니다. 두 번째 호출이 반환한 `Length`를 확인한 뒤에만 마지막 글자를 읽습니다.

| 검사 지점 | 반환 상태 | 호출부가 알 수 있는 내용 |
| --- | --- | --- |
| 볼륨 포인터 또는 호출 IRQL 검사 | `STATUS_INVALID_PARAMETER`, `STATUS_INVALID_DEVICE_STATE` | 이름 조회를 시작할 수 없습니다. |
| 버퍼 크기 또는 반환 길이 검사 | `STATUS_INVALID_BUFFER_SIZE` | 반환된 크기나 길이를 사용할 수 없습니다. |
| 임시 버퍼 할당 또는 소유 문자열 생성 실패 | `STATUS_INSUFFICIENT_RESOURCES` | 두 할당 중 어느 쪽이 실패했는지는 상태만으로 구분할 수 없습니다. |
| 이름 조회 API 실패 | 해당 호출의 실패 상태 | 원래 오류를 호출부에 전달합니다. |
| 경로 복사 완료 | `STATUS_SUCCESS` | 끝에 역슬래시가 있는 경로를 사용할 수 있습니다. |

### 3. 최초 등록과 워커 재시도를 구분합니다

`RegisterVolume`에서 장치 이름을 얻지 못해도 다른 속성을 수집하고 등록을 계속합니다. 다음 경고의 `Stage`는 실패한 호출부를 나타냅니다.

[Volume.cpp:622](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L622)

```cpp
const NTSTATUS DeviceRootStatus = CaptureDeviceRoot(Volume, VolumeDescriptor.DeviceRoot);
if (!NT_SUCCESS(DeviceRootStatus))
{
	ARGUS_LOG(LogVolume, Warning, "Device root capture failed Volume=%p Stage=RegisterVolume Status=0x%08X",
		Volume, static_cast<unsigned int>(DeviceRootStatus));
}
```

`SetupVolume`은 경로가 비어 있을 때만 다시 시도합니다. 임시 문자열을 채운 뒤 잠금을 얻고, 그 사이에 볼륨이 제거되지 않았을 때만 경로를 교체합니다.

[Volume.cpp:777](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L777)

```cpp
if (Entry.DeviceRoot.Len() == 0)
{
	FString<EPoolType::NonPaged> Root{};
	const NTSTATUS DeviceRootStatus = CaptureDeviceRoot(Entry.VolumeContext, Root);
	/** 경로를 얻은 경우에만 교체를 위해 잠금을 획득합니다. */
	if (NT_SUCCESS(DeviceRootStatus))
	{
		KeEnterCriticalRegion();
		ExAcquirePushLockExclusive(&VolumesLock);
		if (Entry.bAttached)
		{
			FString<EPoolType::NonPaged>::Swap(Entry.DeviceRoot, Root);
		}
		ExReleasePushLockExclusive(&VolumesLock);
		KeLeaveCriticalRegion();
	}
	else
	{
		ARGUS_LOG(LogVolume, Warning, "Device root capture failed Volume=%p Stage=SetupVolume Status=0x%08X",
			Entry.VolumeContext, static_cast<unsigned int>(DeviceRootStatus));
	}
}
```

두 번째 시도도 실패하면 [장치 열기와 알림 등록](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L799)을 건너뜁니다. [파티션 조회](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L830)는 볼륨 객체만으로 수행할 수 있어 계속 진행합니다.

[Volume.cpp:949](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L949)

```cpp
const FStringView DeviceName = Entry->DeviceRoot.AsView().LeftChop(1);
FString<EPoolType::NonPaged> DriveRoot{};
bool bResolved = false;
// SetupVolume already logged the capture failure if no device name is available.
NTSTATUS Status = STATUS_SUCCESS;
if (!DeviceName.IsEmpty())
{
	Status = ResolveDriveRoot(DeviceName, bUseInitial && bInitialValid ? &InitialPoints : nullptr,
		DriveRoot, bResolved);
}
```

장치 이름이 비어 있으면 위 코드에서 `Status`는 초기값인 `STATUS_SUCCESS`이고 `bResolved`는 `false`입니다. [결과 반영 조건](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L967)은 `bResolved`를 검사하므로 기존 경로를 지우지 않습니다. [경고 조건](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L981)도 실패 상태를 요구하므로 실행하지 않은 조회에 대해 경고를 추가하지 않습니다.

| 상황 | 경로 관련 로그 | 이후 동작 |
| --- | --- | --- |
| 최초 조회 실패, 재시도 성공 | `Stage=RegisterVolume` | 복구된 이름으로 알림 등록과 문자 조회를 시도합니다. |
| 최초 조회와 재시도 모두 실패 | `Stage=RegisterVolume`, `Stage=SetupVolume` | 이 볼륨의 이름 기반 작업을 건너뜁니다. |
| 장치 이름 확보 후 PnP 등록 실패 | `Volume name notification registration failed` | 초기 문자 조회는 진행합니다. |
| 장치 이름 확보 후 문자 미할당 확인 | 문자 조회 실패 경고 없음 | 기존 문자가 있었다면 제거합니다. |

> **로그 해석**  
> 두 단계의 `Device root capture failed`는 각각 실제로 실행한 시도입니다. `Stage`는 함수 내부의 할당 위치까지 가리키지 않습니다. 또한 개별 볼륨의 이름이 비어 있어도 다른 볼륨과 공유하는 초기 전체 목록은 조회할 수 있습니다.

### 4. 마지막 참조를 반환하는 시점을 판정합니다

1.6.13에서는 `LONG References`를 `InterlockedIncrement`와 `InterlockedDecrement`로 변경했습니다. 1.6.14는 [프로젝트의 스마트 포인터](../../Kernel/Public/Containers/KrnlSmartPointerInternals.h#L117)와 같은 원자 카운터를 사용합니다. 두 버전 모두 참조 횟수는 원자적으로 변경됩니다.

[Volume.h:43](../../Kernel/Private/Minifilter/Volume/Volume.h#L43)

```cpp
TKernelAtomicCounter<int32> ReferenceCount;
```

[Volume.h:55](../../Kernel/Private/Minifilter/Volume/Volume.h#L55)

```cpp
FMinifilterVolumeInternal() noexcept
	: FMinifilterVolumeDescriptor()
	, Owner(nullptr)
	, Notification(nullptr)
	, ReferenceCount(1)
	, bAttached(true)
	, State(EState::Setup)
	, bRefreshPending(false)
{
}
```

초기 참조 하나는 등록 성공 후 배열이 소유합니다. 워커는 `VolumesLock` 안에서 Filter Manager 볼륨 참조를 얻은 뒤 내부 객체의 참조도 하나 추가합니다.

[Volume.cpp:908](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L908)

```cpp
if (Entry)
{
	ReferenceStatus = FltObjectReference(Entry->VolumeContext);
	if (NT_SUCCESS(ReferenceStatus))
	{
		Entry->ReferenceCount.fetch_add(1, Atomic::EMemoryOrder::Relaxed);
	}
}
```

[Volume.cpp:757](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L757)

```cpp
void FMinifilterVolumeContext::ReleaseVolumeInternal(FMinifilterVolumeInternal* Volume) noexcept
{
	using namespace Argus::Minifilter::Volume;
	/** 감소 이전 값이 1이면 이 호출이 마지막 참조를 반환합니다. */
	if (Volume->ReferenceCount.fetch_sub(1, Atomic::EMemoryOrder::AcqRel) == 1)
	{
		// Never wait for an in-flight callback while holding VolumesLock.
		if (Volume->Notification)
		{
			IoUnregisterPlugPlayNotificationEx(Volume->Notification);
		}

		DestructItem(Volume);
		ExFreePoolWithTag(Volume, DriveRootWorkTag);
	}
}
```

여기서 중요한 변경은 **마지막 참조를 확인하는 비교값**입니다. 다음 표는 작업 도중 볼륨이 분리되어 배열이 먼저 참조를 반환하는 경우입니다.

| 호출 | 실제 참조 수 변화 | 1.6.13의 `InterlockedDecrement` 반환값 | 1.6.14의 `fetch_sub` 반환값 | 정리 여부 |
| --- | --- | --- | --- | --- |
| 배열 참조 반환 | 2 → 1 | 1 | 2 | 워커가 사용 중이므로 유지 |
| 워커 참조 반환 | 1 → 0 | 0 | 1 | 알림 해제 후 객체 소멸 및 풀 반환 |

`fetch_sub`는 감소 **이전** 값을 반환합니다. 따라서 예전의 `== 0`을 유지하면 마지막 정상 해제에서 정리 블록을 실행하지 못합니다. 워커가 먼저 끝나는 경우에도 마지막으로 1을 반환받은 호출이 정리를 담당합니다.

> **구현 참고**  
> 호출부는 증가에 `Relaxed`, 감소에 `AcqRel`을 지정합니다. 현재 [Atomic.h의 fetch_add와 fetch_sub](../../Core/Public/Templates/Atomic.h#L169)는 두 연산 모두 `MemoryOrder` 인자를 사용하지 않고 `Ops::FetchAdd`로 전달합니다. 이 변경만으로 메모리 장벽 비용이 줄었다고 볼 수 없습니다. 배열과 경로 갱신은 계속 `VolumesLock`으로 보호합니다.

## 동작 확인하기

### 1.6.14 실행 로그로 확인한 초기 등록 결과

2026년 12월 16일 09:34:06.570부터 09:34:08.253까지의 실행 로그에서 **NTFS 볼륨 4개의 등록**을 확인했습니다. `[0]`의 ArgusKernel과 `[29]`의 ArgusAgent는 모두 1.6.14입니다. 아래 번호는 이번 실행의 로그 일련번호입니다.

| 로그 | 장치 이름 | 파티션 형식 / 유형 | `Snapshot` | `DriveRoot` |
| --- | --- | --- | --- | --- |
| `[11–14]` | `\Device\HarddiskVolume3` | GPT / BasicData | `False` | `C:\` |
| `[15–18]` | `\Device\HarddiskVolume4` | GPT / Recovery | `False` | `<unavailable>` |
| `[19–22]` | `\Device\HarddiskVolumeShadowCopy11` | 둘 다 `<unavailable>` | `True` | `<unavailable>` |
| `[23–26]` | `\Device\HarddiskVolume6` | GPT / BasicData | `False` | `E:\` |

네 볼륨 모두 `DeviceRoot`가 기록됐으며 `DeviceType=DISK_FILE_SYSTEM`, `SectorSize=512`, `PropertiesAvailable=True`였습니다. 이 구간에는 `LogVolume` 경고나 오류가 없었습니다.

#### 드라이브 문자가 없는 두 볼륨 구분하기

복구 파티션과 섀도 복사본은 모두 `DriveRoot="<unavailable>"`로 표시됐습니다. 다음은 두 볼륨의 실제 등록 로그입니다.

```text
[2026.12.16-09.34.07:144][ 15]LogVolume: Volume registered Volume=FFFF9486536E1010 VolumeGuid=98DCFC25-31F8-4A44-B882-6E5040C8DA17
[2026.12.16-09.34.07:145][ 16]LogVolume:   Partition Style=GPT Type=Recovery Snapshot=False
[2026.12.16-09.34.07:145][ 17]LogVolume:   FileSystem=NTFS DeviceType=DISK_FILE_SYSTEM SectorSize=512 PropertiesAvailable=True
[2026.12.16-09.34.07:159][ 18]LogVolume:   DeviceRoot="\Device\HarddiskVolume4\" DriveRoot="<unavailable>"
[2026.12.16-09.34.07:161][ 19]LogVolume: Volume registered Volume=FFFF94865288C010 VolumeGuid=<unavailable>
[2026.12.16-09.34.07:163][ 20]LogVolume:   Partition Style=<unavailable> Type=<unavailable> Snapshot=True
[2026.12.16-09.34.07:164][ 21]LogVolume:   FileSystem=NTFS DeviceType=DISK_FILE_SYSTEM SectorSize=512 PropertiesAvailable=True
[2026.12.16-09.34.07:175][ 22]LogVolume:   DeviceRoot="\Device\HarddiskVolumeShadowCopy11\" DriveRoot="<unavailable>"
```

`[15–18]`에서는 볼륨 GUID와 `Type=Recovery`를 확인할 수 있습니다. `[19–22]`에서는 GUID와 파티션 정보가 없어도 `Snapshot=True`로 섀도 복사본을 식별했습니다. 두 볼륨 모두 장치 이름을 확보했으며 `Device root capture failed` 경고도 없습니다. 따라서 이번 기록은 **장치 경로를 얻은 뒤 드라이브 문자가 표시되지 않은 경우**를 확인하는 기준으로 사용할 수 있습니다.

> **검증 범위**
>
> 09:34 실행에서는 초기 등록만 확인했습니다. 아래의 드라이브 문자 변경 시험은 같은 버전으로 10:48에 시작한 별도 실행입니다.

### 1.6.14 실행 로그로 확인한 섀도 복사본의 드라이브 문자 변경

2026년 12월 16일 10:48:49에 ArgusKernel 1.6.14를 시작했을 때 `HarddiskVolumeShadowCopy9`에는 드라이브 문자가 없었고(`[23–26]`), `HarddiskVolumeShadowCopy10`에는 `X:`가 할당돼 있었습니다(`[27–30]`). 두 볼륨 모두 `Snapshot=True`였으며 파티션 형식과 유형은 `<unavailable>`이었습니다.

#### 같은 섀도 복사본에서 드라이브 문자 해제하고 다시 할당하기

VMware 게스트에서 드라이버를 실행한 채 관리자 권한 명령 프롬프트를 엽니다. 아래 명령은 이번 시험에서 사용한 볼륨 GUID를 기준으로 합니다. 다른 환경에서는 `X:`가 테스트용 섀도 복사본인지 확인하고 `Y:`가 비어 있을 때 진행하세요.

1. `mountvol X:\ /L`로 볼륨 이름을 확인합니다. `Volume registered`의 `VolumeGuid`와 일치하는지 대조하고, `X:`를 해제하기 전에 전체 볼륨 이름을 기록합니다.
2. `mountvol X:\ /D`로 `X:`를 해제합니다. `Volume updated`에서 `DriveRoot="<unavailable>"`이 기록될 때까지 기다립니다.
3. `mountvol Y:\ \\?\Volume{99855610-F936-11F1-9066-EEE0D368DC8C}\`로 같은 볼륨에 `Y:`를 할당합니다. 1단계에서 기록한 볼륨 이름을 사용합니다. `DriveRoot="Y:\"`가 기록되면 `mountvol Y:\ /L`로 연결된 볼륨을 확인합니다.
4. `mountvol Y:\ /D`로 `Y:`를 해제하고 `DriveRoot`가 다시 `<unavailable>`로 표시되는지 확인합니다.

#### 등록 로그와 갱신 로그 대조하기

| 로그 | 시각 | 작업 | 기록된 이벤트 | `DriveRoot` |
| --- | --- | --- | --- | --- |
| `[27–30]` | 10:48:49.111 | 초기 등록 | `Volume registered` | `X:\` |
| `[54–57]` | 10:52:15.425 | `X:` 해제 | `Volume updated` | `<unavailable>` |
| `[58–61]` | 10:53:53.682 | `Y:` 할당 | `Volume updated` | `Y:\` |
| `[62–65]` | 10:54:31.040 | `Y:` 해제 | `Volume updated` | `<unavailable>` |

다음은 `X:` 해제 후 같은 섀도 복사본에 `Y:`를 할당했을 때의 실제 갱신 로그입니다.

```text
[2026.12.16-10.53.53:682][ 58]LogVolume: Volume updated Volume=FFFFE18146BDA010 VolumeGuid=99855610-F936-11F1-9066-EEE0D368DC8C
[2026.12.16-10.53.53:685][ 59]LogVolume:   Partition Style=<unavailable> Type=<unavailable> Snapshot=True
[2026.12.16-10.53.53:687][ 60]LogVolume:   FileSystem=NTFS DeviceType=DISK_FILE_SYSTEM SectorSize=512 PropertiesAvailable=True
[2026.12.16-10.53.53:691][ 61]LogVolume:   DeviceRoot="\Device\HarddiskVolumeShadowCopy10\" DriveRoot="Y:\"
```

네 기록 모두 `Volume=FFFFE18146BDA010`과 `DeviceRoot="\Device\HarddiskVolumeShadowCopy10\"`가 동일했습니다. **드라이버를 재시작하지 않고 세 번의 변경이 모두 반영됐으며**, 두 번의 해제 직후에는 각각 이전 문자 `X:`와 `Y:`가 남지 않았습니다.

> **검증 범위**
>
> 네 기록에서 Argus가 출력한 `VolumeGuid`는 동일했습니다. 이 로그만으로는 매번 Windows에서 GUID를 다시 조회했는지, PnP 콜백이 몇 번 호출됐는지 확인할 수 없습니다.

### 1.6.14 언로드 시 볼륨 등록 해제 확인하기

위 시험에서 `Y:`를 해제한 뒤 같은 실행에서 드라이버를 언로드했습니다. 2026년 12월 16일 10:57:26.452에 ArgusAgent가 `ExitStatus=0x00000000`으로 종료됐고(`[80]`), 10:57:29.795부터 `Volume unregistered`가 기록됐습니다.

#### 등록할 때와 해제할 때의 볼륨 주소 대조하기

`Volume registered`와 `Volume unregistered`의 `Volume` 주소를 대조했습니다. **초기에 등록한 NTFS 볼륨 5개 모두에 대해 등록 해제 로그가 한 번씩 기록됐습니다.**

| 장치 이름 | `Volume` | 등록 로그 | 해제 로그 | 해제 시 `DriveRoot` |
| --- | --- | --- | --- | --- |
| `\Device\HarddiskVolume3` | `FFFFE1814584F010` | `[11–14]` | `[81–84]` | `C:\` |
| `\Device\HarddiskVolume6` | `FFFFE18146ADB010` | `[15–18]` | `[85–88]` | `E:\` |
| `\Device\HarddiskVolume4` | `FFFFE18146B0F010` | `[19–22]` | `[89–92]` | `<unavailable>` |
| `\Device\HarddiskVolumeShadowCopy9` | `FFFFE18146AA8010` | `[23–26]` | `[93–96]` | `<unavailable>` |
| `\Device\HarddiskVolumeShadowCopy10` | `FFFFE18146BDA010` | `[27–30]` | `[97–100]` | `<unavailable>` |

#### 마지막으로 갱신한 드라이브 문자 상태 확인하기

`HarddiskVolumeShadowCopy10`은 등록 당시 `X:`를 사용했습니다. `Y:`를 해제한 직후의 `[62–65]`와 아래 등록 해제 로그를 비교하면 `DeviceRoot`가 같고 `DriveRoot`는 `<unavailable>`로 유지됐습니다.

```text
[2026.12.16-10.57.30:332][ 97]LogVolume: Volume unregistered Volume=FFFFE18146BDA010 VolumeGuid=99855610-F936-11F1-9066-EEE0D368DC8C
[2026.12.16-10.57.30:333][ 98]LogVolume:   Partition Style=<unavailable> Type=<unavailable> Snapshot=True
[2026.12.16-10.57.30:333][ 99]LogVolume:   FileSystem=NTFS DeviceType=DISK_FILE_SYSTEM SectorSize=512 PropertiesAvailable=True
[2026.12.16-10.57.30:336][100]LogVolume:   DeviceRoot="\Device\HarddiskVolumeShadowCopy10\" DriveRoot="<unavailable>"
```

마지막 볼륨의 등록 해제 로그에 이어 `[101–104]`에서 `Cleanup` 성능 통계가 출력됐습니다. `[80–104]` 구간에는 경고나 오류가 없었습니다.

> **검증 범위**
>
> 마지막 경로 갱신과 등록 해제 사이에는 약 3분의 간격이 있었습니다. 갱신 워커가 참조를 보유한 상태에서 볼륨을 분리하는 경우는 아래의 추가 검증 대상입니다. 이번 로그만으로는 `ReferenceCount`가 0에 도달했는지, PnP 알림 해제와 풀 메모리 반환이 끝났는지, 드라이버 언로드가 최종 완료됐는지 확인할 수 없습니다.

### 추가 검증 — 전체 조회 횟수와 변경 알림

1. **초기 조회 횟수** — NTFS 볼륨이 여러 개 있는 상태에서 [QueryMountPoints](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L205)에 중단점을 설정하고 드라이버를 시작합니다. 초기 일괄 처리에서 `DeviceName`이 빈 호출이 한 번인지 확인합니다. 함수 내부의 출력 버퍼 확대에 따른 IOCTL 재시도는 별도로 셉니다.
2. **변경 알림과 개별 조회** — 위 시험을 반복하면서 [VolumeNameChanged](../../Kernel/Private/Minifilter/Volume/Volume.cpp#L732)에 전달된 `GUID_IO_VOLUME_NAME_CHANGE` 알림의 대상과 개별 조회의 장치 이름을 대조합니다. 다른 볼륨에 알림이 없다면 해당 섀도 복사본만 다시 조회해야 합니다.

경로가 바뀌지 않으면 먼저 `Volume name notification registration failed` 경고를 확인합니다. 알림 등록이 실패해도 최초 조회는 진행되지만, 현재 구현에는 자동 재등록 경로가 없습니다. 알림이 도착했다면 `Drive root query enqueue failed`와 `Drive root query failed`를 순서대로 확인해 작업 예약과 조회 중 어느 단계에서 실패했는지 구분합니다.

### 추가 검증 — 1.6.14 오류 처리와 참조 해제

| 시험 조건 | 예상 결과 |
| --- | --- |
| 최초 이름 조회만 실패하고 워커에서 재시도 성공 | `Stage=RegisterVolume` 경고 후 실제 `DeviceRoot`가 기록됩니다. |
| 최초 조회와 재시도 모두 실패 | `Stage=RegisterVolume`과 `Stage=SetupVolume`에 각 실패 상태가 기록됩니다. 장치 이름이 비어 있으면 PnP 등록 실패나 문자 조회 실패 경고가 추가로 발생하지 않습니다. |
| 워커가 참조를 보유한 상태에서 볼륨 분리 | `ReferenceCount`가 2에서 1로 줄어도 객체가 유지됩니다. 1에서 0이 되는 호출에서만 등록된 알림을 해제하고 메모리를 반환합니다. Driver Verifier에서 해제된 객체 접근이나 드라이버 종료 지연이 발생하는지도 확인합니다. |
