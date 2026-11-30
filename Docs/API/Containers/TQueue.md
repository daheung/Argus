# TQueue

한 생산자가 만든 이벤트를 한 소비자가 도착 순서대로 처리하려면 `TQueue`를 사용할 수 있습니다. 두 작업을 시작하기 전에 용량을 정해 초기화하세요. 큐가 가득 차면 `TryPush()`가 기존 항목을 유지하고 `false`를 반환하므로 호출자가 새 이벤트의 처리 방법을 결정할 수 있습니다.

[컨테이너 목록](README.md#클래스별-함수-레퍼런스) · [공개 헤더](../../../Kernel/Public/Containers/KrnlQueue.h)

## 함수 바로가기

| 용도 | 함수 및 연산자 |
| --- | --- |
| 생성과 용량 설정 | [`TQueue`](#tqueue), [`Initialize`](#initialize) |
| 입력과 출력 | [`TryPush`](#trypush), [`TryPop`](#trypop) |
| 상태 조회 | [`IsEmpty`](#isempty), [`Num`](#num) |

## 설계 의도

생산자 하나가 넣은 순서대로 소비자 하나가 꺼낼 수 있도록 고정 용량 원형 큐를 FIFO 인터페이스로 감쌌습니다. 두 작업을 시작하기 전에 `Initialize`로 슬롯을 확보하므로 처리 도중 큐가 커지면서 풀을 다시 할당하는 일이 없습니다.

가득 차면 `TryPush`가 기존 항목을 모두 보존하고 `false`를 반환합니다. 새 항목의 재시도나 폐기 여부는 생산자가 결정합니다. 생산자 또는 소비자가 여러 개라면 같은 역할의 호출끼리 외부에서 직렬화해야 합니다.

## 가득 찬 큐에서 요청을 잃지 않고 재시도하기

대기 슬롯 두 개를 모두 사용하면 세 번째 요청은 호출자에게 남습니다. 아래 예에서는 소비자가 한 건을 꺼낸 뒤 같은 값을 다시 넣고 처리 순서를 확인합니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlQueue.h"

bool RetryRequest()
{
	TQueue<EPoolType::NonPaged, int32> Queue;
	if (!ContainerSuccess(Queue.Initialize(2)))
	{
		return false;
	}
	if (!Queue.TryPush(101) || !Queue.TryPush(102))
	{
		return false;
	}

	const int32 Pending = 103;
	// 가득 참, [101, 102]
	if (Queue.TryPush(Pending))
	{
		return false;
	}
	int32 Id = 0;
	if (!Queue.TryPop(Id) || Id != 101)
	{
		return false;
	}
	// [102, 103]
	if (!Queue.TryPush(Pending))
	{
		return false;
	}
	return Queue.TryPop(Id) && Id == 102
		&& Queue.TryPop(Id) && Id == 103 && Queue.IsEmpty();
}
```

## 용량 한도와 FIFO 순서

용량을 두 개로 제한한 뒤 세 번째 값을 넣어 보세요. 삽입이 거절되어도 먼저 넣은 두 값은 순서대로 꺼낼 수 있습니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlQueue.h"

TQueue<EPoolType::NonPaged, int32> Queue;
if (!ContainerSuccess(Queue.Initialize(2)))
{
	return false;
}
int32 DequeuedValue = 0;
Queue.TryPush(10);            // true, [10]
Queue.TryPush(20);            // true, [10, 20]
Queue.TryPush(30);            // false, [10, 20]
Queue.TryPop(DequeuedValue);  // true, DequeuedValue == 10
Queue.TryPop(DequeuedValue);  // true, DequeuedValue == 20
Queue.TryPop(DequeuedValue);  // false, 큐가 비어 있음
```

### 멤버 예제의 초기 상태

아래에서 이미 생성된 `Queue`를 사용하는 예는 매번 다음 상태에서 시작합니다. 생성과 초기화 예는 새 객체를 사용합니다.

```cpp
TQueue<EPoolType::NonPaged, int32> Queue;
if (!ContainerSuccess(Queue.Initialize(2)))
{
	return false;
}
if (!Queue.TryPush(42))
{
	return false;
}
```

## `TQueue`

처음 만든 큐는 비어 있습니다. 풀 할당을 추적하려면 생성할 때 태그를 지정하세요. 첫 항목을 넣기 전에 `Initialize`로 저장할 항목 수를 정해야 합니다.

### 사용 예

```cpp
TQueue<EPoolType::NonPaged, int32> Queue;  // 아직 항목을 넣을 수 없습니다.
```

```cpp
TQueue<EPoolType::NonPaged, int32> Jobs('qIdA');
if (!ContainerSuccess(Jobs.Initialize(2)))
{
	return false;
}
Jobs.TryPush(73);  // true, 첫 항목은 73
```

## `Initialize`

생산과 소비를 시작하기 전에 양의 용량을 한 번 할당합니다. 성공 여부는 ContainerSuccess로 확인합니다.

### 사용 예

```cpp
Queue.Initialize(8);  // 성공하면 Num() == 0, 초기 용량 8
```

## `TryPush`

대기열 끝에 항목 하나를 추가합니다. 값을 복사하거나 `MoveTemp`로 넘길 수 있습니다. 초기화 전이거나 큐가 가득 차면 `false`를 반환하며, 이때는 전달한 값으로 다시 시도할 수 있습니다.

### 사용 예

```cpp
const int32 Next = 70;
Queue.TryPush(Next);  // true, 큐의 원소 수는 2
```

```cpp
int32 Next = 70;
Queue.TryPush(MoveTemp(Next));  // true, 큐의 원소 수는 2
```

## `TryPop`

맨 앞 값을 기존 OutElement로 옮겨 제거합니다. 비었거나 초기화 전이면 false입니다.

### 사용 예

```cpp
int32 DequeuedValue = 0;
Queue.TryPop(DequeuedValue);  // true, DequeuedValue == 42, 큐가 비어 있음
```

## `IsEmpty`

꺼낼 항목이 없으면 `true`입니다.

### 사용 예

```cpp
Queue.IsEmpty();  // false
```

## `Num`

현재 저장된 원소 수를 반환합니다.

### 사용 예

```cpp
Queue.Num();  // 1
```

## 빠른 참조

`TQueue<PoolType, ElementType>`는 고정 용량 FIFO입니다. 생산자와 소비자를 시작하기 전에 `ContainerSuccess(Queue.Initialize(Capacity))`를 확인합니다. 생산자 또는 소비자가 여럿이면 같은 역할의 호출을 외부에서 직렬화합니다.

- `Queue.TryPush(Item)` — 가득 차면 `false`를 반환하고 기존 원소를 유지합니다.
- `Queue.TryPop(OutItem)` — 가장 오래된 원소를 꺼냅니다. 비어 있으면 `false`를 반환합니다.
- `Queue.Num()`, `Queue.IsEmpty()` — 조회 시점의 상태를 반환합니다. 동시 사용 중에는 개별 작업의 성공 여부를 `TryPush`와 `TryPop`의 반환값으로 확인합니다.
