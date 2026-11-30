# FStringView

경로에서 마지막 구간을 찾거나 문자열을 구분자로 나눌 때는 원본을 복사할 필요가 없습니다. `FStringView`는 원본 버퍼의 주소와 길이를 보관하며, 분할 결과도 같은 버퍼를 참조합니다. 원본이 유효한 동안 뷰를 사용하세요. 대소문자를 무시하는 비교는 IRQL이 `APC_LEVEL` 이하일 때 호출하세요.

[컨테이너 목록](README.md#클래스별-함수-레퍼런스) · [공개 헤더](../../../Kernel/Public/Containers/KrnlStringView.h)

## 함수 바로가기

| 용도 | 함수 및 연산자 |
| --- | --- |
| 생성과 접근 | [`TStringView`](#tstringview), [`GetData`](#getdata), [`Len`](#len), [`IsEmpty`](#isempty), [`IsValidIndex`](#isvalidindex), [`operator[]`](#op-index) |
| 구간과 분할 | [`Left`](#left), [`LeftChop`](#leftchop), [`Right`](#right), [`RightChop`](#rightchop), [`Mid`](#mid), [`Split`](#split) |
| 검색과 판별 | [`Find`](#find), [`Contains`](#contains), [`FindChar`](#findchar), [`FindLastChar`](#findlastchar), [`StartsWith`](#startswith), [`EndsWith`](#endswith), [`IsNumeric`](#isnumeric) |
| 비교 | [`Compare`](#compare), [`Equals`](#equals), [`operator==`](#op-equal), [`operator!=`](#op-not-equal), [`operator<`](#op-less), [`operator<=`](#op-less-equal), [`operator>`](#op-greater), [`operator>=`](#op-greater-equal) |

## 설계 의도

뷰는 원본 주소와 코드 유닛 수만 저장합니다. `Left`, `Mid`, `Split`으로 만든 구간도 같은 버퍼를 빌리므로 경로를 여러 조각으로 읽을 때 풀 할당이 없습니다. 각 구간의 끝에는 종단 널이 없을 수 있으므로 다른 API에 전달할 때는 `GetData()`와 `Len()`을 함께 사용하세요.

원본 버퍼가 해제되거나 재할당되면 뷰도 사용할 수 없습니다. 콜백 밖에 구간을 보관해야 한다면 원본이 유효할 때 소유 문자열로 복사하세요. [FString의 길이 지정 복사](FString.md#initializewithlength)

## 파일 경로에서 확장자 확인하기

마지막 경로 구분자를 기준으로 나누면 디렉터리 안에 점이 있어도 파일 이름만 검사할 수 있습니다. 아래 함수는 결과를 즉시 사용하므로 별도의 문자열 할당이 필요하지 않습니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlStringView.h"

bool IsLogFile(FStringView Path)
{
	FStringView FileName = Path;
	FStringView Tail;
	if (Path.Split(L"/", nullptr, &Tail, ESearchCase::CaseSecsitive, ESearchDir::FromEnd))
	{
		FileName = Tail;
	}
	return FileName.EndsWith(L".log", ESearchCase::IgnoreCase);
}

bool CheckPaths()
{
	return IsLogFile(L"archive.v1/kernel/BOOT.LOG")  // true
		&& IsLogFile(L"events.log")                  // true, 구분자가 없는 이름
		&& !IsLogFile(L"archive.log/readme.txt");    // 파일 이름은 readme.txt
}
```

## 복사 없이 경로 분리

구분자 하나를 기준으로 경로를 두 구간으로 나눕니다. 결과의 길이는 코드 유닛 수이며 두 뷰는 원본 리터럴을 참조합니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlStringView.h"

FStringView View = L"alpha/beta";
FStringView LeftPart;
FStringView RightPart;
View.Split(L"/", &LeftPart, &RightPart);  // true
LeftPart.Len();                           // 5, L"alpha" 구간
RightPart.Equals(L"beta");                // true
View.Find(L"gamma");                      // INDEX_NONE
View.Split(L":", &LeftPart, &RightPart);  // false, 기존 출력 유지
```

### 멤버 예제의 초기 상태

아래에서 이미 생성된 `View`를 사용하는 예는 매번 다음 상태에서 시작합니다. 생성과 초기화 예는 새 객체를 사용합니다.

```cpp
FStringView View = L"alpha/beta";
```

## `TStringView`

원본 버퍼를 복사하지 않고 읽을 구간을 정합니다. 기본값은 빈 뷰입니다. 널 종료 문자열은 길이를 자동으로 계산하고, 길이를 함께 주면 종단 널 없이도 그 구간만 읽을 수 있습니다. `UNICODE_STRING`을 전달하면 `Length`를 UTF-16 코드 유닛 수로 환산합니다. 기술자가 유효하지 않으면 빈 뷰를 얻습니다.

### 사용 예

```cpp
FStringView Result{};  // 길이 0의 빈 뷰를 만듭니다
```

```cpp
FStringView Result(L"abc");  // 종단 널까지 길이를 계산하고 입력을 빌립니다
```

```cpp
FStringView Result(L"abc", 2);  // 종단 널 없이 Count개 코드 유닛을 빌립니다
```

```cpp
FStringView Result(&Descriptor);  // UNICODE_STRING의 바이트 길이를 코드 유닛 수로 환산합니다
```

## `GetData`

빌린 버퍼의 시작 주소입니다. 부분 뷰는 종단 널을 보장하지 않으므로 Len()을 함께 전달합니다.

### 사용 예

```cpp
static_cast<const FStringView&>(View).GetData();  // 버퍼 시작 주소
```

## `Len`

종단 널을 제외한 코드 유닛 수를 반환합니다.

### 사용 예

```cpp
View.Len();  // 10
```

## `IsEmpty`

뷰가 가리키는 구간의 길이가 0이면 `true`입니다.

### 사용 예

```cpp
View.IsEmpty();  // false
```

## `IsValidIndex`

0 이상이고 문자열 길이보다 작은 인덱스인지 검사합니다.

### 사용 예

```cpp
View.IsValidIndex(0);  // true
```

<a id="op-index"></a>

## `operator[]`

0부터 시작하는 인덱스로 코드 유닛 하나를 읽습니다. 접근할 위치가 뷰 안에 있는지는 `IsValidIndex`로 먼저 확인하세요.

### 사용 예

```cpp
static_cast<const FStringView&>(View)[0];  // L'a'
```

## `Compare`

사전식 비교 결과를 음수, 0, 양수로 반환합니다.

### 사용 예

```cpp
View.Compare(L"ALPHA/BETA", ESearchCase::IgnoreCase);  // 0
```

<a id="op-equal"></a>

## `operator==`

대소문자를 무시하고 비교해 두 문자열이 같으면 `true`를 반환합니다.

### 사용 예

```cpp
View == FStringView(L"ALPHA/BETA");  // true (View는 L"alpha/beta")
```

<a id="op-not-equal"></a>

## `operator!=`

대소문자를 무시하고 비교해 두 문자열이 다르면 `true`를 반환합니다.

### 사용 예

```cpp
View != FStringView(L"ALPHA/BETA");  // false (View는 L"alpha/beta")
```

<a id="op-less"></a>

## `operator<`

대소문자를 무시하고 비교해 왼쪽 문자열이 사전순으로 앞서면 `true`를 반환합니다.

### 사용 예

```cpp
View < FStringView(L"ALPHA/BETA");  // false (View는 L"alpha/beta")
```

<a id="op-less-equal"></a>

## `operator<=`

대소문자를 무시하고 비교해 왼쪽 문자열이 사전순으로 앞서거나 두 문자열이 같으면 `true`를 반환합니다.

### 사용 예

```cpp
View <= FStringView(L"ALPHA/BETA");  // true (View는 L"alpha/beta")
```

<a id="op-greater"></a>

## `operator>`

대소문자를 무시하고 비교해 왼쪽 문자열이 사전순으로 뒤에 오면 `true`를 반환합니다.

### 사용 예

```cpp
View > FStringView(L"ALPHA/BETA");  // false (View는 L"alpha/beta")
```

<a id="op-greater-equal"></a>

## `operator>=`

대소문자를 무시하고 비교해 왼쪽 문자열이 사전순으로 뒤에 오거나 두 문자열이 같으면 `true`를 반환합니다.

### 사용 예

```cpp
View >= FStringView(L"ALPHA/BETA");  // true (View는 L"alpha/beta")
```

## `Left`

앞에서 Count개를 취합니다.

### 사용 예

```cpp
View.Left(2);  // L"al" 구간
```

## `RightChop`

앞에서 Count개를 제외한 뒷부분을 취합니다.

### 사용 예

```cpp
View.RightChop(2);  // L"pha/beta" 구간
```

## `Right`

끝에서 Count개를 취합니다.

### 사용 예

```cpp
View.Right(2);  // L"ta" 구간
```

## `LeftChop`

끝에서 Count개를 제외한 앞부분을 취합니다.

### 사용 예

```cpp
View.LeftChop(2);  // L"alpha/be" 구간
```

## `Mid`

Start부터 부분 문자열을 취합니다. Count를 생략하면 끝까지 취합니다.

### 사용 예

```cpp
View.Mid(1);     // L"lpha/beta" 구간
View.Mid(1, 2);  // L"lp" 구간
```

## `FindChar`

앞에서 첫 일치 문자를 찾아 Index에 위치를 기록합니다. 반환값으로 일치 여부를 확인합니다.

### 사용 예

```cpp
int64 FoundIndex = INDEX_NONE;
View.FindChar(L'A', FoundIndex);  // false, FoundIndex == INDEX_NONE
```

## `FindLastChar`

뒤에서 첫 일치 문자를 찾아 Index에 위치를 기록합니다. 실패하면 false입니다.

### 사용 예

```cpp
int64 FoundIndex = INDEX_NONE;
View.FindLastChar(L'A', FoundIndex);  // false, FoundIndex == INDEX_NONE
```

## `Split`

구분자를 찾아 앞뒤 부분을 출력에 기록합니다. 양쪽 중 필요 없는 출력은 nullptr로 둡니다. 구분자가 없으면 false입니다.

### 사용 예

```cpp
FStringView LeftPart;
FStringView RightPart;
View.Split(L"/", &LeftPart, &RightPart, ESearchCase::IgnoreCase, ESearchDir::FromStart);  // true, LeftPart == L"alpha", RightPart == L"beta"
```

## `IsNumeric`

부호와 소수점 하나를 허용하는 문자 검사를 수행합니다. 정수 변환이나 범위 검사가 필요하면 별도로 처리합니다.

### 사용 예

```cpp
View.IsNumeric();  // false
```

## `Equals`

대소문자 옵션을 적용해 두 문자열이 같은지 반환합니다.

### 사용 예

```cpp
View.Equals(L"ALPHA/BETA", ESearchCase::IgnoreCase);  // true
View.Equals(L"alpha", ESearchCase::IgnoreCase);       // false
```

## `StartsWith`

지정한 접두사로 시작하는지 검사합니다. 기본 비교는 대소문자를 무시합니다.

### 사용 예

```cpp
View.StartsWith(L"al", ESearchCase::IgnoreCase);  // true
```

## `EndsWith`

지정한 접미사로 끝나는지 검사합니다. 기본 비교는 대소문자를 무시합니다.

### 사용 예

```cpp
View.EndsWith(L"ta", ESearchCase::IgnoreCase);  // true
```

## `Find`

지정한 방향으로 부분 문자열을 찾아 첫 일치 오프셋 또는 INDEX_NONE을 반환합니다.

### 사용 예

```cpp
View.Find(L"ph", ESearchCase::IgnoreCase, ESearchDir::FromStart, INDEX_NONE);  // 2
```

## `Contains`

검색 방향과 대소문자 옵션에 따라 부분 문자열이 들어 있는지 검사합니다.

### 사용 예

```cpp
View.Contains(L"ph", ESearchCase::IgnoreCase, ESearchDir::FromStart);  // true
```

## 빠른 참조

`using FStringView = TStringView<WIDECHAR>`. 포인터와 UTF-16 코드 유닛 수를 보관합니다. 원본 버퍼는 뷰 및 그 부분 뷰를 사용하는 동안 유효해야 합니다. 부분 뷰의 끝에는 널 문자가 없을 수 있으므로 버퍼를 전달할 때는 `GetData()`와 `Len()`을 함께 사용합니다.

- **널 종료 문자열로 뷰 만들기** — 널 종료 문자열의 길이를 계산합니다. 널 포인터면 빈 뷰가 됩니다.
- **길이를 지정해 뷰 만들기** — 지정한 코드 유닛 수를 그대로 사용합니다. 양수인 경우 그만큼 읽을 수 있는 버퍼가 필요합니다.
- **`UNICODE_STRING`에서 뷰 만들기** — 바이트 단위인 `Length`를 코드 유닛 수로 변환합니다. 버퍼가 없거나 길이가 홀수이거나 최대 길이를 초과하면 빈 뷰가 됩니다.
- `Len`, `IsEmpty`, `IsValidIndex`, `operator[]` — 길이는 `uint32`입니다. 원소를 읽을 수 있는 범위는 `[0, Len())`입니다.
- `Left`, `Right`, `LeftChop`, `RightChop`, `Mid` — 앞·뒤를 취하거나 제거한 부분 뷰를 반환합니다. `Mid(Start)`는 끝까지 취합니다.
- `Compare`, `Equals` — 기본값은 대소문자 구분입니다. 전자는 음수·0·양수로 순서를, 후자는 일치 여부를 반환합니다.
- `Find` — `int64` 오프셋을 반환합니다. 기본값은 대소문자 무시, 앞에서 검색, `INDEX_NONE` 시작 위치입니다. 찾지 못한 경우도 `INDEX_NONE`입니다.
- `Contains`, `StartsWith`, `EndsWith` — 기본적으로 대소문자를 무시합니다. 명시적으로 구분하려면 헤더에 선언된 철자 `ESearchCase::CaseSecsitive`를 사용합니다.
- `Split` — 구분자를 찾으면 이를 제외한 양쪽 뷰를 기록하고 `true`를 반환합니다. 필요 없는 출력에는 `nullptr`를 전달합니다. 실패 시 출력값을 유지합니다.

대소문자를 무시하는 비교는 RTL 문자 변환을 사용하므로 IRQL이 `APC_LEVEL` 이하인 경로에서 호출합니다.

```cpp
FStringView Field = L"mode=active";
FStringView Value;
if (Field.Split(L"=", nullptr, &Value))
{
	// Value는 원본 리터럴의 L"active" 구간을 가리킵니다.
}
```
