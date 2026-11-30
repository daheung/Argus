# TArray

처리할 항목 수가 실행 중에 달라지고 인덱스로 개별 항목에 접근해야 한다면 `TArray`를 사용할 수 있습니다. 원소를 추가한 뒤에는 반환값을 `INDEX_NONE`과 비교하세요. 첫 원소의 인덱스인 0도 성공을 나타냅니다. 재할당이나 원소 이동 후에는 포인터와 반복자를 다시 얻으세요.

[컨테이너 목록](README.md#클래스별-함수-레퍼런스) · [공개 헤더](../../../Kernel/Public/Containers/KrnlArray.h)

## 함수 바로가기

| 용도 | 함수 및 연산자 |
| --- | --- |
| 생성과 수명 | [`TKrnlArray`](#tkrnlarray), [`~TKrnlArray`](#destructor), [`Initialize`](#initialize), [`InitializeFromCopy`](#initializefromcopy) |
| 원소와 버퍼 접근 | [`At`](#at), [`Last`](#last), [`operator[]`](#op-index), [`GetData`](#getdata), [`GetAllocation`](#getallocation), [`Begin`](#begin), [`End`](#end) |
| 길이와 상태 | [`Num`](#num), [`Max`](#max), [`GetNum`](#getnum), [`GetMax`](#getmax), [`Slack`](#slack), [`Tag`](#tag), [`IsEmpty`](#isempty), [`GetAllocatedSize`](#getallocatedsize), [`CheckInvariants`](#checkinvariants), [`CheckIndex`](#checkindex) |
| 용량 변경 | [`Empty`](#empty), [`Shrink`](#shrink), [`ResizeGrow`](#resizegrow), [`ResizeAllocation`](#resizeallocation) |
| 삽입과 제거 | [`Push`](#push), [`Insert`](#insert), [`Pop`](#pop), [`PopAt`](#popat), [`RemoveAt`](#removeat) |
| 검색 | [`Find`](#find), [`FindIndexByPredicate`](#findindexbypredicate) |
| 초기화되지 않은 슬롯 | [`PushUninitialized`](#pushuninitialized), [`SetNumUninitialized`](#setnumuninitialized), [`InsertUninitializedImpl`](#insertuninitializedimpl) |
| 교환 | [`Swap`](#swap), [`TrySwap`](#tryswap) |
| 구현 제약이 있는 API | [`InitializeFromMove`](#initializefrommove), [`RemoveAtLast`](#removeatlast), [`FindAll`](#findall), [`FindAllByPredicate`](#findallbypredicate) |

## 설계 의도

기본 생성자는 길이와 용량이 0인 배열을 만듭니다. 풀에서 공간을 확보하는 시점을 호출자가 정하고 실패를 처리할 수 있도록 초기 용량은 `Initialize`로 요청합니다. `Num()`은 생성된 원소 수이고 `Max()`는 현재 용량입니다. 원소를 추가해 용량을 넘기면 버퍼가 바뀔 수 있습니다.

같은 타입의 풀 기반 선형 할당자를 쓰는 배열은 이동 생성할 때 기존 버퍼를 인수하고 원본을 비웁니다. 두 배열을 교환할 때는 호출자가 요구하는 보장에 따라 함수를 선택합니다.

| 할당 블록을 그대로 교환할 수 있는가? | `Swap` | `TrySwap` |
| --- | --- | --- |
| 예 | 실패 없이 교환하며 반환값은 `void` | 내부에서 `Swap`을 호출한 뒤 `true` 반환 |
| 아니요 | `static_assert`에 의해 호출 코드의 컴파일 실패 | 실패 가능한 교환 경로는 아직 미구현이므로 두 배열을 유지하고 `false` 반환 |

## 배열에 우선 처리 항목 삽입하기

요청 ID 100과 300 사이에 200을 삽입한 뒤, 처리한 100을 제거합니다. 삽입 결과는 새 인덱스이며, 제거 후에는 뒤쪽 원소의 인덱스가 한 칸씩 당겨집니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlArray.h"

bool CheckRequestOrder()
{
	const int32 InitialIds[] = {100, 300};
	TNonPageArray<int32> Ids;
	if (!ContainerSuccess(Ids.InitializeFromCopy(InitialIds, 2)))
	{
		return false;
	}

	const int32 InsertedIndex = Ids.Insert(200, 1);  // 성공하면 1, [100, 200, 300]
	if (InsertedIndex == INDEX_NONE)
	{
		return false;
	}

	int32 Completed = 0;
	// 첫 항목을 꺼내면 Completed는 100이고 배열에는 [200, 300]이 남습니다.
	if (!Ids.PopAt(0, Completed))
	{
		return false;
	}
	return Ids.Num() == 2 && Ids[0] == 200 && Ids.Find(300) == 1;
}
```

## 배열 생성, 검색, 제거

세 개의 슬롯을 예약하고 두 값을 넣습니다. 아래에서 `Num()`은 실제 원소 수이고 `Max()`는 예약한 용량입니다. 값을 제거하면 뒤에 있던 원소의 인덱스도 바뀝니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlArray.h"

TNonPageArray<int32> Items;
if (!ContainerSuccess(Items.Initialize(3)))
{
	return false;
}
Items.Num();                        // 0
// 삽입에 성공하면 Items는 [10]입니다.
if (Items.Push(10) == INDEX_NONE)
{
	return false;
}
// 삽입에 성공하면 Items는 [10, 42]입니다.
if (Items.Push(42) == INDEX_NONE)
{
	return false;
}

Items.Find(42);                     // 1
Items.Find(99);                     // INDEX_NONE
Items.RemoveAt(0);                  // true, [42]
Items[0];                           // 42
Items.Num();                        // 1
```

### 멤버 예제의 초기 상태

아래에서 이미 생성된 `Items`를 사용하는 예는 매번 다음 상태에서 시작합니다. 생성과 초기화 예는 새 객체를 사용합니다.

```cpp
TNonPageArray<int32> Items;
if (!ContainerSuccess(Items.Initialize(8)))
{
	return false;
}
if (Items.Push(10) == INDEX_NONE || Items.Push(42) == INDEX_NONE)
{
	return false;
}
```

## `TKrnlArray`

기본으로 만들면 원소 수와 용량이 모두 0입니다. 할당을 구분해 추적하려면 생성할 때 풀 태그를 지정하세요. 이미 채워진 배열을 이동하면 새 배열이 원소와 저장 공간을 인수하고 원본의 원소 수와 용량은 0이 됩니다.

### 사용 예

```cpp
TNonPageArray<int32> EmptyIds;  // Num() == 0, Max() == 0
```

```cpp
TNonPageArray<int32> Pending('qIdA');  // 이 배열의 풀 할당을 같은 태그로 추적
if (!ContainerSuccess(Pending.Initialize(4)))
{
	return false;
}
if (Pending.Push(73) == INDEX_NONE)
{
	return false;
}
TNonPageArray<int32> Ready(MoveTemp(Pending));
Ready[0];       // 73
Pending.Num();  // 0
Pending.Max();  // 0
```

<a id="destructor"></a>

## `~TKrnlArray`

배열이 스코프를 벗어나면 남은 원소를 소멸시키고 저장 공간을 해제합니다.

### 사용 예

```cpp
{
	TNonPageArray<int32> Local;
}  // 스코프 종료 시 자동 호출됩니다
```

## `Initialize`

빈 배열에 원소를 몇 개까지 담을지 미리 정합니다. 성공하면 `Max()`는 요청한 용량이고 `Num()`은 0입니다. 이미 원소나 예약 공간이 있는 배열에 다시 호출하면 `InvalidState`를 반환합니다.

### 사용 예

```cpp
TNonPageArray<int32> Ids;
if (!ContainerSuccess(Ids.Initialize(8)))
{
	return false;
}
Ids.Num();  // 0
Ids.Max();  // 8
```

## `InitializeFromCopy`

연속 버퍼의 값을 새 배열에 복사합니다. 성공하면 입력 순서대로 원소를 읽을 수 있고, 원본 버퍼는 그대로 사용할 수 있습니다. 원소 수와 용량이 모두 0인 배열에서 호출하고 `ContainerSuccess`로 결과를 확인하세요.

### 사용 예

```cpp
const int32 Input[] = {3, 7};
TNonPageArray<int32> Copy;
if (!ContainerSuccess(Copy.InitializeFromCopy(Input, 2)))
{
	return false;
}
Copy[1];  // 7
```

## `InitializeFromMove`

목적 배열의 원소 수와 용량이 모두 0일 때 호출하세요. 원소 타입이 같으면 기존 할당 블록의 인수를 먼저 시도합니다. 블록을 인수할 수 없으면 새 버퍼에 원소를 재배치합니다. 서로 다른 타입에서는 목적 원소를 원본 바이트로 생성할 수 있고 원본의 소멸이 trivial할 때 구간 전체를 한 번에 옮깁니다. 성공하면 원본 배열의 원소 수와 용량은 0입니다. 현재 기본 할당자를 사용하는 같은 원소 타입의 배열끼리는 MSVC C++17에서 블록 인수 조건을 컴파일할 때 오류가 발생합니다. 같은 타입의 배열을 새로 만들면서 소유권을 넘길 때는 이동 생성자를 사용할 수 있습니다. [타입 판정과 이동 예제](../TypeTraits/README.md#tisbitwiseconstructible)

### 사용 예

```cpp
TNonPageArray<uint32> Destination;
if (!ContainerSuccess(Destination.InitializeFromMove(Items)))
{
	return false;
}
Destination[1];  // 42u
Items.Num();     // 0
```

## `At`

지정한 위치의 원소를 참조합니다. 일반 배열에서는 그 참조로 값을 바꿀 수 있고, `const` 배열에서는 읽을 수 있습니다. 인덱스는 0 이상 `Num()` 미만이어야 합니다.

### 사용 예

```cpp
Items.At(0);                                            // 10
static_cast<const TNonPageArray<int32>&>(Items).At(0);  // 10
```

## `Last`

비어 있지 않은 배열의 마지막 원소를 참조합니다. 일반 배열에서는 값을 바꿀 수 있습니다. 읽기 전에 `IsEmpty()`로 원소가 있는지 확인하세요.

### 사용 예

```cpp
Items.Last();                                            // 42
static_cast<const TNonPageArray<int32>&>(Items).Last();  // 42
```

<a id="op-index"></a>

## `operator[]`

0부터 시작하는 인덱스로 원소를 읽거나 수정합니다. `const` 배열에서는 값을 읽을 수 있습니다. 외부에서 받은 인덱스는 `CheckIndex`로 먼저 확인하세요.

### 사용 예

```cpp
Items[0];                                            // 10
static_cast<const TNonPageArray<int32>&>(Items)[0];  // 10
```

## `Num`

현재 저장된 원소 수를 반환합니다.

### 사용 예

```cpp
Items.Num();  // 2
```

## `Max`

현재 저장 공간에 재할당 없이 담을 수 있는 전체 원소 수를 반환합니다. 이미 사용한 슬롯도 포함합니다.

### 사용 예

```cpp
Items.Max();  // 8
```

## `CheckInvariants`

디버그 검사로 내부 상태를 점검합니다. 오류 코드 반환용 함수가 아닙니다.

### 사용 예

```cpp
Items.CheckInvariants();  // 내부 상태 검사
```

## `CheckIndex`

0 이상이고 현재 원소 수보다 작은 인덱스인지 검사합니다.

### 사용 예

```cpp
Items.CheckIndex(0);  // true
```

## `IsEmpty`

배열에 원소가 없으면 `true`입니다. 용량을 예약한 뒤에도 첫 원소를 넣기 전까지는 비어 있습니다.

### 사용 예

```cpp
Items.IsEmpty();  // false
```

## `GetAllocatedSize`

할당자가 보고하는 저장 공간의 바이트 수를 구합니다.

### 사용 예

```cpp
Items.GetAllocatedSize();  // 현재 할당된 바이트 수
```

## `GetAllocation`

할당된 연속 저장소의 시작 주소를 얻습니다. 재할당 후에는 다시 얻습니다.

### 사용 예

```cpp
Items.GetAllocation();                                            // 저장소 시작 주소
static_cast<const TNonPageArray<int32>&>(Items).GetAllocation();  // 저장소 시작 주소
```

## `GetData`

연속 원소 버퍼의 시작 주소를 얻습니다. 유효한 원소 수는 Num()입니다.

### 사용 예

```cpp
Items.GetData();                                            // 버퍼 시작 주소
static_cast<const TNonPageArray<int32>&>(Items).GetData();  // 버퍼 시작 주소
```

## `GetNum`

현재 원소 수를 반환합니다.

### 사용 예

```cpp
Items.GetNum();  // 2
```

## `GetMax`

현재 할당 용량을 원소 단위로 반환합니다.

### 사용 예

```cpp
Items.GetMax();  // 8
```

## `Slack`

재할당 없이 추가 가능한 슬롯 수인 Max() - Num()을 반환합니다.

### 사용 예

```cpp
Items.Slack();  // 6
```

## `Tag`

할당에 사용하는 커널 풀 태그를 반환합니다.

### 사용 예

```cpp
Items.Tag();  // 메모리 할당에 적용되는 풀 태그
```

## `Empty`

원소를 모두 제거합니다. Slack이 0이면 할당을 유지합니다. 용량 변경이 실패할 수 있으므로 반환 상태를 확인합니다.

### 사용 예

```cpp
Items.Empty(8);  // 성공하면 원소 수 0
```

## `Shrink`

현재 원소 수에 맞춰 용량을 줄이고 성공 여부를 반환합니다. 성공 후 기존 버퍼 주소를 다시 얻습니다.

### 사용 예

```cpp
Items.Shrink();  // 성공하면 여유 용량 축소
```

## `ResizeGrow`

Count개를 추가할 공간을 확보하는 성장 경로입니다. 원소 생성은 별도이며 실패하면 false입니다.

### 사용 예

```cpp
Items.ResizeGrow(2);  // 성공하면 추가 슬롯을 위한 공간 확보
```

## `ResizeAllocation`

저장 용량을 NewMax로 조정합니다. 기존 원소 수 이상의 용량을 지정하고 성공 여부를 확인합니다.

### 사용 예

```cpp
Items.ResizeAllocation(12);  // 성공하면 Max() == 12, Num() == 2
```

## `Push`

배열 끝에 원소 하나를 추가합니다. 기존 값을 그대로 사용하려면 복사하고, 값의 자원을 배열에 넘기려면 `MoveTemp`로 전달하세요. 성공하면 새 원소의 인덱스, 실패하면 `INDEX_NONE`을 반환합니다.

### 사용 예

```cpp
const int32 Next = 70;
Items.Push(Next);  // 2, 삽입 후 Num() == 3
```

```cpp
int32 Next = 70;
Items.Push(MoveTemp(Next));  // 2, 삽입 후 Num() == 3
```

## `Insert`

지정한 인덱스부터 새 원소가 들어가도록 뒤쪽 원소를 밀어냅니다. 값 하나를 복사하거나 이동할 수 있고, 버퍼와 개수를 전달하면 여러 값을 입력 순서대로 삽입합니다. 성공하면 첫 삽입 위치, 실패하면 `INDEX_NONE`을 반환합니다.

### 사용 예

```cpp
const int32 Urgent = 7;
Items.Insert(Urgent, 0);  // 성공하면 0, 실패하면 INDEX_NONE
```

```cpp
int32 Urgent = 7;
Items.Insert(MoveTemp(Urgent), 0);  // 성공하면 0, 실패하면 INDEX_NONE
```

```cpp
const int32 Prefix[] = {3, 7};
Items.Insert(Prefix, 2, 0);  // 성공하면 0, 실패하면 INDEX_NONE
```

## `Pop`

비어 있지 않은 배열에서 마지막 값을 꺼내 반환합니다. `false`를 전달하면 제거 후에도 기존 용량을 유지합니다.

### 사용 예

```cpp
Items.Pop(false);  // 42, 남은 원소 [10]
```

여러 개를 꺼내면 배열 끝의 연속 구간을 원래 순서대로 담은 새 배열을 반환합니다. 개수가 유효하지 않거나 결과 배열을 할당할 수 없으면 빈 배열을 반환합니다. 할당 실패만 구분하려면 출력 플래그를 전달하세요.

### 사용 예

```cpp
bool bAllocationFailed = false;
Items.Pop(2, false, &bAllocationFailed);  // 성공하면 반환 배열 [10, 42], 원본 배열은 비어 있음
```

## `PopAt`

Index의 원소를 OutElement로 옮겨 제거합니다. 범위를 벗어나면 false입니다.

### 사용 예

```cpp
int32 RemovedValue = 0;
Items.PopAt(0, RemovedValue);  // true, RemovedValue == 10, 남은 원소 [42]
```

## `RemoveAt`

지정한 위치에서 원소 하나 또는 연속한 여러 개를 지웁니다. 뒤쪽 원소는 빈자리로 당겨지고 상대 순서를 유지합니다. 여러 원소를 지울 때 세 번째 인자로 `false`를 전달하면 용량을 유지합니다.

### 사용 예

```cpp
Items.RemoveAt(0);  // true, 남은 원소 [42]
```

```cpp
Items.RemoveAt(0, 2, false);  // true, 빈 배열
```

## `RemoveAtLast`

배열 끝의 원소를 하나 또는 여러 개 제거하는 기능입니다. 현재 두 호출 모두 인스턴스화하면 컴파일 오류가 발생합니다. 마지막 원소를 지우려면 배열이 비어 있는지 확인한 뒤 `RemoveAt`에 마지막 인덱스를 전달하세요.

### 사용 예

```cpp
if (!Items.IsEmpty())
{
	Items.RemoveAt(Items.Num() - 1);  // [10, 42]에서 42를 제거해 [10]이 남습니다.
}
```

## `Find`

첫 일치 위치를 Index에 기록하고 일치 여부를 반환합니다.

### 사용 예

```cpp
int32 FoundIndex = INDEX_NONE;
Items.Find(42, FoundIndex);  // true, FoundIndex == 1
```

첫 일치 위치 또는 INDEX_NONE을 반환합니다.

### 사용 예

```cpp
Items.Find(42);  // 1
Items.Find(99);  // INDEX_NONE
```

## `FindIndexByPredicate`

조건을 만족하는 첫 논리 인덱스를 반환합니다. 일치가 없으면 INDEX_NONE입니다.

### 사용 예

```cpp
Items.FindIndexByPredicate([](int32 Value)
{
	return Value == 42;
});  // 1
```

## `FindAll`

FindAllByPredicate에 위임하므로 현재 반환값은 항상 0입니다.

### 사용 예

```cpp
Items.FindAll(42);  // 0, 현재 구현은 일치 개수를 계산하지 않음
```

## `FindAllByPredicate`

현재 본문은 조건을 평가하지 않고 항상 0을 반환합니다.

### 사용 예

```cpp
Items.FindAllByPredicate([](int32 Value)
{
	return Value == 42;
});  // 0, 현재 구현은 조건을 평가하지 않음
```

## `PushUninitialized`

원소 생성 없이 Count개 슬롯을 추가합니다. 첫 인덱스 또는 INDEX_NONE을 반환합니다. 읽거나 소멸하기 전에 원소를 구성합니다.

### 사용 예

```cpp
Items.PushUninitialized(2);  // 첫 새 슬롯의 인덱스, 실패하면 INDEX_NONE
```

## `SetNumUninitialized`

논리 원소 수를 조정하고 성공 여부를 반환합니다. 증가한 구간의 초기화는 호출자가 맡습니다.

### 사용 예

```cpp
Items.SetNumUninitialized(NewNum, false);  // 성공하면 논리 원소 수는 NewNum
```

## `InsertUninitializedImpl`

지정한 위치에 초기화되지 않은 슬롯을 삽입합니다. 성공하면 새 범위에 원소를 구성합니다.

### 사용 예

```cpp
Items.InsertUninitializedImpl(0, 2);  // 성공하면 인덱스 0부터 슬롯 2개 확보
```

## `Swap`

**`Swap`은 실패할 수 없는 교환만 허용합니다.** 호출을 인스턴스화할 때 `static_assert`로 `TCanSwapAllocationBlocks<AllocatorA, AllocatorB>::Value`를 검사합니다. 현재 이 조건은 두 할당자가 `TKrnlElLinearAllocator`이고 원소 타입, 크기 타입, 풀 타입이 모두 같을 때만 참입니다. 하나라도 맞지 않으면 해당 호출은 컴파일에 실패합니다. [할당 블록 교환 조건과 예제](../TypeTraits/README.md#tcanswapallocationblocks)

조건을 만족하면 할당 블록의 소유권, 원소 수, 용량만 맞바꿉니다. 각 원소는 기존 주소에 그대로 있고 새 메모리 할당이나 원소별 이동·소멸이 없으므로 원소 수에 관계없이 상수 시간에 끝납니다. 자기 자신과의 교환은 즉시 반환합니다.

### 사용 예

```cpp
TNonPageArray<int32> First, Second;
TPageArray<int32> Paged;
TNonPageArray<int32>::Swap(First, Second); // 같은 할당자 타입이므로 교환 가능
// TNonPageArray<int32>::Swap(First, Paged); // 풀 타입이 달라 static_assert 실패
```

## `TrySwap`

**`TrySwap`은 실패할 수 있는 교환까지 표현하도록 설계한 API입니다.** 반환값은 교환의 성공 여부입니다. 같은 타입 특성을 `if constexpr`로 검사하므로 실패 없는 교환 조건이 성립하면 내부에서 `Swap(First, Second)`를 호출하고 `true`를 반환합니다.

조건이 거짓이면 컴파일러가 내부의 `Swap` 호출을 인스턴스화하지 않으므로 `TrySwap` 호출은 컴파일됩니다. 이 조합을 처리할 실패 가능한 교환 경로는 아직 구현되지 않았습니다. 현재는 교환을 시도하지 않고 `false`를 반환하므로 두 배열의 원소, 길이, 용량이 모두 유지됩니다.

### 사용 예

```cpp
TNonPageArray<int32> First, Second;
TPageArray<int32> Paged;
const bool bSamePool = TNonPageArray<int32>::TrySwap(First, Second); // Swap 호출 후 true
const bool bCrossPool = TNonPageArray<int32>::TrySwap(First, Paged); // 현재 구현은 false
```

## `Begin`

첫 논리 위치를 가리키는 반복자를 얻습니다. End()와 비교한 뒤 역참조합니다.

### 사용 예

```cpp
Items.Begin();                                            // 첫 위치의 반복자
static_cast<const TNonPageArray<int32>&>(Items).Begin();  // 첫 위치의 반복자
```

## `End`

마지막 원소 다음 위치를 가리키는 반복자를 얻어 순회 종료를 검사합니다.

### 사용 예

```cpp
Items.End();                                            // 마지막 원소 다음 위치의 반복자
static_cast<const TNonPageArray<int32>&>(Items).End();  // 마지막 원소 다음 위치의 반복자
```

## 빠른 참조

`TArray<PoolType, ElementType, AllocatorType>`에서 처음 두 인자는 필수이며 할당자는 기본값을 제공합니다. 풀을 고정한 별칭은 `TPageArray<T>`와 `TNonPageArray<T>`입니다. 재할당하면 기존 포인터와 참조가 무효화되고, 중간 삽입·삭제는 뒤쪽 원소의 위치를 바꿉니다. [별칭 선언](../../../Kernel/Public/Containers/KrnlContainerForward.h)

- `Initialize` — 원소 수와 용량이 모두 0일 때 초기 용량을 확보합니다. 성공 후 원소 수는 0입니다. 상태·인자·크기·할당 오류를 구분합니다.
- `Num`, `Max`, `GetData`, `operator[]` — 각각 원소 수, 용량, 연속 버퍼 주소, 인덱스 접근을 제공합니다. 읽거나 쓸 수 있는 기존 원소는 `[0, Num())` 범위입니다.
- `Push`, `Insert` — 성공하면 새 원소의 인덱스, 실패하면 `INDEX_NONE`을 반환합니다. 첫 삽입의 성공값은 0입니다.
- `PushUninitialized` — 원소 생성 없이 슬롯을 늘리고 첫 인덱스를 반환합니다. 실패하면 `INDEX_NONE`입니다. 호출자가 원소를 초기화해야 합니다.
- `Find`, `FindIndexByPredicate` — 첫 일치 인덱스 또는 `INDEX_NONE`을 반환합니다. `FindAllByPredicate`는 현재 구현이 항상 0을 반환합니다.
- `Pop`, `PopAt` — 전자는 비어 있지 않은 배열에서 마지막 값을 꺼냅니다. 후자는 지정한 위치의 값을 꺼내며 잘못된 인덱스에서 `false`를 반환합니다.
- `RemoveAt`, `Empty` — 전자는 원소 제거의 성공 여부를 반환합니다. 후자는 모든 원소를 파괴하며 용량 변경 결과를 `EContainerStatus`로 반환합니다.

```cpp
bool AddFirstId(uint32 Id)
{
	TNonPageArray<uint32> Ids;
	if (!ContainerSuccess(Ids.Initialize(8)))
	{
		return false;
	}
	return Ids.Push(Id) != INDEX_NONE;
}
```
