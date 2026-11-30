# TKrnlSharedPtr

여러 호출자가 같은 객체를 사용하고 어느 쪽이 먼저 처리를 끝낼지 알 수 없다면 공유 포인터로 수명을 관리할 수 있습니다. 마지막 소유자가 참조를 해제할 때 객체가 소멸합니다. 기본 풀은 `NonPaged`이며, 기본 모드인 `ThreadSafe`는 참조 수를 동기화합니다. 객체 내용을 동시에 변경할 때는 별도로 동기화하세요.

[컨테이너 목록](README.md#클래스별-함수-레퍼런스) · [공개 헤더](../../../Kernel/Public/Containers/KrnlSmartPointer.h)

## 함수 바로가기

| 용도 | 함수 및 연산자 |
| --- | --- |
| 생성과 해제 | [`TKrnlSharedPtr`](#tkrnlsharedptr), [`Reset`](#reset) |
| 객체 접근 | [`Get`](#get), [`operator bool`](#op-bool), [`operator->`](#op-arrow), [`IsValid`](#isvalid) |
| 소유 상태 | [`GetSharedReferenceCount`](#getsharedreferencecount), [`IsUnique`](#isunique) |
| 호출 형태에 제약이 있는 API | [`operator=`](#op-assign), [`GetAddressOf`](#getaddressof), [`MakeShared`](#makeshared), [`자유 비교 연산자`](#자유-비교-연산자) |

## 설계 의도

핸들을 복사 생성하면 두 핸들이 같은 객체와 참조 제어 블록을 공유합니다. 각 소유자는 독립적으로 `Reset()`할 수 있고 마지막 강한 참조가 사라질 때 객체가 소멸합니다. 따라서 한 호출자가 작업을 끝내도 다른 소유자는 객체를 계속 사용할 수 있습니다.

기본 `ThreadSafe` 모드는 참조 수의 동시 갱신을 보호합니다. `GetSharedReferenceCount()`와 `IsUnique()`는 조회한 순간의 상태를 반환하므로, 여러 호출자가 객체의 내용을 변경할 때는 별도로 접근을 동기화하세요.

## 원본 핸들을 비운 뒤 같은 객체 읽기

생성한 카운터를 두 핸들이 함께 소유합니다. 두 번째 핸들에서 쓴 값은 첫 번째 핸들에서도 보이며, 첫 번째 핸들을 해제한 뒤에도 두 번째 핸들로 읽을 수 있습니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlSmartPointer.h"

bool KeepCounterAlive()
{
	TUniquePtr<int32> Initial = MakeUnique<EPoolType::NonPaged, int32>(10);
	if (!Initial)
	{
		return false;
	}
	TKrnlSharedPtr<int32> Owner(MoveTemp(Initial));
	if (!Owner)
	{
		return false;
	}

	TKrnlSharedPtr<int32> Reader(Owner);       // 강한 참조 2개
	*Reader.Get() = 12;
	// 같은 객체
	if (*Owner.Get() != 12)
	{
		return false;
	}
	Owner.Reset();                             // Reader만 소유
	return Reader.IsUnique() && *Reader.Get() == 12;
}
```

## 공유 소유자의 복사와 해제

아래 함수는 이미 생성된 공유 포인터를 받습니다. 진입 시 강한 참조가 하나이고 다른 스레드가 소유권을 변경하지 않는 경우의 결과입니다.

### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlSmartPointer.h"

void ReadShared(TKrnlSharedPtr<int32>& Owner)
{
	if (!Owner || !Owner.IsUnique())
	{
		return;
	}
	TKrnlSharedPtr<int32> Reader(Owner);
	Owner.GetSharedReferenceCount();    // 2
	Reader.Get() == Owner.Get();        // true
	Reader.Reset();
	Reader.IsValid();                   // false
	Owner.IsUnique();                   // true
}
```

아래 멤버별 사용 예는 각각 독립된 호출입니다.

## `TKrnlSharedPtr`

아직 객체를 가리키지 않는 빈 공유 포인터를 만듭니다. `Get()`은 `nullptr`를 반환합니다.

### 사용 예

```cpp
TKrnlSharedPtr<FItem> Owner;
Owner.IsValid();  // false
```

다른 공유 포인터를 복사하면 같은 객체의 소유자가 하나 늘어납니다. 어느 한 핸들을 해제해도 나머지 핸들로 객체를 계속 사용할 수 있습니다.

### 사용 예

```cpp
TKrnlSharedPtr<FItem> Result(InSharedPtr);  // 입력과 같은 내용을 가리키도록 초기화합니다
```

이미 할당한 객체의 주소와 삭제자를 함께 전달하면 마지막 소유자가 사라질 때 그 삭제자로 객체를 정리합니다. 제어 블록을 할당할 수 없으면 전달한 삭제자를 즉시 호출하고 빈 핸들을 만듭니다.

### 사용 예

```cpp
TKrnlSharedPtr<FItem> Result(InObject, MoveTemp(InDeleter));  // 원시 포인터와 삭제자를 넘겨 소유권을 인수합니다
```

파생 객체를 기반 타입으로 다룰 때도 원본과 소유권을 공유할 수 있습니다. 두 핸들은 같은 풀과 참조 모드를 사용해야 합니다.

### 사용 예

```cpp
// DerivedOwner는 TKrnlSharedPtr<FDerivedItem>이고 FDerivedItem은 FItem을 공개 상속합니다.
TKrnlSharedPtr<FItem> BaseOwner(DerivedOwner);  // 원본과 같은 객체를 소유합니다.
```

공유할 소유자와 접근할 주소를 따로 지정할 수 있습니다. 새 핸들의 `Get()`은 지정한 주소를 반환하고 수명은 원본 소유자와 함께 관리합니다. 소유자를 이동해 전달하면 원본 핸들은 비워집니다.

### 사용 예

```cpp
TKrnlSharedPtr<FItem> Result(OtherSharedPtr, InObject);  // 같은 제어 블록을 공유하면서 Get()에 노출할 주소를 지정합니다
```

```cpp
TKrnlSharedPtr<FItem> Result(MoveTemp(OtherSharedPtr), InObject);  // 같은 제어 블록을 공유하면서 Get()에 노출할 주소를 지정합니다
```

약한 참조가 관찰하던 객체가 살아 있으면 강한 참조를 얻습니다. 이미 소멸했으면 빈 공유 포인터가 됩니다. 약한 참조를 이동해 전달하면 원본 관찰자도 비워집니다.

### 사용 예

```cpp
TKrnlSharedPtr<FItem> Result(OtherWeakPtr);  // 약한 참조를 승격합니다
```

```cpp
TKrnlSharedPtr<FItem> Result(MoveTemp(OtherWeakPtr));  // 약한 참조를 승격합니다
```

단독 소유 핸들을 이동해 공유 소유로 전환합니다. 성공하면 원본 핸들이 비워지고, 제어 블록을 할당할 수 없으면 원본 핸들이 계속 객체를 소유합니다.

### 사용 예

```cpp
TKrnlSharedPtr<FItem> Result(MoveTemp(InUniquePtr));  // 제어 블록을 만든 후 단독 소유권을 인수합니다
```

<a id="op-assign"></a>

## `operator=`

두 핸들이 같은 객체를 소유하게 하려면 새 공유 포인터를 직접 복사 생성하세요. 현재 복사 대입은 인스턴스화할 때 컴파일 오류가 발생합니다.

### 사용 예

```cpp
TKrnlSharedPtr<FItem> AdditionalOwner(InSharedPtr);  // 같은 객체를 소유하는 새 핸들
```

다른 핸들에서 소유권을 넘겨받아 기존 참조를 교체합니다. 이동 후 원본 핸들은 비워집니다.

### 사용 예

```cpp
Owner = MoveTemp(InSharedPtr);  // 우변을 이동해 대상의 기존 값을 교체합니다
```

## `Get`

소유 객체의 주소를 빌립니다. 참조 수를 늘리지 않으므로 핸들이 유효한 동안 사용합니다.

### 사용 예

```cpp
Owner.Get();  // 객체 주소, 빈 핸들이면 nullptr
```

## `GetAddressOf`

객체 포인터가 저장된 위치의 주소를 얻기 위한 함수입니다. 현재 호출하면 반환 타입이 맞지 않아 컴파일 오류가 발생합니다. 객체 주소를 읽을 때는 `Get()`을 사용하세요.

### 사용 예

```cpp
// Owner.GetAddressOf();  // 현재 구현의 제약은 위 설명을 참고하세요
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

<a id="op-arrow"></a>

## `operator->`

공유 포인터가 가리키는 객체의 멤버에 접근합니다. 빈 핸들일 수 있으면 `if (Owner)`로 먼저 확인하세요.

### 사용 예

```cpp
Owner.operator->();  // 가리키는 원소 또는 객체의 주소
```

## `GetSharedReferenceCount`

조회 시점의 강한 참조 수를 반환합니다.

### 사용 예

```cpp
Owner.GetSharedReferenceCount();  // 현재 강한 참조 수
```

## `IsUnique`

현재 단독 소유인지 검사합니다. 결과를 동시 접근의 잠금으로 사용하지 않습니다.

### 사용 예

```cpp
Owner.IsUnique();  // 객체의 유일한 소유자이면 true
```

## `Reset`

현재 핸들의 소유권을 놓습니다. 마지막 소유자이면 객체가 파괴됩니다.

### 사용 예

```cpp
Owner.Reset();  // 호출 후 Get() == nullptr
```

## MakeShared

`MakeShared<PoolType, T>(Args...)`는 지정한 풀에 객체를 할당하고 인자를 생성자에 전달합니다. 현재 구현의 객체 할당 실패 분기는 `return {};`를 사용합니다. 반환 타입의 기본 생성자가 `explicit`이어서 MSVC C++17에서는 이 팩터리를 인스턴스화하면 C2512가 발생합니다. 위의 카운터 예제처럼 단독 소유 핸들을 만든 뒤 공유 핸들로 이동할 수 있습니다.

```cpp
// TKrnlSharedPtr<int32> Owner = MakeShared<EPoolType::NonPaged, int32>(10);  // 현재 구현에서 C2512
```

## 자유 비교 연산자

아래에서 `LeftOwner`와 `RightOwner`는 공유 포인터이고 `Weak`은 같은 풀·모드의 약한 포인터입니다. 비교 결과는 모두 bool입니다.

- `LeftOwner == RightOwner` — 노출된 객체 주소가 같습니다.
- `LeftOwner != RightOwner` — 노출된 객체 주소가 다릅니다.
- `LeftOwner == nullptr` — `LeftOwner`가 비어 있습니다.
- `nullptr == RightOwner` — `RightOwner`가 비어 있습니다.
- `LeftOwner != nullptr` — `LeftOwner`가 유효합니다.
- `nullptr != RightOwner` — `RightOwner`가 유효합니다.
- `LeftOwner == Weak` — 약한 참조 승격 결과와 주소가 같습니다. 둘 다 비면 true입니다.
- `LeftOwner != Weak` — 약한 참조 승격 결과와 주소가 다릅니다.
- `Weak == RightOwner` — 현재 구현은 같은 연산자를 재귀 호출합니다. `RightOwner == Weak`를 사용합니다.
- `Weak != RightOwner` — 현재 구현은 같은 연산자를 재귀 호출합니다. `RightOwner != Weak`를 사용합니다.

## 빠른 참조

UE의 `TSharedPtr`에 대응하는 Argus 공개 타입명은 `TKrnlSharedPtr<ObjectType, PoolType, Mode>`입니다. 풀 기본값은 `EPoolType::NonPaged`, 모드 기본값은 `ESPMode::ThreadSafe`입니다. 팩터리는 **풀, 객체 타입** 순서로 받습니다. [기본 인자 선언](../../../Kernel/Public/Containers/KrnlSmartPointerFwd.h)

- `MakeShared<PoolType, T>(Args...)` — 객체를 생성하는 팩터리입니다. 현재 MSVC에서의 인스턴스화 제약은 [MakeShared](#makeshared) 항목을 참고하세요.
- `TKrnlSharedPtr<T> Other(Owner)` — 명시적 복사 생성으로 소유권을 공유합니다. 두 핸들의 풀과 참조 모드를 맞춥니다.
- `IsValid`, `operator bool()`, `Get`, `operator->()` — 유효성 검사 후 객체에 접근합니다. `Get()`이 반환하는 포인터를 보관할 동안은 소유자도 유지합니다.
- `GetSharedReferenceCount`, `IsUnique` — 조회 시점의 강한 참조 수와 단독 소유 여부를 반환합니다. `ThreadSafe`는 참조 수에 적용되며 객체 데이터에 대한 동시 쓰기는 호출자가 동기화합니다.
- `Reset` — 이 핸들의 강한 참조를 해제합니다. 마지막 강한 참조를 해제하면 객체가 소멸합니다.
