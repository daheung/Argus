# TKrnlWeakPtr

콜백에서 다른 객체를 참조하되 그 객체의 수명을 연장할 필요가 없다면 약한 참조를 보관하세요. 콜백을 실행할 때 `ToSharedPtr()`로 강한 참조를 얻고 결과가 유효한 경우에만 객체에 접근합니다. 그 사이에 객체가 소멸했다면 빈 핸들을 받습니다.

[컨테이너 목록](README.md#클래스별-함수-레퍼런스) · [공개 헤더](../../../Kernel/Public/Containers/KrnlSmartPointer.h)

## 함수 바로가기

| 용도 | 함수 및 연산자 |
| --- | --- |
| 생성과 대입 | [`TKrnlWeakPtr`](#tkrnlweakptr), [`operator=`](#op-assign) |
| 승격과 해제 | [`ToSharedPtr`](#tosharedptr), [`Reset`](#reset) |

## 설계 의도

약한 핸들은 참조 제어 블록을 유지하면서 객체의 강한 참조 수는 늘리지 않습니다. 따라서 콜백이 관찰용 핸들을 오래 보관해도 마지막 소유자가 객체를 정리할 수 있습니다.

객체를 사용할 시점에 `ToSharedPtr()`로 승격하세요. 마지막 강한 참조가 이미 해제되었다면 빈 핸들을 받습니다. 승격에 성공하면 작업이 끝날 때까지 반환된 공유 핸들을 보관해야 객체 수명이 유지됩니다.

## 소유자가 종료된 뒤 콜백에서 조회하기

콜백에 약한 참조를 보관하면 작업 객체의 수명을 연장하지 않습니다. 값을 읽을 때마다 강한 참조로 승격하고, 이미 해제된 객체라면 출력값을 그대로 두고 실패를 반환합니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlSmartPointer.h"

bool TryReadJobId(const TKrnlWeakPtr<int32>& Job, int32& OutId)
{
	TKrnlSharedPtr<int32> Held = Job.ToSharedPtr();
	if (!Held)
	{
		return false;
	}
	OutId = *Held.Get();
	return true;
}

bool CheckJobLifetime()
{
	TUniquePtr<int32> Initial = MakeUnique<EPoolType::NonPaged, int32>(73);
	if (!Initial)
	{
		return false;
	}
	TKrnlSharedPtr<int32> Owner(MoveTemp(Initial));
	if (!Owner)
	{
		return false;
	}
	TKrnlWeakPtr<int32> Job(Owner);
	int32 Id = 0;
	if (!TryReadJobId(Job, Id) || Id != 73)
	{
		return false;
	}
	Owner.Reset();                             // 마지막 강한 참조 해제
	return !TryReadJobId(Job, Id) && Id == 73; // 이미 종료된 작업
}
```

## 약한 참조로 객체 관찰

약한 참조에서 객체를 읽으려면 먼저 강한 참조를 얻어야 합니다. 아래 예에서는 마지막 소유자가 해제되기 전과 후에 같은 약한 참조로 승격을 시도합니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlSmartPointer.h"

void Observe(TKrnlSharedPtr<int32>& Owner)
{
	if (!Owner || !Owner.IsUnique())
	{
		return;
	}
	TKrnlWeakPtr<int32> Weak(Owner);
	{
		TKrnlSharedPtr<int32> Held = Weak.ToSharedPtr();
		Held.IsValid();                 // true
	}
	Owner.Reset();                      // 마지막 강한 참조 해제
	TKrnlSharedPtr<int32> Expired = Weak.ToSharedPtr();
	Expired.IsValid();                  // false
}
```

아래 멤버별 사용 예는 각각 독립된 호출입니다.

## `TKrnlWeakPtr`

관찰 대상이 없는 약한 참조를 만듭니다. 여기서 `ToSharedPtr()`를 호출하면 빈 공유 포인터를 반환합니다.

### 사용 예

```cpp
TKrnlWeakPtr<FItem> Observer;
Observer.ToSharedPtr().IsValid();  // false
```

기존 관찰자와 같은 객체를 관찰합니다. 호환되는 기반 타입으로도 관찰할 수 있으며, 약한 참조를 복사해도 객체의 수명은 늘어나지 않습니다.

### 사용 예

```cpp
TKrnlWeakPtr<FItem> Result(InWeakPtr);  // 입력과 같은 내용을 가리키도록 초기화합니다
```

```cpp
// DerivedObserver는 FItem을 공개 상속한 FDerivedItem의 약한 참조입니다.
TKrnlWeakPtr<FItem> BaseObserver(DerivedObserver);  // 같은 객체를 관찰합니다.
```

다른 관찰자의 약한 참조를 넘겨받습니다. 이동한 뒤 원본 관찰자는 비워집니다.

### 사용 예

```cpp
TKrnlWeakPtr<FItem> Result(MoveTemp(InWeakPtr));  // 원본을 이동하여 새 객체를 생성합니다
```

공유 포인터가 가리키는 객체를 관찰합니다. 소유자가 객체를 해제한 뒤에는 승격에 실패합니다.

### 사용 예

```cpp
TKrnlWeakPtr<FItem> Observer(InSharedPtr);  // InSharedPtr는 소유권을 유지합니다.
```

공유 포인터를 약한 참조로 바꾸면서 원본의 강한 참조를 놓습니다. 원본이 마지막 소유자였다면 객체가 이 시점에 소멸하므로 새 관찰자도 승격할 수 없습니다.

### 사용 예

```cpp
TKrnlWeakPtr<FItem> Observer(MoveTemp(InSharedPtr));
InSharedPtr.IsValid();  // false
```

<a id="op-assign"></a>

## `operator=`

다른 약한 참조와 같은 객체를 관찰하도록 대상을 바꿉니다.

### 사용 예

```cpp
Weak = InWeakPtr;  // 우변으로 현재 값을 교체하고 자기 참조를 반환합니다
```

다른 약한 참조의 관찰 대상을 넘겨받고 원본 관찰자를 비웁니다.

### 사용 예

```cpp
Weak = MoveTemp(InWeakPtr);  // 우변을 이동해 대상의 기존 값을 교체합니다
```

호환되는 타입의 관찰자를 복사해 같은 객체를 관찰합니다.

### 사용 예

```cpp
Weak = InWeakPtr;  // 우변으로 현재 값을 교체하고 자기 참조를 반환합니다
```

호환되는 타입의 관찰자로부터 약한 참조를 넘겨받고 원본을 비웁니다.

### 사용 예

```cpp
Weak = MoveTemp(InWeakPtr);  // 우변을 이동해 대상의 기존 값을 교체합니다
```

공유 포인터의 객체를 새 관찰 대상으로 삼습니다. 원래 소유자의 강한 참조 수는 그대로입니다.

### 사용 예

```cpp
Weak = InSharedPtr;  // 우변으로 현재 값을 교체하고 자기 참조를 반환합니다
```

## `Reset`

관찰을 끝내고 약한 참조를 해제합니다.

### 사용 예

```cpp
Weak.Reset();  // 관찰을 끝내고 약한 참조를 해제합니다
```

## `ToSharedPtr`

약한 참조를 유지한 채 강한 참조 획득을 시도합니다. 반환 핸들이 유효할 때만 객체에 접근합니다.

### 사용 예

```cpp
Weak.ToSharedPtr();  // 승격에 실패하면 빈 공유 포인터
```

공유 포인터와의 양방향 동등·부등 비교는 [자유 비교 연산자](TKrnlSharedPtr.md#자유-비교-연산자)에 정리했습니다.

## 빠른 참조

`TKrnlWeakPtr<T>`는 객체 수명을 연장하지 않습니다. `ToSharedPtr()`로 임시 소유권을 얻고, 반환된 공유 포인터가 유효할 때 객체에 접근합니다. `Pin()`은 private 멤버입니다.

```cpp
struct FCounter
{
	uint32 Value = 0;
};

TUniquePtr<FCounter> Initial = MakeUnique<EPoolType::NonPaged, FCounter>();
TKrnlSharedPtr<FCounter> Owner(MoveTemp(Initial));
if (Owner)
{
	TKrnlWeakPtr<FCounter> Observer(Owner);
	TKrnlSharedPtr<FCounter> Held = Observer.ToSharedPtr();
	Owner.Reset();
	if (Held)
	{
		Held->Value = 1;  // Held가 이 접근 동안 객체 수명을 보장합니다.
	}
}
```
