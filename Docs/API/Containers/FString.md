# FString

`FString<PoolType>`은 UTF-16 문자 배열을 소유하며 내용을 비교, 검색, 편집할 수 있습니다. 아래 예제의 `FPageString`은 `FString<>`과 같은 페이징 풀 문자열입니다. 길이와 인덱스는 UTF-16 코드 유닛 단위이며, `Len()`은 종단 널을 제외합니다.

[컨테이너 목록](README.md#클래스별-함수-레퍼런스) · [공개 헤더](../../../Kernel/Public/Containers/KrnlString.h)

## 함수 바로가기

| 용도 | 함수 및 연산자 |
| --- | --- |
| 생성과 초기화 | [`FKrnlString`](#fkrnlstring), [`InitializeFromCString`](#initializefromcstring), [`InitializeWithLength`](#initializewithlength), [`InitializeWithSlack`](#initializewithslack) |
| 길이와 저장 공간 | [`Len`](#len), [`IsEmpty`](#isempty), [`IsValidIndex`](#isvalidindex), [`GetAllocatedSize`](#getallocatedsize), [`Empty`](#empty), [`Reset`](#reset), [`Shrink`](#shrink), [`CheckInvariants`](#checkinvariants) |
| 버퍼 접근 | [`AsView`](#asview), [`GetCharArray`](#getchararray), [`operator[]`](#op-index), [`operator*`](#op-dereference), [`GetData`](#string-buffer-functions), [`GetNum`](#string-buffer-functions) |
| 편집과 결합 | [`Append`](#append), [`AppendChar`](#appendchar), [`Concat`](#concat), [`PathAppend`](#pathappend), [`Swap`](#swap), [`RemoveAt`](#removeat), [`RemoveFromStart`](#removefromstart), [`Replace`](#replace), [`ReplaceAll`](#replaceall) |
| 비교와 검색 | [`Equals`](#equals), [`Compare`](#compare), [`Find`](#find), [`Contains`](#contains), [`FindChar`](#findchar), [`FindLastChar`](#findlastchar), [`StartsWith`](#startswith), [`EndsWith`](#endswith), [`IsNumeric`](#isnumeric) |
| 부분 문자열 | [`Left`](#left), [`LeftInline`](#leftinline), [`LeftChop`](#leftchop), [`LeftChopInline`](#leftchopinline), [`Right`](#right), [`RightInline`](#rightinline), [`RightChop`](#rightchop), [`RightChopInline`](#rightchopinline), [`Mid`](#mid), [`MidInline`](#midinline) |
| 문자 생성과 변환 | [`ChrN`](#chrn), [`ToUpper`](#toupper), [`ToUpperInline`](#toupperinline) |
| 대입과 경로 연산 | [`operator=`](#op-assign), [`operator/=`](#op-path-append) |
| 비교 연산 | [`operator==`](#op-equal), [`operator!=`](#op-not-equal), [`operator<`](#op-less), [`operator<=`](#op-less-equal), [`operator>`](#op-greater), [`operator>=`](#op-greater-equal) |
| 범위 타입 제약 | [`Initialize`](#initialize), [`RemoveFormStart`](#removeformstart) |
| 구현 제약이 있는 API | [`InsertAt`](#insertat), [`RemoveFromEnd`](#removefromend), [`Split`](#split), [`operator/`](#op-path-join), [`ToLower`](#tolower), [`ToLowerInline`](#tolowerinline), [`LeftPad`](#leftpad), [`RightPad`](#rightpad), [`Printf`](#printf), [`Appendf`](#appendf), [`Chr`](#chr), [`Reserve`](#reserve) |

## 설계 의도

Argus는 커널 풀 할당이나 문자 인코딩 변환의 실패를 호출부에서 처리할 수 있도록 **문자 포인터·문자 범위를 받는 생성자와 문자열 결합 연산자 `operator+`, `operator+=`를 공개 API에서 명시적으로 제거했습니다.** 기본 생성자로 빈 문자열을 만든 뒤 `InitializeFromCString` 또는 `InitializeWithLength`로 내용을 복사하세요. 기존 문자열에 덧붙일 때는 `Append`·`AppendChar`를, 별도 결과를 만들 때는 `Concat`을 사용합니다. 이 함수들은 모두 `bool`로 성공 여부를 반환합니다.

**같은 풀 타입의 문자열을 인자 하나로 이동 생성하는 연산은 실패하지 않습니다.** `FKrnlString(FKrnlString&&) = default`가 유일한 데이터 멤버인 `Data`의 `noexcept` 이동 생성자를 호출하므로 문자열의 이동 생성자도 암시적으로 `noexcept`입니다. 실제로 옮기는 값은 다음과 같습니다.

1. `TKrnlArray`는 원본의 `ArrayNum`과 `ArrayMax`를 새 배열에 복사하고, `MoveTempIfPossible(Other.Allocator)`로 할당자를 이동 생성합니다. 이 헬퍼는 인자를 우측값 참조로 캐스팅합니다. 배열 생성자는 원본의 길이와 용량을 0으로 설정합니다. [배열 구현](../../../Kernel/Public/Containers/KrnlArray.h) · [이동 헬퍼](../../../Core/Public/Templates/Template.h)
2. `TKrnlElLinearAllocator`의 기본화된 이동 생성자는 기반 클래스 `TKrnlLinearAllocator`의 이동 생성자를 호출합니다. 기반 클래스는 풀 태그와 `FPoolBlock`에 담긴 포인터·크기·정렬 값만 복사하고 원본의 블록을 비웁니다. 문자 데이터는 기존 주소에 그대로 있으므로 문자열 길이와 관계없이 새 풀 할당이나 인코딩 변환이 필요하지 않습니다. [할당자와 블록 구현](../../../Kernel/Public/Containers/KrnlContainerAllocator.h)

**같은 풀 타입의 두 문자열에 대해 `FString::Swap`은 실패하지 않습니다.** 두 문자 버퍼를 기존 주소에 둔 채 소유권과 길이·용량만 맞바꾸므로, 빈 문자열과 긴 문자열을 교환할 때도 새 풀 할당이나 문자 복사가 필요하지 않습니다. 같은 객체를 두 번 전달하면 즉시 반환합니다. [배열의 Swap](../../../Kernel/Public/Containers/KrnlArray.h)

`TKrnlArray::Swap`은 두 할당자가 서로의 블록을 소유할 수 있는지 `TCanSwapAllocationBlocks`로 컴파일 시점에 검사합니다. 같은 풀의 `FString`은 원소 타입(`WIDECHAR`), 크기 타입(`int32`), 풀 타입이 모두 일치합니다. 교환할 때는 임시 할당자가 첫 번째 버퍼를 넘겨받고, 첫 번째 할당자가 두 번째 버퍼를, 두 번째 할당자가 임시 할당자의 버퍼를 넘겨받습니다. 각 버퍼를 받을 자리는 직전 이동으로 이미 비어 있고 할당자의 이동 생성·대입은 `noexcept`입니다. 길이와 용량도 정수 값만 교환하므로 호출부에서 처리할 런타임 실패 경로가 없습니다. [할당자 호환 조건과 이동 구현](../../../Kernel/Public/Containers/KrnlContainerAllocator.h) · [전역 Swap 구현](../../../Core/Public/Templates/Template.h)

**같은 풀 타입의 문자열끼리는 이동 대입도 실패 없이 구현할 수 있습니다.** 이동 대입의 대상은 이미 버퍼를 소유할 수 있습니다. 자기 자신에 대한 이동 대입이면 그대로 반환하고, 서로 다른 객체이면 대상의 기존 버퍼를 해제한 뒤 원본의 버퍼와 길이·용량을 넘겨받고 원본을 비우면 됩니다. `FString`이 쓰는 풀 할당자는 이 버퍼 이전을 위한 `noexcept` 이동 대입을 이미 제공합니다. 새 풀 할당이나 문자 복사는 필요하지 않습니다. [할당자 구현](../../../Kernel/Public/Containers/KrnlContainerAllocator.h)

현재 `Text = MoveTemp(Other)`는 컴파일되지 않습니다. `FKrnlString`의 이동 대입은 `= default`로 선언되어 있어 내부 배열 `Data`에도 대입할 수 있어야 합니다. `TKrnlArray`는 이동 생성자를 직접 선언했고 이동 대입 연산자는 선언하지 않았으므로, 컴파일러가 배열의 이동 대입을 자동 생성하지 않습니다. 배열의 복사 대입도 삭제되어 있어 문자열의 기본화된 이동 대입 역시 삭제된 함수가 됩니다. 기본 생성자는 빈 문자열을 만들며, 문자열 객체 간 복사 생성과 복사 대입도 현재 지원하지 않습니다. [문자열 선언](../../../Kernel/Public/Containers/KrnlString.h) · [배열 선언](../../../Kernel/Public/Containers/KrnlArray.h)

## 문자열 만들기

널 종료 문자열은 `InitializeFromCString`으로 복사합니다. 입력에 종단 널이 없으면 `InitializeWithLength`에 길이를 전달하세요. 두 함수 모두 할당이나 변환에 실패하면 `false`를 반환합니다.

```cpp
#include "Kernel/Public/Containers/KrnlString.h"

FPageString Path;
if (!Path.InitializeFromCString(L"Logs/Boot"))
{
	return false;
}
```

## 문자열 결합하기

위 경로에 확장자를 붙이려면 `Append`에 버퍼와 길이를 전달합니다. 문자 하나를 붙일 때는 `AppendChar`를 사용합니다.

```cpp
if (!Path.Append(L".log", 4))
{
	return false;
}
// Path는 L"Logs/Boot.log"
```

## 비교와 검색

전체 내용이 같은지 확인하려면 `Equals`를 사용합니다. 리터럴과 비교할 때는 `AsView().Equals(...)`로 버퍼를 복사하지 않고 비교할 수 있습니다. 부분 문자열의 존재 여부는 `Contains`로, 위치는 `Find`로 확인합니다. 두 검색 함수는 기본적으로 앞에서부터 대소문자를 무시하고 찾습니다.

```cpp
const bool bSamePath = Path.AsView().Equals(L"logs/boot.log", ESearchCase::IgnoreCase); // true
const bool bHasBoot = Path.Contains(L"BOOT");                                         // true
const int32 ExtensionIndex = Path.Find(L".", ESearchCase::IgnoreCase, ESearchDir::FromEnd); // 9
const int32 MissingIndex = Path.Find(L".txt");                                        // INDEX_NONE
```

## 부분 문자열 읽기

파일 이름을 잠시 읽을 때는 `AsView().Mid(...)`로 원본 버퍼의 구간을 참조합니다. 뷰를 쓰는 동안 소유 문자열을 유지하고, 버퍼를 변경한 뒤에는 뷰를 다시 얻으세요.

```cpp
const FStringView FileName = Path.AsView().Mid(5); // L"Boot.log"
```

## 임시 버퍼에서 파일 이름 복사하기

콜백이 끝난 뒤에도 파일 이름을 보관해야 한다면 부분 뷰의 주소와 길이를 소유 문자열에 전달하세요. 아래 예에서는 원본 버퍼를 벗어난 뒤에도 복사한 이름을 읽을 수 있습니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlString.h"

bool SaveFileName(FPageString& OutFileName)
{
	{
		WIDECHAR Buffer[] = L"log/boot.txt";
		FStringView Path(Buffer);
		FStringView Name;
		if (!Path.Split(L"/", nullptr, &Name))
		{
			return false;
		}
		if (!OutFileName.InitializeWithLength(Name.GetData(), static_cast<int32>(Name.Len())))
		{
			return false;  // 복사 실패
		}
	}

	return OutFileName.Len() == 8 && OutFileName.AsView().Equals(L"boot.txt");
}
```

## 멤버 레퍼런스 읽기

`Left`, `Right`, `Mid`의 `const &` 오버로드는 부분 문자열을 복사합니다. `&&` 오버로드는 이동할 원본을 수정해 반환합니다. 일부 멤버는 사용하는 풀 타입에 맞는 템플릿 정의를 링크해야 합니다. [구현 파일](../../../Kernel/Private/Containers/KrnlString.cpp)

아래에서 이미 생성된 `Text`를 사용하는 예는 매번 다음 상태에서 시작합니다. 생성과 초기화 예는 새 객체를 사용합니다.

```cpp
FPageString Text;
if (!Text.InitializeFromCString(L"abcABC"))
{
	return false;
}
```

## `FKrnlString`

빈 소유 문자열을 만듭니다. 내용을 채우기 전에는 `Len()`이 0입니다.

### 사용 예

```cpp
FPageString Result{};  // 기본 상태의 객체를 생성합니다
```

같은 타입의 문자열에서 기존 버퍼를 넘겨받습니다. 인자 하나를 받는 이 이동 생성자는 할당 없이 완료되며, 이동 후 원본의 `Len()`은 0입니다.

### 사용 예

```cpp
FPageString Result(MoveTemp(Other));  // 원본을 이동하여 새 객체를 생성합니다
```

별도의 복사본이 필요하면 빈 문자열을 만든 뒤 `InitializeWithLength`로 복사하세요. 현재는 문자열을 직접 복사 생성하거나 생성 시 여유 용량까지 지정하면 컴파일 오류가 발생합니다.

### 사용 예

```cpp
// FPageString Result(Other);  // 현재 구현의 제약은 위 설명을 참고하세요
// FPageString Result(Other, 8);  // 현재 구현의 제약은 위 설명을 참고하세요
// FPageString Result(MoveTemp(Other), 8);  // 현재 구현의 제약은 위 설명을 참고하세요
```

<a id="op-assign"></a>

## `operator=`

기존 문자열 객체끼리의 복사·이동 대입은 현재 지원하지 않습니다. 내용을 복사할 때는 `InitializeWithLength`를, 소유권을 새 문자열로 옮길 때는 이동 생성을 사용하세요.

### 사용 예

```cpp
// Text = MoveTemp(Other);  // 현재 구현의 제약은 위 설명을 참고하세요
// Text = Other;  // 현재 구현의 제약은 위 설명을 참고하세요
```

널 종료 와이드 문자열을 대입하면 그 내용으로 현재 문자열을 교체합니다. 복사 성공 여부를 확인해야 한다면 `InitializeFromCString`을 사용하세요.

### 사용 예

```cpp
Text = L"abc";  // 우변으로 현재 값을 교체하고 자기 참조를 반환합니다
```

연속 문자 범위의 내용으로 현재 문자열을 교체합니다. 원본 범위의 문자를 복사하므로 원본과 수명을 따로 관리할 수 있습니다.

### 사용 예

```cpp
Text = Range;  // 범위의 문자를 복사해 현재 내용을 교체합니다
```

## `Initialize`

연속 문자 범위를 복사합니다. 추가 여유 공간은 ExtraSlack으로 지정하고 성공 여부를 확인합니다.

### 사용 예

```cpp
Text.Initialize(Str);  // 연속 문자 범위를 복사합니다
```

```cpp
Text.Initialize(Str, 8);  // 연속 문자 범위를 복사합니다
```

## `InitializeFromCString`

널 종료 ANSI, 와이드 또는 UTF-8 문자열을 읽어 내부 UTF-16 버퍼에 복사합니다. 널 포인터나 변환·할당 실패 시 `false`를 반환합니다.

### 사용 예

```cpp
Text.InitializeFromCString("abc");  // 성공하면 입력과 같은 내용의 UTF-16 문자열
```

```cpp
Text.InitializeFromCString(L"abc");  // 성공하면 Text == L"abc"
```

```cpp
Text.InitializeFromCString(Utf8Buffer);  // 성공하면 입력과 같은 내용의 UTF-16 문자열
```

## `InitializeWithLength`

입력에서 지정한 수의 코드 유닛만 읽어 소유 문자열로 복사하고 종단 널을 붙입니다. ANSI·UTF-8 입력은 바이트 단위, 와이드 입력은 와이드 문자 단위로 길이를 지정하세요. 실패하면 기존 문자열을 유지합니다.

### 사용 예

```cpp
Text.InitializeWithLength("abc", 3);  // 성공하면 입력 코드 유닛 3개를 변환해 저장
```

```cpp
Text.InitializeWithLength(L"abc", 3);  // 성공하면 Text == L"abc"
```

```cpp
Text.InitializeWithLength(Utf8Buffer, 3);  // 성공하면 입력 코드 유닛 3개를 변환해 저장
```

## `InitializeWithSlack`

빈 문자열에 널 종료 와이드 문자열을 복사하면서, 이어서 추가할 문자를 위해 여유 공간도 예약합니다. ANSI·UTF-8 입력은 현재 이 경로에서 컴파일되지 않으므로 `InitializeFromCString`으로 복사하세요.

### 사용 예

```cpp
FPageString Field;
if (!Field.InitializeWithSlack(L"abc", 8))
{
	return false;
}
Field.Len();  // 3, 여유 공간은 길이에 포함되지 않습니다.
```

<a id="op-index"></a>

## `operator[]`

지정한 인덱스의 UTF-16 코드 유닛을 읽거나 수정합니다. 유효한 범위는 0 이상 `Len()` 미만입니다. `const` 문자열에서는 문자 값을 읽을 수 있습니다.

### 사용 예

```cpp
Text[0];                                   // L'a'
static_cast<const FPageString&>(Text)[0];  // L'a'
```

## `GetAllocatedSize`

할당자가 보고하는 저장 공간의 바이트 수를 구합니다.

### 사용 예

```cpp
Text.GetAllocatedSize();  // 현재 할당된 바이트 수
```

## `CheckInvariants`

디버그 검사로 내부 상태를 점검합니다. 오류 코드 반환용 함수가 아닙니다.

### 사용 예

```cpp
Text.CheckInvariants();  // 내부 상태 검사
```

## `Empty`

문자열을 비웁니다. 인자를 생략하거나 0을 전달하면 기존 용량을 유지합니다. 양수를 전달하면 다음에 저장할 문자 수와 종단 널 한 자리만큼 용량을 요청합니다. 반환 상태로 용량 변경의 성공 여부를 확인하세요.

### 사용 예

```cpp
Text.Empty();  // 성공하면 원소 수 0
```

```cpp
Text.Empty(8);  // 성공하면 원소 수 0
```

## `IsEmpty`

내부 배열의 원소 수가 0인지 검사합니다. 종단 널만 저장된 경우 Len()은 0이어도 이 함수는 false입니다.

### 사용 예

```cpp
Text.IsEmpty();  // false
```

## `Reset`

내용을 비우고 내부 배열 예약 크기를 전달합니다. 성공하면 true입니다.

### 사용 예

```cpp
Text.Reset(NewReservedSize);  // 내용을 비우고 내부 배열 예약 크기를 전달합니다
```

## `Shrink`

현재 원소 수에 맞춰 용량을 줄이고 성공 여부를 반환합니다. 성공 후 기존 버퍼 주소를 다시 얻습니다.

### 사용 예

```cpp
Text.Shrink();  // 성공하면 여유 용량 축소
```

## `IsValidIndex`

0 이상이고 문자열 길이보다 작은 인덱스인지 검사합니다.

### 사용 예

```cpp
Text.IsValidIndex(0);  // true
```

## `AsView`

현재 문자열의 버퍼를 공유하는 읽기 전용 뷰를 얻습니다. 뷰를 사용하는 동안 원본 문자열을 유지하고, 버퍼가 바뀌면 뷰를 다시 얻으세요. 임시 문자열에서는 뷰를 만들 수 없습니다.

### 사용 예

```cpp
FStringView View = Text.AsView();  // L"abcABC"를 복사 없이 읽습니다.
```

```cpp
// MoveTemp(Text).AsView();  // 컴파일 오류: 삭제된 오버로드
```

<a id="op-dereference"></a>

## `operator*`

널 종료 와이드 문자열 주소를 얻습니다.

### 사용 예

```cpp
*Text;  // 널 종료 와이드 문자열 주소를 얻습니다
```

## `GetCharArray`

종단 널을 포함할 수 있는 내부 배열의 참조를 얻습니다. 직접 수정할 때는 문자열의 종단 널을 보존합니다.

### 사용 예

```cpp
Text.GetCharArray();                                   // 종단 널을 저장하는 내부 배열의 참조
static_cast<const FPageString&>(Text).GetCharArray();  // 종단 널을 저장하는 내부 배열의 참조
```

## `Append`

버퍼의 앞에서 지정한 수의 코드 유닛을 읽어 문자열 끝에 붙입니다. 성공하면 `true`입니다.

### 사용 예

```cpp
Text.Append(L"abc", 2);  // 성공하면 Text == L"abcABCab"
```

널 종료 문자열을 끝에 붙입니다. 복사가 성공했는지 반환값으로 확인하세요.

### 사용 예

```cpp
Text.Append(L"abc");  // 성공하면 Text == L"abcABCabc"
```

연속 범위에서 덧붙일 때는 버퍼 주소와 길이를 함께 전달하세요. 현재 범위만 전달하는 방식은 문자 타입을 처리하는 과정에서 컴파일 오류가 발생할 수 있습니다.

### 사용 예

```cpp
FStringView Suffix = L"xyz";
Text.Append(Suffix.GetData(), static_cast<int32>(Suffix.Len()));  // 성공하면 L"abcABCxyz"
```

## `AppendChar`

코드 유닛 하나를 덧붙이고 성공 여부를 반환합니다.

### 사용 예

```cpp
Text.AppendChar(L'A');  // 성공하면 마지막 문자는 L'A'
```

## `InsertAt`

지정한 위치에 문자 하나나 문자열을 끼워 넣는 기능입니다. 현재 두 방식 모두 MSVC C++17에서 컴파일 오류가 발생합니다. 앞에 접두사를 붙이려면 `Concat`으로 결과를 만들고, 성공한 뒤 `Swap`으로 원본을 교체할 수 있습니다.

### 사용 예

```cpp
// Text.InsertAt(0, L'A');     // 현재 컴파일 오류
// Text.InsertAt(0, Prefix);   // Prefix가 FPageString인 경우에도 컴파일 오류
FPageString Result;
if (!FPageString::Concat(L"ID=", Text, Result))
{
	return false;
}
FPageString::Swap(Text, Result);  // Text는 L"ID=abcABC"
```

## `RemoveAt`

Index에서 원소를 지웁니다. Count를 받는 형태는 연속 범위를 제거하며 뒤쪽 원소의 인덱스가 바뀝니다.

### 사용 예

```cpp
Text.RemoveAt(0, 2, false);  // true, Text == L"cABC"
```

## `RemoveFormStart`

범위 입력이 접두사와 일치하면 제거합니다. 함수명은 헤더의 철자를 따릅니다.

### 사용 예

```cpp
Text.RemoveFormStart(InPrefix, ESearchCase::IgnoreCase);  // 접두사가 일치해 제거되면 true
```

## `RemoveFromStart`

접두사가 일치하면 앞에서 제거하고 true를 반환합니다.

### 사용 예

```cpp
Text.RemoveFromStart(L"abc", ESearchCase::IgnoreCase);  // true, Text == L"ABC"
```

```cpp
Text.RemoveFromStart(InPrefix, ESearchCase::IgnoreCase);  // 접두사가 일치해 제거되면 true
```

```cpp
Text.RemoveFromStart(L"abc", 3, ESearchCase::IgnoreCase);  // true, Text == L"ABC"
```

## `RemoveFromEnd`

문자열 끝에서 접미사를 제거하기 위한 함수입니다. 현재는 접미사가 일치하더라도 원본을 그대로 두고 `false`를 반환합니다.

### 사용 예

```cpp
Text.RemoveFromEnd(CharRange, ESearchCase::IgnoreCase);     // false, 기존 문자열 유지
Text.RemoveFromEnd(L"abc", ESearchCase::IgnoreCase);        // false, 기존 문자열 유지
Text.RemoveFromEnd(SearchString, ESearchCase::IgnoreCase);  // false, 기존 문자열 유지
Text.RemoveFromEnd(L"abc", 3, ESearchCase::IgnoreCase);     // false, 기존 문자열 유지
```

## `PathAppend`

지정한 길이의 경로 조각을 현재 문자열 뒤에 붙입니다. 성공 여부를 확인합니다.

### 사용 예

```cpp
Text.PathAppend(L"abc", 3);  // 성공하면 마지막 경로 조각은 L"abc"
```

## `Concat`

문자열에 문자 하나를 붙이거나, 두 문자열 또는 연속 문자 구간을 이어 결과를 `OutStr`에 저장합니다. 널 종료가 보장되지 않은 버퍼는 길이를 함께 전달하세요. 왼쪽 문자열을 계속 사용하려면 그대로 전달하고, 소유권을 넘겨도 되면 `MoveTemp`로 전달하세요. 성공하면 `true`입니다.

### 사용 예

```cpp
FPageString::Concat(Lhs, L'A', OutStr);  // 성공하면 OutStr에 두 입력을 이어 쓴 결과
```

```cpp
FPageString::Concat(MoveTemp(Lhs), L'A', OutStr);  // 성공하면 OutStr에 두 입력을 이어 쓴 결과
```

```cpp
FPageString::Concat(Lhs, Rhs, OutStr);  // 성공하면 OutStr에 두 입력을 이어 쓴 결과
```

```cpp
FPageString::Concat(MoveTemp(Lhs), Rhs, OutStr);  // 성공하면 OutStr에 두 입력을 이어 쓴 결과
```

```cpp
FPageString::Concat(L"abc", 3, Rhs, OutStr);  // 성공하면 OutStr에 두 입력을 이어 쓴 결과
```

```cpp
FPageString::Concat(Lhs, L"abc", 3, OutStr);  // 성공하면 OutStr에 두 입력을 이어 쓴 결과
```

```cpp
FPageString::Concat(MoveTemp(Lhs), L"abc", 3, OutStr);  // 성공하면 OutStr에 두 입력을 이어 쓴 결과
```

```cpp
FPageString::Concat(L"abc", Rhs, OutStr);  // 성공하면 OutStr에 두 입력을 이어 쓴 결과
```

```cpp
FPageString::Concat(Lhs, L"abc", OutStr);  // 성공하면 OutStr에 두 입력을 이어 쓴 결과
```

```cpp
FPageString::Concat(MoveTemp(Lhs), L"abc", OutStr);  // 성공하면 OutStr에 두 입력을 이어 쓴 결과
```

```cpp
FPageString::Concat(LeftRange, Rhs, OutStr);  // 성공하면 OutStr에 두 입력을 이어 쓴 결과
```

```cpp
FPageString::Concat(Lhs, RightRange, OutStr);  // 성공하면 OutStr에 두 입력을 이어 쓴 결과
```

```cpp
FPageString::Concat(MoveTemp(Lhs), RightRange, OutStr);  // 성공하면 OutStr에 두 입력을 이어 쓴 결과
```

## `Swap`

두 객체의 내용을 서로 교환합니다.

### 사용 예

```cpp
FPageString::Swap(First, Second);  // 두 값의 내용 교환
```

<a id="op-path-append"></a>

## `operator/=`

경로 조각을 현재 문자열 뒤에 붙입니다. 할당 실패를 반환값으로 구분할 수 없습니다.

### 사용 예

```cpp
Text /= L"abc";  // 경로 조각을 덧붙인 자기 참조
```

```cpp
Text /= Str;  // 경로 조각을 덧붙인 자기 참조
```

```cpp
// Text /= AnsiBuffer;  // 현재 구현의 제약은 위 설명을 참고하세요
```

(널 종료 ANSICHAR 버퍼). 이 템플릿은 문자 포인터 생성자에 의존합니다.

<a id="op-path-join"></a>

## `operator/`

두 경로 조각을 결합한 새 문자열을 만드는 연산입니다. 현재 결과 문자열을 생성하는 과정에서 컴파일 오류가 발생할 수 있습니다. 경로를 조합하고 성공 여부를 확인하려면 `PathAppend`를 사용하세요.

### 사용 예

```cpp
// Lhs / L"abc";  // 현재 구현의 제약은 위 설명을 참고하세요
// MoveTemp(Lhs) / L"abc";  // 현재 구현의 제약은 위 설명을 참고하세요
// Lhs / Rhs;  // 현재 구현의 제약은 위 설명을 참고하세요
// MoveTemp(Lhs) / Rhs;  // 현재 구현의 제약은 위 설명을 참고하세요
// L"abc" / Rhs;  // 현재 구현의 제약은 위 설명을 참고하세요
```

<a id="op-less-equal"></a>

## `operator<=`

대소문자를 무시하고 비교해 왼쪽 문자열이 사전순으로 앞서거나 두 문자열이 같으면 `true`를 반환합니다.

### 사용 예

```cpp
FPageString Other;
if (!Other.InitializeFromCString(L"ABCabc"))
{
	return false;
}
Text <= Other;      // true
```

```cpp
Text <= L"ABCabc";  // true (Text는 L"abcABC")
```

```cpp
L"ABCabc" <= Text;  // true
```

<a id="op-less"></a>

## `operator<`

대소문자를 무시하고 비교해 왼쪽 문자열이 사전순으로 앞서면 `true`를 반환합니다.

### 사용 예

```cpp
FPageString Other;
if (!Other.InitializeFromCString(L"ABCabc"))
{
	return false;
}
Text < Other;      // false
```

```cpp
Text < L"ABCabc";  // false (Text는 L"abcABC")
```

```cpp
L"ABCabc" < Text;  // false
```

<a id="op-greater-equal"></a>

## `operator>=`

대소문자를 무시하고 비교해 왼쪽 문자열이 사전순으로 뒤에 오거나 두 문자열이 같으면 `true`를 반환합니다.

### 사용 예

```cpp
FPageString Other;
if (!Other.InitializeFromCString(L"ABCabc"))
{
	return false;
}
Text >= Other;      // true
```

```cpp
Text >= L"ABCabc";  // true (Text는 L"abcABC")
```

```cpp
L"ABCabc" >= Text;  // true
```

<a id="op-greater"></a>

## `operator>`

대소문자를 무시하고 비교해 왼쪽 문자열이 사전순으로 뒤에 오면 `true`를 반환합니다.

### 사용 예

```cpp
FPageString Other;
if (!Other.InitializeFromCString(L"ABCabc"))
{
	return false;
}
Text > Other;      // false
```

```cpp
Text > L"ABCabc";  // false (Text는 L"abcABC")
```

```cpp
L"ABCabc" > Text;  // false
```

<a id="op-equal"></a>

## `operator==`

대소문자를 무시하고 비교해 두 문자열이 같으면 `true`를 반환합니다.

### 사용 예

```cpp
FPageString Other;
if (!Other.InitializeFromCString(L"ABCabc"))
{
	return false;
}
Text == Other;      // true
```

```cpp
Text == L"ABCabc";  // true (Text는 L"abcABC")
```

```cpp
L"ABCabc" == Text;  // true
```

<a id="op-not-equal"></a>

## `operator!=`

대소문자를 무시하고 비교해 두 문자열이 다르면 `true`를 반환합니다.

### 사용 예

```cpp
FPageString Other;
if (!Other.InitializeFromCString(L"ABCabc"))
{
	return false;
}
Text != Other;      // false
```

```cpp
Text != L"ABCabc";  // false (Text는 L"abcABC")
```

```cpp
L"ABCabc" != Text;  // false
```

## `Len`

종단 널을 제외한 코드 유닛 수를 반환합니다.

### 사용 예

```cpp
Text.Len();  // 6
```

## `Left`

앞에서 지정한 수만큼 담은 문자열을 반환합니다. 원본을 그대로 전달하면 선택한 구간을 복사하고, `MoveTemp`로 넘기면 원본 버퍼를 결과 문자열로 옮깁니다.

### 사용 예

```cpp
Text.Left(2);  // L"ab"
```

```cpp
MoveTemp(Text).Left(2);  // L"ab"
```

## `LeftInline`

앞에서 Count개를 취합니다. 현재 문자열에 직접 적용합니다.

### 사용 예

```cpp
Text.LeftInline(2, false);  // Text == L"ab"
```

## `LeftChop`

끝에서 지정한 수만큼 제외한 앞부분을 담은 문자열을 반환합니다. 원본을 그대로 전달하면 선택한 구간을 복사하고, `MoveTemp`로 넘기면 원본 버퍼를 결과 문자열로 옮깁니다.

### 사용 예

```cpp
Text.LeftChop(2);  // L"abcA"
```

```cpp
MoveTemp(Text).LeftChop(2);  // L"abcA"
```

## `LeftChopInline`

끝에서 Count개를 제외한 앞부분을 취합니다. 현재 문자열에 직접 적용합니다.

### 사용 예

```cpp
Text.LeftChopInline(2, false);  // Text == L"abcA"
```

## `Right`

끝에서 지정한 수만큼 담은 문자열을 반환합니다. 원본을 그대로 전달하면 선택한 구간을 복사하고, `MoveTemp`로 넘기면 원본 버퍼를 결과 문자열로 옮깁니다.

### 사용 예

```cpp
Text.Right(2);  // L"BC"
```

```cpp
MoveTemp(Text).Right(2);  // L"BC"
```

## `RightInline`

끝에서 Count개를 취합니다. 현재 문자열에 직접 적용합니다.

### 사용 예

```cpp
Text.RightInline(2, false);  // Text == L"BC"
```

## `RightChop`

앞에서 지정한 수만큼 제외한 뒷부분을 담은 문자열을 반환합니다. 원본을 그대로 전달하면 선택한 구간을 복사하고, `MoveTemp`로 넘기면 원본 버퍼를 결과 문자열로 옮깁니다.

### 사용 예

```cpp
Text.RightChop(2);  // L"cABC"
```

```cpp
MoveTemp(Text).RightChop(2);  // L"cABC"
```

## `RightChopInline`

앞에서 Count개를 제외한 뒷부분을 취합니다. 현재 문자열에 직접 적용합니다.

### 사용 예

```cpp
Text.RightChopInline(2, false);  // true, Text == L"cABC"
```

## `Mid`

시작 위치부터 지정한 길이만큼 담은 문자열을 반환합니다. 원본을 그대로 전달하면 선택한 구간을 복사하고, `MoveTemp`로 넘기면 원본 버퍼를 결과 문자열로 옮깁니다. 길이를 생략하면 끝까지 가져옵니다.

### 사용 예

```cpp
Text.Mid(1, 2);  // L"bc"
```

```cpp
MoveTemp(Text).Mid(1, 2);  // L"bc"
```

```cpp
Text.Mid(1);  // L"bcABC"
```

```cpp
MoveTemp(Text).Mid(1);  // L"bcABC"
```

## `MidInline`

Start부터 부분 문자열을 취합니다. Count를 생략하면 끝까지 취합니다. 현재 문자열에 직접 적용합니다.

### 사용 예

```cpp
Text.MidInline(1, 2, false);  // Text == L"bc"
```

## `Find`

지정한 방향으로 부분 문자열을 찾아 첫 일치 오프셋 또는 INDEX_NONE을 반환합니다.

### 사용 예

```cpp
Text.Find(CharRange, ESearchCase::IgnoreCase, ESearchDir::FromStart, INDEX_NONE);     // 첫 일치 위치, 없으면 INDEX_NONE
Text.Find(L"abc", ESearchCase::IgnoreCase, ESearchDir::FromStart, INDEX_NONE);        // 0
Text.Find(SearchString, ESearchCase::IgnoreCase, ESearchDir::FromStart, INDEX_NONE);  // 첫 일치 위치, 없으면 INDEX_NONE
Text.Find(L"abc", 3, ESearchCase::IgnoreCase, ESearchDir::FromStart, INDEX_NONE);     // 0
```

## `Contains`

검색 방향과 대소문자 옵션에 따라 부분 문자열이 들어 있는지 검사합니다.

### 사용 예

```cpp
Text.Contains(CharRange, ESearchCase::IgnoreCase, ESearchDir::FromStart);     // 검색 문자열이 있으면 true
Text.Contains(L"abc", ESearchCase::IgnoreCase, ESearchDir::FromStart);        // true
Text.Contains(SearchString, ESearchCase::IgnoreCase, ESearchDir::FromStart);  // 검색 문자열이 있으면 true
Text.Contains(L"abc", 3, ESearchCase::IgnoreCase, ESearchDir::FromStart);     // true
```

## `FindChar`

앞에서 첫 일치 문자를 찾아 Index에 위치를 기록합니다. 반환값으로 일치 여부를 확인합니다.

### 사용 예

```cpp
int32 FoundIndex = INDEX_NONE;
Text.FindChar(L'A', FoundIndex);  // true, FoundIndex == 3
```

## `FindLastChar`

뒤에서 첫 일치 문자를 찾아 Index에 위치를 기록합니다. 실패하면 false입니다.

### 사용 예

```cpp
int32 FoundIndex = INDEX_NONE;
Text.FindLastChar(L'A', FoundIndex);  // true, FoundIndex == 3
```

## `Equals`

대소문자 옵션을 적용해 두 문자열이 같은지 반환합니다.

### 사용 예

```cpp
Text.Equals(Other, ESearchCase::IgnoreCase);  // 대소문자를 무시했을 때 같으면 true
```

## `Compare`

사전식 비교 결과를 음수, 0, 양수로 반환합니다.

### 사용 예

```cpp
Text.Compare(Other, ESearchCase::IgnoreCase);  // 작으면 음수, 같으면 0, 크면 양수
```

## `Split`

구분자 앞뒤를 두 소유 문자열에 담는 기능입니다. 현재 결과를 기록할 때 지원되지 않는 문자열 대입을 사용합니다. 두 구간을 읽으려면 `AsView().Split(...)`을 사용하고, 결과를 보관하려면 각 뷰를 `InitializeWithLength`로 복사하세요.

### 사용 예

```cpp
FStringView LeftPart;
FStringView RightPart;
Text.AsView().Split(L"c", &LeftPart, &RightPart);  // true, LeftPart는 L"ab", RightPart는 L"ABC"
```

양쪽 결과만 받는 짧은 호출은 구분자 문자열을 값으로 복사합니다. 현재 이 호출에는 구분자의 복사 생성 제약도 적용됩니다.

### 사용 예

```cpp
// Text.Split(InS, &LeftPart, &RightPart);  // 구분자를 값으로 복사하므로 현재 사용이 제한됩니다.
```

구분된 조각을 배열에 모으는 기능은 현재 사용할 수 없습니다. 두 부분을 읽으려면 `AsView().Split(...)`으로 구분자 양쪽의 뷰를 받으세요.

### 사용 예

```cpp
// Text.Split(InS, OutS, ESearchCase::IgnoreCase, ESearchDir::FromStart);  // 현재 구현의 제약은 위 설명을 참고하세요
// Text.Split(InS, OutS);  // 현재 구현의 제약은 위 설명을 참고하세요
```

## `ToUpper`

원본을 보존하고 대문자 문자열을 얻으려는 호출은 현재 복사 생성에 의존합니다. 별도 복사본을 `InitializeWithLength`로 만든 뒤 `ToUpperInline`으로 변환할 수 있습니다.

### 사용 예

```cpp
FPageString Copy;
if (!Copy.InitializeWithLength(*Text, Text.Len()))
{
	return false;
}
Copy.ToUpperInline();  // Copy는 L"ABCABC", Text는 L"abcABC"
```

이동으로 전달한 문자열의 문자를 대문자로 바꾸고 그 버퍼를 결과 문자열로 넘깁니다.

### 사용 예

```cpp
MoveTemp(Text).ToUpper();  // 대문자로 변환한 결과
```

## `ToUpperInline`

현재 버퍼의 문자를 대문자로 바꿉니다.

### 사용 예

```cpp
Text.ToUpperInline();  // Text == L"ABCABC"
```

## `ToLower`

소문자 문자열을 얻는 기능입니다. 현재 원본을 보존하는 호출은 복사 생성에 제약이 있고, 이동으로 호출해도 문자의 대소문자는 그대로입니다.

### 사용 예

```cpp
Text.ToLower();  // 현재 구현은 소문자 변환을 수행하지 않음
```

```cpp
MoveTemp(Text).ToLower();  // 현재 구현은 소문자 변환을 수행하지 않음
```

## `ToLowerInline`

현재 구현의 본문이 비어 있어 문자열이 그대로 유지됩니다.

### 사용 예

```cpp
Text.ToLowerInline();  // Text == L"abcABC" (현재 구현은 변경하지 않음)
```

## `LeftPad`

문자열 왼쪽에 공백을 붙여 지정한 길이를 채우는 기능입니다. 현재 이 호출은 지원되지 않는 문자열 결합 연산에 의존해 사용할 수 없습니다.

### 사용 예

```cpp
// Text.LeftPad(ChCount);  // 현재 구현의 제약은 위 설명을 참고하세요
```

## `RightPad`

문자열 오른쪽에 공백을 붙여 지정한 길이를 채우는 기능입니다. 현재 이 호출은 지원되지 않는 문자열 결합 연산에 의존해 사용할 수 없습니다.

### 사용 예

```cpp
// Text.RightPad(ChCount);  // 현재 구현의 제약은 위 설명을 참고하세요
```

## `IsNumeric`

부호와 소수점 하나를 허용하는 문자 검사를 수행합니다. 정수 변환이나 범위 검사가 필요하면 별도로 처리합니다.

### 사용 예

```cpp
Text.IsNumeric();  // false
```

## `Printf`

와이드 서식 리터럴과 일치하는 가변 인자로 새 문자열을 만듭니다. 현재 구현은 문자 포인터 생성자에 의존합니다.

### 사용 예

```cpp
// FPageString::Printf(L"%d", 42);  // 현재 구현의 제약은 위 설명을 참고하세요
```

## `Appendf`

와이드 서식 리터럴에 맞춘 결과를 뒤에 붙이고 자기 참조를 반환합니다. 현재 구현은 비활성 operator+=에 의존합니다.

### 사용 예

```cpp
// Text.Appendf(L"%d", 42);  // 현재 구현의 제약은 위 설명을 참고하세요
```

## `Replace`

첫 번째 From을 To로 바꿉니다. 출력 포인터로 위치를 받으며 일치가 없으면 INDEX_NONE입니다. 널 문자나 같은 문자 쌍은 거부합니다.

### 사용 예

```cpp
int32 ReplacedIndex = INDEX_NONE;
Text.Replace(L'A', L'B', &ReplacedIndex);  // true, ReplacedIndex == 3, Text == L"abcBBC"
```

## `ReplaceAll`

모든 From을 To로 바꿉니다. 하나 이상 바꾸면 true이며 선택적 출력 포인터로 교체 수를 받습니다.

### 사용 예

```cpp
int32 ReplacementCount = 0;
Text.ReplaceAll(L'A', L'B', &ReplacementCount);  // true, ReplacementCount == 1, Text == L"abcBBC"
```

## `Chr`

문자 하나로 소유 문자열을 만듭니다. 현재 구현은 문자 포인터 생성자에 의존합니다.

### 사용 예

```cpp
// FPageString::Chr(L'A');  // 현재 구현의 제약은 위 설명을 참고하세요
```

## `ChrN`

지정한 횟수만큼 같은 문자를 반복한 소유 문자열을 만듭니다.

### 사용 예

```cpp
FPageString::ChrN(CharacterCount, L'A');  // 같은 문자를 반복한 문자열
```

## `StartsWith`

지정한 접두사로 시작하는지 검사합니다. 기본 비교는 대소문자를 무시합니다.

### 사용 예

```cpp
Text.StartsWith(CharRange, ESearchCase::IgnoreCase);     // 접두사가 일치하면 true
Text.StartsWith(L"abc", ESearchCase::IgnoreCase);        // true
Text.StartsWith(SearchString, ESearchCase::IgnoreCase);  // 접두사가 일치하면 true
Text.StartsWith(L"abc", 3, ESearchCase::IgnoreCase);     // true
```

## `EndsWith`

지정한 접미사로 끝나는지 검사합니다. 기본 비교는 대소문자를 무시합니다.

### 사용 예

```cpp
Text.EndsWith(CharRange, ESearchCase::IgnoreCase);     // 접미사가 일치하면 true
Text.EndsWith(L"abc", ESearchCase::IgnoreCase);        // true, 기본 예제는 대소문자 무시
Text.EndsWith(SearchString, ESearchCase::IgnoreCase);  // 접미사가 일치하면 true
Text.EndsWith(L"abc", 3, ESearchCase::IgnoreCase);     // true, 기본 예제는 대소문자 무시
```

## `Reserve`

문자를 추가하기 전에 용량을 요청합니다. 호출부에 할당 성공 여부를 반환하지 않습니다. 현재 구현은 배열에 없는 Reserve에 의존합니다.

### 사용 예

```cpp
// Text.Reserve(3);  // 현재 구현의 제약은 위 설명을 참고하세요
```

<a id="string-buffer-functions"></a>

## Argus::String의 자유 함수

버퍼를 다른 API에 전달할 때는 `Argus::String::GetData`로 첫 문자의 주소를, `Argus::String::GetNum`으로 종단 널을 제외한 길이를 얻으세요. 일반 문자열에서는 버퍼를 수정할 수 있고, `const` 문자열에서는 읽기 전용 포인터를 얻습니다. 저장 공간이 없으면 주소는 `nullptr`일 수 있습니다. 버퍼를 수정할 때는 종단 널을 보존하고 재할당 후에는 주소를 다시 얻으세요.

### 사용 예

```cpp
WIDECHAR* Buffer = Argus::String::GetData(Text);
Buffer[0] = L'A';                           // Text는 L"AbcABC"
const FPageString& Label = Text;
const WIDECHAR* Data = Argus::String::GetData(Label);
Data[0];                                    // L'A'
Argus::String::GetNum(Label);               // 6
```

## 빠른 참조

`FString<PoolType>`은 `FKrnlString<PoolType>`의 별칭입니다. `FString<>`와 `FPageString`은 페이징 풀을 사용합니다. 문자열이 원본보다 오래 살아야 한다면 소유 문자열에 복사합니다. 반대로 소유 문자열의 일부를 잠시 읽을 때는 `AsView()`를 사용합니다.

- `InitializeFromCString` — 널 종료 ANSI, UTF-8 또는 와이드 문자열을 내부 와이드 버퍼로 복사합니다. 널 입력이나 할당·변환 실패 시 `false`를 반환합니다.
- `InitializeWithLength` — 종료 문자가 없는 입력에 사용합니다. 길이는 입력 코드 유닛 수이며 널 포인터와 음수 길이를 거부합니다. 임시 버퍼에서 변환과 널 종료를 마친 후 기존 값과 교체합니다.
- `Len`, `operator*()` — 길이는 종단 널을 제외합니다. `*Text`는 빈 문자열에서도 널 종료된 와이드 문자열 포인터를 제공합니다.
- `AsView` — 현재 버퍼를 빌립니다. 임시 문자열에서는 호출할 수 없습니다. 소유자가 변경되면 뷰를 다시 얻습니다.
- `Append`와 `AppendChar`로 끝에 내용을 덧붙이고, `RemoveAt`으로 지정한 구간을 지울 수 있습니다. 세 함수 모두 성공하면 `true`를 반환합니다.
- `Left`, `Right`, `Mid` — lvalue에서 소유 문자열을 반환합니다. 부분 뷰만 필요할 때는 `AsView().Mid(...)`를 사용합니다.
- `Empty` — 내용을 비웁니다. 인자가 없거나 0이면 할당을 유지합니다. 양수는 이후 문자와 종단 널을 위한 공간을 요청합니다.

```cpp
bool CopyField(FStringView Field, FPageString& Out)
{
	if (Field.IsEmpty())
	{
		return ContainerSuccess(Out.Empty());
	}
	if (Field.Len() > static_cast<uint32>(TNumericLimits<int32>::Max()))
	{
		return false;
	}

	return Out.InitializeWithLength(Field.GetData(), static_cast<int32>(Field.Len()));
}
```
