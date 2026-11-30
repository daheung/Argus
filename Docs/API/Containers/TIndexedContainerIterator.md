# TIndexedContainerIterator

배열이나 원형 큐를 순서대로 읽을 때는 `Begin()`에서 시작해 `End()`까지 반복자를 이동하세요. 두 위치가 같으면 순회가 끝난 것입니다. 원소를 읽기 전에 먼저 종료 위치인지 확인하면 빈 컨테이너도 같은 코드로 처리할 수 있습니다.

[컨테이너 목록](README.md#클래스별-함수-레퍼런스) · [공개 헤더](../../../Kernel/Public/Containers/KrnlArray.h)

## 함수 바로가기

| 용도 | 함수 및 연산자 |
| --- | --- |
| 생성과 이동 | [`TIndexedContainerIterator`](#tindexedcontaineriterator), [`operator++`](#op-increment), [`operator--`](#op-decrement) |
| 위치 비교 | [`operator==`](#op-equal), [`operator!=`](#op-not-equal) |
| 원소 접근 | [`operator*`](#op-dereference), [`operator->`](#op-arrow) |

## 설계 의도

반복자는 컨테이너 주소와 논리 인덱스를 저장합니다. 증가·감소 연산은 인덱스만 바꾸고, 역참조할 때 컨테이너의 `operator[]`로 원소를 찾습니다. 이 방식으로 배열과 원형 큐가 같은 반복자를 사용하면서 각자의 인덱싱 규칙을 유지합니다.

두 반복자가 같으려면 컨테이너와 인덱스가 모두 같아야 합니다. 반복자가 원소의 수명을 연장하지 않으므로 같은 컨테이너의 `End()`와 비교하고, 순회 중 원소를 제거해 논리 위치가 바뀌면 위치를 다시 구하세요.

## 조건에 맞는 요청 수 세기

배열의 시작 위치에서 한 칸씩 이동하며 ID가 200 이상인 요청만 셉니다. 읽기 전용 배열에서 얻은 반복자를 사용하므로 순회하면서 값을 변경할 수 없습니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlArray.h"

int32 CountHighIds(const TNonPageArray<int32>& Ids)
{
	int32 Count = 0;
	for (auto Iterator = Ids.Begin(); Iterator != Ids.End(); ++Iterator)
	{
		if (*Iterator >= 200)
		{
			++Count;
		}
	}
	return Count;
}

bool CheckCount()
{
	TNonPageArray<int32> Ids;
	// 빈 배열에서는 역참조하지 않음
	if (CountHighIds(Ids) != 0)
	{
		return false;
	}
	const int32 Input[] = {100, 200, 310};
	if (!ContainerSuccess(Ids.InitializeFromCopy(Input, 3)))
	{
		return false;
	}
	return CountHighIds(Ids) == 2;             // 200, 310
}
```

## 반복자로 원소 순회

첫 원소에서 시작해 종료 위치에 도달하기 전까지만 역참조하세요. 원소 두 개를 방문한 뒤에는 반복자가 `End()`와 같습니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlArray.h"

TNonPageArray<int32> Items;
const int32 Values[] = {10, 20};
if (!ContainerSuccess(Items.InitializeFromCopy(Values, 2)))
{
	return false;
}
auto Iterator = Items.Begin();
*Iterator;                                // 10
++Iterator;
*Iterator;                                // 20
++Iterator;
Iterator == Items.End();                  // true
```

아래 멤버별 사용 예는 각각 독립된 호출입니다.

## `TIndexedContainerIterator`

컨테이너와 시작 인덱스를 지정해 순회를 시작합니다.

### 사용 예

```cpp
TNonPageArray<int32>::TIterator Iterator(Items, 0);  // 컨테이너와 시작 인덱스를 지정해 순회를 시작합니다
```

<a id="op-increment"></a>

## `operator++`

다음 원소로 한 칸 이동합니다. `++Iterator`는 이동한 위치를 가리키고, `Iterator++`의 결과를 보관하면 이동 전 위치를 다시 읽을 수 있습니다.

### 사용 예

```cpp
auto Iterator = Items.Begin();
auto PreviousIterator = Iterator++;  // PreviousIterator는 첫 번째 원소, Iterator는 두 번째 원소
++PreviousIterator;                  // PreviousIterator도 두 번째 원소
PreviousIterator == Iterator;        // true
```

<a id="op-decrement"></a>

## `operator--`

이전 원소로 한 칸 이동합니다. 시작 위치에서 감소시키지 않습니다.

### 사용 예

```cpp
--Iterator;  // 이전 위치로 이동
```

<a id="op-equal"></a>

## `operator==`

같은 컨테이너의 같은 인덱스를 가리키면 `true`입니다. 반복자가 해당 컨테이너의 `End()`와 같으면 순회가 끝난 것입니다.

### 사용 예

```cpp
Iterator == Other;  // 두 값이 같으면 true
```

<a id="op-not-equal"></a>

## `operator!=`

컨테이너나 인덱스가 다르면 `true`입니다. 순회할 때는 같은 컨테이너에서 얻은 `End()`와 비교하세요.

### 사용 예

```cpp
Iterator != Other;  // 두 값이 다르면 true
```

<a id="op-dereference"></a>

## `operator*`

현재 위치의 원소 참조를 얻습니다. End()에서는 호출할 수 없습니다.

### 사용 예

```cpp
*Iterator;  // 현재 위치의 원소 참조를 얻습니다
```

<a id="op-arrow"></a>

## `operator->`

현재 객체 또는 원소의 주소를 얻어 멤버에 접근합니다. 먼저 유효한 위치인지 확인합니다.

### 사용 예

```cpp
Iterator.operator->();  // 가리키는 원소 또는 객체의 주소
```
