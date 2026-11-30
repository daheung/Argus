# TUniquePtr

한 구성 요소가 객체를 생성하고 해제 책임까지 맡을 때는 `TUniquePtr`를 사용할 수 있습니다. 다른 구성 요소에 그 책임을 넘길 때는 핸들을 이동하세요. 소유자가 스코프를 벗어나거나 `Reset()`을 호출하면 등록된 삭제자가 객체를 정리합니다.

[컨테이너 목록](README.md#클래스별-함수-레퍼런스) · [공개 헤더](../../../Kernel/Public/Containers/KrnlSmartPointer.h)

## 함수 바로가기

| 용도 | 함수 및 연산자 |
| --- | --- |
| 생성과 수명 | [`TKrnlUniquePtr`](#tkrnluniqueptr), [`MakeUnique`](#makeunique), [`operator=`](#op-assign), [`Reset`](#reset), [`~TKrnlUniquePtr`](#destructor) |
| 객체와 삭제자 접근 | [`Get`](#get), [`GetDeleter`](#getdeleter), [`operator->`](#op-arrow) |
| 소유 상태 | [`operator bool`](#op-bool), [`IsValid`](#isvalid), [`IsUnique`](#isunique) |

## 설계 의도

한 핸들이 객체의 주소와 삭제자를 함께 보관합니다. 같은 객체에 대한 해제 책임이 복제되지 않도록 복사 생성과 복사 대입을 명시적으로 삭제했습니다. 이동하면 삭제자와 주소가 새 소유자에게 넘어가고 원본 핸들은 비워집니다.

`MakeUnique`는 지정한 풀에 객체를 할당하며 실패하면 빈 핸들을 반환합니다. 공유 참조 수를 관리하는 제어 블록은 필요하지 않습니다. 소유자가 소멸하거나 `Reset()`을 호출하면 저장한 삭제자가 기존 객체를 정리합니다.

## 작업 상태의 해제 책임 넘기기

생성 단계가 끝나면 작업 상태를 처리 단계의 핸들로 이동합니다. 이동 후 원래 핸들은 비어 있고, 처리 단계가 끝날 때 새 소유자가 자원을 정리합니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlSmartPointer.h"

bool TransferJob()
{
	TUniquePtr<int32> Pending = MakeUnique<EPoolType::NonPaged, int32>(73);
	if (!Pending)
	{
		return false;
	}

	TUniquePtr<int32> Running(MoveTemp(Pending));
	if (Pending.IsValid() || !Running)
	{
		return false;
	}
	const int32 Id = *Running.Get();  // 73
	Running.Reset();                  // 여기서 해제
	return Id == 73 && !Running;
}
```

## 단독 소유 객체의 생성과 정리

팩터리가 반환한 핸들의 유효성을 확인한 뒤 객체에 접근하세요. `Reset()`은 등록된 삭제자로 객체를 정리하고 핸들을 비웁니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlSmartPointer.h"

TUniquePtr<int32> Owner = MakeUnique<EPoolType::NonPaged, int32>(42);
if (!Owner)
{
	return false;
}
Owner.IsValid();                   // true
*Owner.Get();                      // 42
Owner.Reset();
Owner.IsValid();                   // false
Owner.Get() == nullptr;            // true
```

아래 멤버별 사용 예는 각각 독립된 호출입니다.

## `TKrnlUniquePtr`

처음에는 소유하는 객체가 없으며 `Get()`은 `nullptr`입니다.

### 사용 예

```cpp
TUniquePtr<FItem> Item;
Item.Get();  // nullptr
```

객체의 해제 책임은 한 핸들만 가질 수 있습니다. 다른 소유자에게 넘길 때는 이동을 사용하세요. 복사는 지원하지 않습니다.

### 사용 예

```cpp
// TUniquePtr<FItem> Result(Other);  // 컴파일 오류: 삭제된 오버로드
```

객체와 삭제자를 새 핸들로 옮깁니다. 원본은 비워지며 새 핸들이 해제를 맡습니다.

### 사용 예

```cpp
TUniquePtr<FItem> Result(MoveTemp(Other));  // 원본을 이동하여 새 객체를 생성합니다
```

파생 객체를 호환되는 기반 타입의 핸들로 이동할 수 있습니다. 삭제자 타입과 풀, 참조 모드가 같은 핸들 사이에서 해제 책임이 이전됩니다.

### 사용 예

```cpp
// Derived는 FDerivedItem의 단독 소유 핸들이며 FDerivedItem은 FItem을 공개 상속합니다.
TUniquePtr<FItem, EPoolType::NonPaged, ESPMode::ThreadSafe, FDeleter> Base(MoveTemp(Derived));
Derived.IsValid();  // false, 두 핸들의 삭제자 타입은 FDeleter입니다.
```

원시 포인터와 삭제자를 함께 넘기면 핸들이 객체의 해제를 맡습니다. 객체를 할당한 방식에 맞는 삭제자를 전달하세요.

### 사용 예

```cpp
TUniquePtr<FItem, EPoolType::NonPaged, ESPMode::ThreadSafe, FDeleter> Result(InObject, MoveTemp(InDeleter));  // 원시 포인터와 호환되는 삭제자를 넘겨 소유권을 인수합니다
```

<a id="op-assign"></a>

## `operator=`

다른 핸들을 이동해 대입하면 기존 객체를 정리한 뒤 새 객체와 삭제자를 넘겨받습니다. 원본 핸들은 비워집니다. 복사 대입은 지원하지 않습니다.

### 사용 예

```cpp
// Owner = Other;  // 컴파일 오류: 삭제된 오버로드
```

```cpp
Owner = MoveTemp(Other);  // 우변을 이동해 대상의 기존 값을 교체합니다
```

<a id="destructor"></a>

## `~TKrnlUniquePtr`

핸들이 스코프를 벗어나면 보관한 삭제자로 소유 객체를 해제합니다.

### 사용 예

```cpp
{
	TUniquePtr<FItem> Local;
}  // 스코프 종료 시 자동 호출됩니다
```

## `Get`

소유 중인 객체의 주소를 빌립니다. 핸들을 비우거나 객체를 해제하기 전까지만 이 주소를 사용하세요. 빈 핸들은 `nullptr`를 반환합니다.

### 사용 예

```cpp
Owner.Get();  // 객체 주소, 빈 핸들이면 nullptr
```

## `GetDeleter`

소유 객체를 해제할 삭제자의 참조를 얻습니다.

### 사용 예

```cpp
Owner.GetDeleter();  // 등록된 삭제자 참조
```

<a id="op-arrow"></a>

## `operator->`

소유 객체의 멤버에 접근합니다. 팩터리에서 받은 핸들은 유효성을 확인한 뒤 사용하세요.

### 사용 예

```cpp
Owner.operator->();  // 가리키는 원소 또는 객체의 주소
```

<a id="op-bool"></a>

## `operator bool`

객체 포인터가 유효하면 true를 반환합니다.

### 사용 예

```cpp
static_cast<bool>(Owner);  // 객체가 있으면 true
```

## `IsValid`

객체 포인터가 널이 아닌지 검사합니다.

### 사용 예

```cpp
Owner.IsValid();  // 객체가 있으면 true
```

## `IsUnique`

객체를 보유하면 `true`, 비어 있으면 `false`입니다. 단독 소유 핸들이므로 `IsValid()`와 같은 결과입니다.

### 사용 예

```cpp
Owner.IsUnique();  // 객체의 유일한 소유자이면 true
```

## `Reset`

보관한 삭제자로 객체를 해제하고 핸들을 비웁니다. 호출 후 `Get()`은 `nullptr`입니다.

### 사용 예

```cpp
Owner.Reset();  // 호출 후 Get() == nullptr
```

## MakeUnique

`MakeUnique<PoolType, T>(Args...)`는 지정한 풀에 객체 하나를 생성하고 단독 소유자를 반환합니다. 할당 실패 시 빈 핸들이므로 역참조 전에 확인합니다.

```cpp
TUniquePtr<int32> OwnedValue = MakeUnique<EPoolType::NonPaged, int32>(42);
if (!OwnedValue)
{
	return false;
}
int32 Copy = *OwnedValue.Get();
```

## 빠른 참조

`TUniquePtr<T>`는 단일 소유 핸들이며 이동으로 소유권을 넘깁니다. `MakeUnique<PoolType, T>(Args...)`로 생성하고 `Reset()`으로 해제합니다. 커스텀 삭제자를 지정할 수 있습니다. Unique에서 Shared로 이동 생성할 때 제어 블록 할당에 실패하면 원래 Unique가 객체를 계속 소유합니다.
