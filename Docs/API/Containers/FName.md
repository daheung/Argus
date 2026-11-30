# FName

이벤트 레코드에 길이 상한이 정해진 이름을 저장해야 할 때는 `FName<Capacity>`를 사용할 수 있습니다. 용량은 끝에 붙는 널 문자까지 포함합니다. 예를 들어 최대 15개의 UTF-16 코드 유닛을 보관하려면 `FName<16>`을 선택하세요.

[컨테이너 목록](README.md#클래스별-함수-레퍼런스) · [공개 헤더](../../../Kernel/Public/Containers/KrnlName.h)

## 함수 바로가기

| 용도 | 함수 및 연산자 |
| --- | --- |
| 생성과 설정 | [`FKrnlName`](#fkrnlname), [`FromLiteral`](#fromliteral), [`TryAssign`](#tryassign), [`TryAssignCString`](#tryassigncstring), [`TrySetChar`](#trysetchar) |
| 읽기와 용량 | [`operator*`](#op-dereference), [`GetData`](#getdata), [`Len`](#len), [`IsEmpty`](#isempty), [`GetCapacity`](#getcapacity) |
| 교환과 비교 | [`Swap`](#swap), [`operator==`](#op-equal), [`operator!=`](#op-not-equal) |

## 설계 의도

**이름을 저장할 때 풀 할당이 필요 없도록** 객체 안에 `WIDECHAR Data[Capacity]`를 둡니다. 레코드를 복사하면 이름도 함께 복사됩니다. 마지막 한 칸은 종단 널에 쓰므로 `FName<16>`에 저장할 수 있는 최대 길이는 15코드 유닛입니다.

`FromLiteral`은 배열 크기를 컴파일 시점에 검사합니다. 실행 중 받은 이름은 `TryAssign`이나 `TryAssignCString`으로 검증한 뒤 복사합니다. 용량을 초과하면 `false`를 반환하고 기존 이름을 유지하므로 호출자가 입력을 다시 처리할 수 있습니다.

## 레코드의 고정 길이 이름 갱신하기

레코드에 코드 유닛 다섯 개까지 저장할 수 있도록 종단 널을 포함해 여섯 자리를 확보합니다. 너무 긴 이름을 받으면 기존 값을 보존하고, 다음 유효한 입력으로 갱신할 수 있습니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlName.h"

bool UpdateChannelName()
{
	FName<6> Channel = FName<6>::FromLiteral(L"trace");
	// 6글자 + 종단 널: 용량 초과
	if (Channel.TryAssignCString(L"system"))
	{
		return false;
	}
	if (Channel != FName<6>::FromLiteral(L"trace"))
	{
		return false;
	}

	const WIDECHAR Input[] = {L'd', L'i', L's', L'k'};     // 종단 널이 없는 입력
	// 복사에 성공하면 Channel에는 L"disk"가 저장됩니다.
	if (!Channel.TryAssign(Input, 4))
	{
		return false;
	}
	return Channel.Len() == 4 && Channel.GetData()[4] == L'\0';
}
```

## 고정 용량 이름 설정과 변경

종단 널을 포함해 네 자리를 확보하면 세 글자 이름을 저장할 수 있습니다. 새 이름이 용량을 초과했을 때 기존 값이 어떻게 되는지도 확인하세요.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlName.h"

FName<4> Name = FName<4>::FromLiteral(L"CPU");
Name.Len();                         // 3
Name.TryAssignCString(L"disk");     // false, 이름은 L"CPU"
Name.TryAssignCString(L"log");      // true, 이름은 L"log"
Name.TrySetChar(0, L'L');           // true, 이름은 L"Log"
Name.GetData()[0];                  // L'L'
```

### 멤버 예제의 초기 상태

아래에서 이미 생성된 `Name`을 사용하는 예는 매번 다음 상태에서 시작합니다. 생성과 초기화 예는 새 객체를 사용합니다.

```cpp
FName<16> Name = FName<16>::FromLiteral(L"alpha");
```

## `FKrnlName`

고정 용량 버퍼에 빈 이름을 만듭니다. 처음에는 길이가 0이며 첫 자리에는 종단 널이 있습니다.

### 사용 예

```cpp
FName<16> Name;
Name.Len();      // 0
Name.IsEmpty();  // true
```

## `FromLiteral`

와이드 리터럴로 고정 용량 이름을 만듭니다. 종단 널을 포함한 리터럴 크기가 Capacity 이하여야 합니다.

### 사용 예

```cpp
FName<16>::FromLiteral(L"alpha");  // 이름은 L"alpha", 길이는 5
```

## `TryAssign`

CharacterCount개를 복사하고 종단 널을 붙입니다. 용량 초과나 입력 범위 안의 널 문자는 거부하며 기존 값을 유지합니다.

### 사용 예

```cpp
Name.TryAssign(L"abc", 3);  // true, 이름은 L"abc"
```

## `TryAssignCString`

널 종료 입력을 복사합니다. 용량 안에서 종단 널을 찾지 못하거나 널 포인터이면 false입니다.

### 사용 예

```cpp
Name.TryAssignCString(L"abc");  // true, 이름은 L"abc"
```

## `TrySetChar`

기존 인덱스의 코드 유닛 하나를 교체합니다. 범위 밖 또는 널 문자이면 false입니다.

### 사용 예

```cpp
Name.TrySetChar(0, L'A');  // true, 이름은 L"Alpha"
```

<a id="op-dereference"></a>

## `operator*`

널 종료 와이드 문자열 주소를 얻습니다.

### 사용 예

```cpp
*Name;  // L"alpha"를 가리키는 포인터
```

## `GetData`

객체 내부의 널 종료 와이드 버퍼를 읽습니다.

### 사용 예

```cpp
static_cast<const FName<16>&>(Name).GetData();  // L"alpha"를 가리키는 포인터
```

## `Len`

종단 널을 제외한 코드 유닛 수를 반환합니다.

### 사용 예

```cpp
Name.Len();  // 5
```

## `IsEmpty`

이름의 길이가 0이면 `true`입니다.

### 사용 예

```cpp
Name.IsEmpty();  // false
```

## `GetCapacity`

종단 널 한 자리를 포함한 전체 버퍼 용량을 반환합니다.

### 사용 예

```cpp
FName<16>::GetCapacity();  // 16, 종단 널 포함
```

## `Swap`

두 객체의 내용을 서로 교환합니다.

### 사용 예

```cpp
FName<16>::Swap(First, Second);  // 두 값의 내용 교환
```

<a id="op-equal"></a>

## `operator==`

두 이름의 길이와 각 위치의 문자가 모두 같으면 `true`입니다. 대소문자를 구분합니다.

### 사용 예

```cpp
Name == FName<16>::FromLiteral(L"alpha");  // true
```

<a id="op-not-equal"></a>

## `operator!=`

두 이름의 길이가 다르거나 한 위치라도 문자가 다르면 `true`입니다. 대소문자를 구분합니다.

### 사용 예

```cpp
Name != FName<16>::FromLiteral(L"Alpha");  // true, 첫 문자의 대소문자가 다름
```

## 빠른 참조

`FName<Capacity>`는 고정 크기 UTF-16 버퍼를 값 안에 보관합니다. 용량에 종단 널이 포함되므로 `FName<7>::FromLiteral(L"ABCDEF")`는 정확히 맞습니다. 런타임에는 `TryAssign(Source, CharacterCount)` 또는 `TryAssignCString(Source)`를 사용합니다. 길이 초과나 범위 내 널 문자로 `TryAssign`이 실패하면 기존 이름을 유지합니다. `TrySetChar(Index, Character)`는 기존 위치의 문자 하나를 바꾸고, `GetData()`와 `Len()`은 읽기용 버퍼와 길이를 반환합니다.
