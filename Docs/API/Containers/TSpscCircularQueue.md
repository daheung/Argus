# TSpscCircularQueue

생산자 하나와 소비자 하나가 미리 확보한 저장 공간을 반복해서 사용할 때는 `TSpscCircularQueue`가 적합합니다. 용량을 초기화한 뒤 생산자는 끝에 값을 넣고 소비자는 앞에서 값을 꺼냅니다. 초기화, 리셋, 소멸은 두 작업이 멈춘 상태에서 수행하세요. 순회할 때는 읽고 있는 원소가 계속 유효하도록 접근을 조정하세요.

[컨테이너 목록](README.md#클래스별-함수-레퍼런스) · [공개 헤더](../../../Kernel/Public/Containers/KrnlSpscCircularQueue.h)

## 함수 바로가기

| 용도 | 함수 및 연산자 |
| --- | --- |
| 생성과 수명 | [`TKrnlSpscCircularQueue`](#tkrnlspsccircularqueue), [`~TKrnlSpscCircularQueue`](#destructor), [`Initialize`](#initialize), [`InitializeFromCopy`](#initializefromcopy), [`Reset`](#reset) |
| 삭제된 대입 연산자 | [`operator=`](#op-assign) |
| 입력과 포화 처리 | [`Push`](#push), [`PushDropOldestIfFull`](#pushdropoldestiffull) |
| 꺼내기 | [`Pop`](#pop), [`TryPop`](#trypop), [`TryPopConsumer`](#trypopconsumer), [`TryPopByPredicate`](#trypopbypredicate) |
| 상태와 용량 | [`IsEmpty`](#isempty), [`IsFull`](#isfull), [`Num`](#num), [`Max`](#max) |
| 원소 접근과 순회 | [`operator[]`](#op-index), [`At`](#at), [`TryAt`](#tryat), [`PeekFront`](#peekfront), [`Begin`](#begin), [`End`](#end) |
| 검색 | [`Find`](#find), [`FindIndexByPredicate`](#findindexbypredicate) |

## 설계 의도

생산자 하나와 소비자 하나가 미리 확보한 슬롯을 순환해서 사용합니다. 일반 `Push`는 원소를 생성한 뒤 쓰기 인덱스를 공개하고, 소비자는 읽기를 마친 슬롯을 다시 사용할 수 있도록 읽기 인덱스를 전진시킵니다. 저장소와 두 인덱스를 가진 큐의 복사·이동 생성자와 대입 연산자는 명시적으로 삭제되어 있습니다.

가득 찬 상태에서 `Push`는 새 원소를 거부합니다. `PushDropOldestIfFull`은 가장 오래된 원소의 슬롯까지 회수하므로 생산자도 읽기 인덱스를 변경합니다. 이 함수를 사용할 때는 소비자 및 다른 생산자의 접근과 외부에서 직렬화하세요.

## 최근 측정값 두 개만 보관하기

가득 찬 큐에 새 측정값을 넣으면서 가장 오래된 값을 출력으로 받습니다. 예제는 한 스레드에서 실행합니다. 생산자와 소비자가 따로 있다면 이 삽입 호출과 소비 작업이 겹치지 않도록 직렬화하세요.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlSpscCircularQueue.h"

bool KeepRecentSamples()
{
	TSpscCircularQueue<EPoolType::NonPaged, int32> Samples;
	if (!ContainerSuccess(Samples.Initialize(2)))
	{
		return false;
	}
	if (Samples.Push(17) == INDEX_NONE || Samples.Push(23) == INDEX_NONE)
	{
		return false;
	}

	int32 Dropped = 0;
	if (Samples.PushDropOldestIfFull(31, &Dropped) == INDEX_NONE)
	{
		return false;
	}
	// Dropped == 17, 남은 논리 순서 [23, 31]
	return Dropped == 17 && Samples.Num() == 2
		&& Samples.At(0) == 23 && Samples.At(1) == 31;
}
```

## 슬롯 재사용과 논리 인덱스

고정 용량 큐에서 하나를 꺼낸 뒤 값을 더 넣으면 저장 위치가 순환합니다. `At(0)`은 현재 가장 오래된 원소를 가리킵니다. 아래 결과는 한 스레드에서 순서대로 호출했을 때의 상태입니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlSpscCircularQueue.h"

TSpscCircularQueue<EPoolType::NonPaged, int32> Queue;
if (!ContainerSuccess(Queue.Initialize(2)))
{
	return false;
}
int32 DequeuedValue = 0;
Queue.Push(10);               // [10]
Queue.Push(20);               // [10, 20]
Queue.Push(30);               // INDEX_NONE
Queue.TryPop(DequeuedValue);  // true, DequeuedValue == 10
Queue.Push(30);               // [20, 30]
Queue.At(0);                  // 20
Queue.IsFull();               // true
```

### 멤버 예제의 초기 상태

아래에서 이미 생성된 `Queue`를 사용하는 예는 매번 다음 상태에서 시작합니다. 생성과 초기화 예는 새 객체를 사용합니다.

```cpp
TSpscCircularQueue<EPoolType::NonPaged, int32> Queue;
if (!ContainerSuccess(Queue.Initialize(2)))
{
	return false;
}
if (Queue.Push(42) == INDEX_NONE)
{
	return false;
}
```

## `TKrnlSpscCircularQueue`

비어 있는 원형 큐를 만듭니다. 할당을 구분하려면 생성할 때 풀 태그를 지정하고, 생산자와 소비자를 시작하기 전에 `Initialize`로 용량을 확보하세요. 큐 자체의 복사와 이동은 지원하지 않습니다.

### 사용 예

```cpp
TSpscCircularQueue<EPoolType::NonPaged, int32> Queue;  // 초기 용량 0
```

```cpp
TSpscCircularQueue<EPoolType::NonPaged, int32> Events('qIdA');
if (!ContainerSuccess(Events.Initialize(2)))
{
	return false;
}
Events.Push(73);  // 0, 첫 값이 들어간 물리 슬롯
```

<a id="destructor"></a>

## `~TKrnlSpscCircularQueue`

큐의 수명이 끝나면 남아 있는 원소와 저장 공간을 정리합니다. 큐를 파괴하기 전에 생산자와 소비자의 작업이 끝나야 합니다.

### 사용 예

```cpp
{
	TSpscCircularQueue<EPoolType::NonPaged, int32> Local;
}  // 스코프 종료 시 자동 호출됩니다
```

<a id="op-assign"></a>

## `operator=`

큐는 처음 만든 위치에서 사용합니다. 다른 함수에서 같은 큐를 사용하려면 참조로 전달하세요. 큐 전체를 복사하거나 이동하여 대입할 수 없습니다.

### 사용 예

```cpp
// Queue = Other;  // 컴파일 오류: 삭제된 오버로드
// Queue = MoveTemp(Other);  // 컴파일 오류: 삭제된 오버로드
```

## `Initialize`

생산과 소비를 시작하기 전에 양의 용량을 한 번 할당합니다. 성공 여부는 ContainerSuccess로 확인합니다.

### 사용 예

```cpp
Queue.Initialize(8);  // 성공하면 Num() == 0, 초기 용량 8
```

## `InitializeFromCopy`

새 큐에 연속 버퍼의 값을 앞에서부터 복사합니다. 입력이 두 개면 용량과 원소 수도 모두 2가 되며, 다음 항목을 넣으려면 먼저 한 자리를 비워야 합니다. 입력 버퍼와 양의 개수를 전달하고 반환 상태를 확인하세요.

### 사용 예

```cpp
const int32 Input[] = {3, 7};
TSpscCircularQueue<EPoolType::NonPaged, int32> Events;
if (!ContainerSuccess(Events.InitializeFromCopy(Input, 2)))
{
	return false;
}
Events.IsFull();     // true
Events.PeekFront();  // 3
```

## `Reset`

생산·소비를 멈춘 뒤 원소를 파괴하고 인덱스를 초기화합니다. 용량은 유지합니다.

### 사용 예

```cpp
Queue.Reset();  // 생산·소비를 멈춘 뒤 원소를 파괴하고 인덱스를 초기화합니다
```

## `Push`

큐의 끝에 원소를 복사하거나 이동합니다. 성공하면 원소를 넣은 물리 슬롯을 반환합니다. 큐가 가득 찼거나 초기화 전이면 `INDEX_NONE`을 반환하며 입력값을 이동하지 않습니다.

### 사용 예

```cpp
const int32 Next = 70;
Queue.Push(Next);  // 성공하면 물리 슬롯, 가득 차면 INDEX_NONE
```

```cpp
int32 Next = 70;
Queue.Push(MoveTemp(Next));  // 성공하면 물리 슬롯, 가득 차면 INDEX_NONE
```

## `PushDropOldestIfFull`

빈자리가 있으면 끝에 넣고, 가득 찼으면 가장 오래된 원소를 제거한 뒤 새 값을 끝에 넣습니다. 밀려난 값을 받으려면 출력 변수의 주소를 전달하세요. 자리가 남아 있었다면 출력 변수는 그대로입니다. 성공하면 새 값이 들어간 물리 슬롯을 반환합니다. 이 호출이 소비 작업과 겹치지 않도록 직렬화하세요.

### 사용 예

```cpp
int32 DroppedValue = 0;
Queue.PushDropOldestIfFull(Element, &DroppedValue);  // 가득 찼으면 DroppedValue에 가장 오래된 값 저장
```

```cpp
int32 DroppedValue = 0;
Queue.PushDropOldestIfFull(MoveTemp(Element), &DroppedValue);  // 가득 찼으면 DroppedValue에 가장 오래된 값 저장
```

## `Pop`

비어 있지 않은 큐에서 가장 오래된 값을 꺼냅니다.

### 사용 예

```cpp
Queue.Pop();  // 42, 큐가 비어 있음
```

## `TryPop`

맨 앞 값을 기존 OutElement로 옮겨 제거합니다. 비었거나 초기화 전이면 false입니다.

### 사용 예

```cpp
int32 DequeuedValue = 0;
Queue.TryPop(DequeuedValue);  // true, DequeuedValue == 42
```

## `TryPopConsumer`

맨 앞 원소가 있으면 Consumer에 참조를 전달한 뒤 파괴합니다. 콜백 밖에 원소 참조를 보관하지 않습니다.

### 사용 예

```cpp
Queue.TryPopConsumer([](int32& Value)
{
	(void)Value;
});  // 첫 원소가 있으면 콜백 호출 후 제거
```

## `TryPopByPredicate`

오래된 원소부터 검사해 조건에 처음 맞는 값을 출력 변수로 옮깁니다. 나머지 원소의 순서는 유지됩니다. 일치하는 값이 없으면 `false`를 반환하며 출력 변수도 그대로입니다. 출력 변수는 큐 밖에 두고 조건 함수에서는 전달받은 원소만 읽으세요.

### 사용 예

```cpp
int32 DequeuedValue = 0;
Queue.TryPopByPredicate([](int32 Value)
{
	return Value == 42;
}, DequeuedValue);  // true, DequeuedValue == 42
```

## `IsEmpty`

꺼낼 원소가 없으면 `true`입니다.

### 사용 예

```cpp
Queue.IsEmpty();  // false
```

## `IsFull`

추가 삽입 공간이 없는지 검사합니다. 초기화 전에도 true입니다.

### 사용 예

```cpp
Queue.IsFull();  // false
```

## `Num`

현재 저장된 원소 수를 반환합니다.

### 사용 예

```cpp
Queue.Num();  // 1
```

## `Max`

저장할 수 있는 원소 수를 반환합니다.

### 사용 예

```cpp
Queue.Max();  // 2
```

<a id="op-index"></a>

## `operator[]`

가장 오래된 원소를 0으로 세어 지정한 위치의 값을 읽거나 수정합니다. `Push`가 반환한 물리 슬롯과 구분하세요. `const` 큐에서는 읽기만 할 수 있습니다.

### 사용 예

```cpp
Queue[0];                                                                      // 42
static_cast<const TSpscCircularQueue<EPoolType::NonPaged, int32>&>(Queue)[0];  // 42
```

## `At`

가장 오래된 원소부터 센 논리 인덱스로 원소를 참조합니다. 유효 범위는 0 이상 `Num()` 미만입니다. 원소를 제거한 뒤에는 해당 위치의 참조를 다시 얻으세요.

### 사용 예

```cpp
Queue.At(0);                                                                      // 42
static_cast<const TSpscCircularQueue<EPoolType::NonPaged, int32>&>(Queue).At(0);  // 42
```

## `TryAt`

논리 인덱스의 값을 OutElement로 복사합니다. 초기화 전이거나 유효 범위 밖이면 false입니다.

### 사용 예

```cpp
int32 ReadValue = 0;
Queue.TryAt(0, ReadValue);  // true, ReadValue == 42
```

## `PeekFront`

비어 있지 않은 큐의 첫 원소를 제거하지 않고 참조합니다.

### 사용 예

```cpp
Queue.PeekFront();                                                                      // 42, 원소 수는 1
static_cast<const TSpscCircularQueue<EPoolType::NonPaged, int32>&>(Queue).PeekFront();  // 42, 원소 수는 1
```

## `Find`

첫 일치 위치를 Index에 기록하고 일치 여부를 반환합니다.

### 사용 예

```cpp
int32 FoundIndex = INDEX_NONE;
Queue.Find(42, FoundIndex);  // true, FoundIndex == 0
```

첫 일치 위치 또는 INDEX_NONE을 반환합니다.

### 사용 예

```cpp
Queue.Find(42);  // 0
Queue.Find(99);  // INDEX_NONE
```

## `FindIndexByPredicate`

조건을 만족하는 첫 논리 인덱스를 반환합니다. 일치가 없으면 INDEX_NONE입니다.

### 사용 예

```cpp
Queue.FindIndexByPredicate([](int32 Value)
{
	return Value == 42;
});  // 0
```

## `Begin`

첫 논리 위치를 가리키는 반복자를 얻습니다. End()와 비교한 뒤 역참조합니다.

### 사용 예

```cpp
Queue.Begin();                                                                      // 첫 위치의 반복자
static_cast<const TSpscCircularQueue<EPoolType::NonPaged, int32>&>(Queue).Begin();  // 첫 위치의 반복자
```

## `End`

마지막 원소 다음 위치를 가리키는 반복자를 얻어 순회 종료를 검사합니다.

### 사용 예

```cpp
Queue.End();                                                                      // 마지막 원소 다음 위치의 반복자
static_cast<const TSpscCircularQueue<EPoolType::NonPaged, int32>&>(Queue).End();  // 마지막 원소 다음 위치의 반복자
```

## 빠른 참조

하위 타입 `TSpscCircularQueue<PoolType, ElementType>`의 `Push`는 저장 슬롯 인덱스 또는 `INDEX_NONE`을 반환합니다. `PushDropOldestIfFull`은 가득 차면 가장 오래된 원소를 제거하고 삽입합니다. 이 연산은 소비자 쪽 인덱스도 변경하므로 소비 작업과 겹치지 않도록 직렬화합니다. [원형 큐 구현](../../../Kernel/Public/Containers/KrnlSpscCircularQueue.h)
