# Argus TypeTraits API

커널 컨테이너에서 배열의 저장소를 교환하려면 두 할당자의 원소 타입, 크기 타입, 풀이 호환되어야 합니다. Argus는 이런 조건을 타입 특성으로 정의해 여러 컨테이너가 같은 규칙을 컴파일 시점에 검사하도록 합니다. 커널에서 필요한 특성을 프로젝트 안에 구현해 CRT와 예외 처리에 대한 의존성도 줄입니다. [공통 설계 주석](../../../Core/Public/Templates/TypeTraits.h) · [할당 블록 교환 조건](#tcanswapallocationblocks)

조건을 검사할 때는 보통 `::Value`를 읽고, 변환한 타입이 필요할 때는 `::Type`을 사용하세요. 메모리 할당의 성공 여부처럼 실행 중에 결정되는 조건은 컨테이너 함수의 반환값으로 확인할 수 있습니다. [컨테이너 API](../Containers/README.md) · [Core 공통 헤더](../../../Core/Public/Templates/TypeTraits.h)

## 목차

- [형식 판정](#형식-판정)
- [타입 변환](#타입-변환)
- [조건과 제약](#조건과-제약)
- [문자와 컨테이너](#문자와-컨테이너)
- [생성과 재배치](#생성과-재배치)
- [타입 목록과 함수 분석](#타입-목록과-함수-분석)
- [커널 할당자](#커널-할당자)
- [스마트 포인터](#스마트-포인터)

## 형식 판정

- [`TIsSame`](#tissame) — 참조와 `const` `volatile` 한정자까지 두 타입이 정확히 일치하면 `true`입니다.
- [`TIsAnyOf`](#tisanyof) — 후보 중 정확히 일치하는 타입이 있는지 검사합니다.
- [`TIsArray`](#tisarray) — 크기를 알거나 모르는 C 배열을 인식합니다.
- [`TIsBoundedArray`](#tisboundedarray) — 원소 수가 타입에 지정된 C 배열인지 검사합니다.
- [`TIsUnboundedArray`](#tisunboundedarray) — 원소 수를 생략한 C 배열인지 검사합니다.
- [`TIsPointer`](#tispointer) — `T*` 형태를 인식합니다.
- [`TIsReferenceType`](#tisreferencetype) — `lvalue` 참조와 `rvalue` 참조 모두 `true`입니다.
- [`TIsLValueReference`](#tislvaluereference) — `T&` 형태인지 검사합니다.
- [`TIsRValueReference`](#tisrvaluereference) — `T&&` 형태인지 검사합니다.
- [`TIsEnum`](#tisenum) — 컴파일러 내장 판정으로 열거형인지 검사합니다.
- [`TIsEmpty`](#tisempty) — 빈 클래스인지 컴파일 시점에 검사합니다.
- [`TIsArithmetic`](#tisarithmetic) — 프로젝트 고정폭 정수, `bool`, `float`, `double`, `long double`의 명시적 특수화를 검사합니다.
- [`TIsIntegral`](#tisintegral) — 헤더에 열거된 정수·문자 타입과 정확히 일치하는지 검사합니다.
- [`TIsSigned`](#tissigned) — 8·16·32·64비트 프로젝트 정수의 부호 여부를 반환합니다.
- [`TIsDerivedFrom`](#tisderivedfrom) — `DerivedType*`를 `BaseType*` 또는 `const BaseType*` 매개변수에 전달할 수 있는지 검사합니다.

### TIsSame

`TIsSame<T, U>`

템플릿에서 `int32`와 `const int32&`를 서로 다르게 처리해야 한다면 `TIsSame`을 사용하세요. 참조와 `const`·`volatile` 한정자까지 일치할 때만 `true`이므로, 암시적으로 변환 가능한 타입도 구분할 수 있습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsSame<int32, int32>::Value;       // true
TIsSame<int32, int32&>::Value;      // false
TIsSame<int32, int32*>::Value;      // false

TIsSame<int32, const int32>::Value;    // false
TIsSame<int32, volatile int32>::Value; // false
TIsSame<int32, uint32>::Value;         // false
TIsSame<int32, bool>::Value;           // false
```

[선언 헤더](../../../Core/Public/Templates/IsSame.h) · [TypeTraits 목록](#목차)

### TIsAnyOf

`TIsAnyOf<T, Candidates...>`

여러 타입을 허용하는 함수에서는 입력 타입을 첫 번째 인자로, 허용할 타입을 그 뒤에 나열하세요. 하나 이상의 후보 중 정확히 일치하는 타입이 있으면 `true`입니다. 허용 범위를 바꿀 때는 후보 목록만 수정하면 됩니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"
#include "Core/Public/Templates/IsAnyOf.h"

TIsAnyOf<int32, uint32, int32>::Value;        // true
TIsAnyOf<const int32, uint32, int32>::Value;  // false
TIsAnyOf<int32&, int32>::Value;               // false
```

[선언 헤더](../../../Core/Public/Templates/IsAnyOf.h) · [TypeTraits 목록](#목차)

### TIsArray

`TIsArray<T>`

배열이 포인터로 변환되면 원래 배열 형태를 구별할 수 없습니다. 배열 전용 처리 경로를 선택하려면 변환 전에 이 특성을 적용하세요. 크기가 정해진 C 배열과 크기를 생략한 C 배열을 모두 인식하며, 배열 참조를 받았을 때는 먼저 참조를 제거해야 합니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsArray<int32[4]>::Value;     // true
TIsArray<int32[]>::Value;      // true
TIsArray<int32(&)[4]>::Value;  // false
TIsArray<int32*>::Value;       // false
```

[선언 헤더](../../../Core/Public/Templates/IsArray.h) · [TypeTraits 목록](#목차)

### TIsBoundedArray

`TIsBoundedArray<T>`

길이 인자 없이 배열 전체를 처리하려면 원소 수가 타입에 포함되어 있어야 합니다. `TIsBoundedArray<T>`는 `int32[4]`처럼 크기가 정해진 C 배열에서 `true`입니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsBoundedArray<int32[4]>::Value;  // true
TIsBoundedArray<int32[]>::Value;   // false
TIsBoundedArray<int32*>::Value;    // false
```

[선언 헤더](../../../Core/Public/Templates/IsArray.h) · [TypeTraits 목록](#목차)

### TIsUnboundedArray

`TIsUnboundedArray<T>`

원소 수를 생략한 `int32[]`도 배열이지만 타입만으로 처리할 범위를 알 수 없습니다. 이 선언을 구분해 호출자로부터 길이를 전달받아야 할 때 사용하세요.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsUnboundedArray<int32[]>::Value;   // true
TIsUnboundedArray<int32[4]>::Value;  // false
TIsUnboundedArray<int32*>::Value;    // false
```

[선언 헤더](../../../Core/Public/Templates/IsArray.h) · [TypeTraits 목록](#목차)

### TIsPointer

`TIsPointer<T>`

널 검사나 역참조가 필요한 원시 포인터 경로를 선택할 때 사용하세요. `const int32*`는 `T*` 형태에 맞지만 포인터 자체에 `const`가 붙은 `int32* const`는 기본 템플릿에 해당해 `false`입니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsPointer<int32*>::Value;        // true
TIsPointer<const int32*>::Value;  // true
TIsPointer<int32* const>::Value;  // false
TIsPointer<int32&>::Value;        // false
```

[선언 헤더](../../../Core/Public/Templates/IsPointer.h) · [TypeTraits 목록](#목차)

### TIsReferenceType

`TIsReferenceType<T>`

템플릿 인자를 저장소의 원소로 사용하기 전에 그 타입이 별도 값을 나타내는지, 기존 객체를 참조하는지 확인할 수 있습니다. `T&`와 `T&&` 모두 `true`입니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsReferenceType<int32&>::Value;   // true
TIsReferenceType<int32&&>::Value;  // true
TIsReferenceType<int32>::Value;    // false
TIsReferenceType<int32*>::Value;   // false
```

[선언 헤더](../../../Core/Public/Templates/IsReference.h) · [TypeTraits 목록](#목차)

### TIsLValueReference

`TIsLValueReference<T>`

전달 참조로 받은 객체를 이동하기 전에 호출자가 lvalue를 전달했는지 확인할 수 있습니다. 추론된 템플릿 인자가 `T&` 형태이면 `true`이며, `const T&`도 여기에 포함됩니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsLValueReference<int32&>::Value;        // true
TIsLValueReference<const int32&>::Value;  // true
TIsLValueReference<int32&&>::Value;       // false
TIsLValueReference<int32>::Value;         // false
```

[선언 헤더](../../../Core/Public/Templates/IsReference.h) · [TypeTraits 목록](#목차)

### TIsRValueReference

`TIsRValueReference<T>`

선언된 매개변수 타입에 따라 lvalue 참조와 rvalue 참조를 별도로 처리할 때 사용하세요. `T&&` 형태에서만 `true`이며 `const T&&`도 인식합니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsRValueReference<int32&&>::Value;        // true
TIsRValueReference<const int32&&>::Value;  // true
TIsRValueReference<int32&>::Value;         // false
TIsRValueReference<int32>::Value;          // false
```

[선언 헤더](../../../Core/Public/Templates/IsReference.h) · [TypeTraits 목록](#목차)

### TIsEnum

`TIsEnum<T>`

이벤트 종류처럼 열거형으로 선언한 값에는 정수와 다른 규칙을 적용할 수 있습니다. 예를 들어 Argus의 가변 인자 검사는 열거형을 별도로 허용합니다. 이 특성은 컴파일러 내장 판정으로 열거형을 식별합니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

enum class EMode
{
	Read
};

TIsEnum<EMode>::Value;   // true
TIsEnum<int32>::Value;   // false
TIsEnum<EMode*>::Value;  // false
```

[선언 헤더](../../../Core/Public/Templates/IsEnum.h) · [TypeTraits 목록](#목차)

### TIsEmpty

`TIsEmpty<T>`

태그나 정책 클래스가 별도 상태를 보관하는지에 따라 저장 방식을 선택할 때 사용하세요. 빈 클래스도 크기를 가지므로 `sizeof`로 추측하는 대신 컴파일러의 빈 클래스 판정을 사용합니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

struct FTag
{
};

struct FRecord
{
	int32 Value;
};

TIsEmpty<FTag>::Value;     // true
TIsEmpty<FRecord>::Value;  // false
```

[선언 헤더](../../../Core/Public/Templates/IsEmpty.h) · [TypeTraits 목록](#목차)

### TIsArithmetic

`TIsArithmetic<T>`

수치 연산 전용 구현을 선택할 때는 연산자의 존재 여부와 별개로 허용할 타입을 정할 수 있습니다. Argus는 고정폭 정수, `bool`, `float`, `double`, `long double`을 명시적으로 등록합니다. 최상위 `const` `volatile` 한정자까지 허용하려면 판정 전에 제거하세요.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsArithmetic<int32>::Value;         // true
TIsArithmetic<double>::Value;        // true
TIsArithmetic<const double>::Value;  // false
TIsArithmetic<int32*>::Value;        // false
```

[선언 헤더](../../../Core/Public/Templates/IsArithmetic.h) · [TypeTraits 목록](#목차)

### TIsIntegral

`TIsIntegral<T>`

원소 수나 인덱스를 받는 함수에서 실수를 제외하려면 정수 계열의 허용 목록을 사용하세요. 이 특성은 헤더에 열거된 정수·문자 타입과 정확히 일치하는지 검사합니다. `signed char`와 최상위 `const` `volatile` 한정 타입은 목록에 없습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"
#include "Core/Public/Templates/IsIntegral.h"

TIsIntegral<int32>::Value;           // true
TIsIntegral<unsigned short>::Value;  // true
TIsIntegral<signed char>::Value;     // false
TIsIntegral<const int32>::Value;     // false
TIsIntegral<double>::Value;          // false
```

[선언 헤더](../../../Core/Public/Templates/IsIntegral.h) · [TypeTraits 목록](#목차)

### TIsSigned

`TIsSigned<T>`

컨테이너의 크기 타입에 따라 같은 초기화 코드에서도 음수 검사가 필요한 경우가 달라집니다. 이 특성으로 Argus의 8·16·32·64비트 정수에서 부호 여부를 확인할 수 있습니다. 지원하지 않는 타입을 전달하면 컴파일 오류가 발생합니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsSigned<int8>::Value;    // true
TIsSigned<int32>::Value;   // true
TIsSigned<uint8>::Value;   // false
TIsSigned<uint32>::Value;  // false
```

[선언 헤더](../../../Core/Public/Templates/IsSigned.h) · [TypeTraits 목록](#목차)

### TIsDerivedFrom

`TIsDerivedFrom<DerivedType, BaseType>`

콜백이나 정책 객체를 기반 클래스 포인터로 전달하려면 상속 방향과 접근 권한이 모두 맞아야 합니다. 파생 타입을 먼저 전달하면 `DerivedType*`가 `BaseType*` 또는 `const BaseType*` 매개변수에 전달될 수 있는지 검사합니다. 같은 클래스도 `true`이며 `Value`와 `IsDerived`는 같은 값입니다. 기반 클래스에 접근할 수 없거나 변환이 모호하면 검사 자체가 컴파일 오류가 될 수 있습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

struct FBase
{
};

struct FChildA : public FBase
{
};

struct FChildB : private FBase
{
};

TIsDerivedFrom<FChildA, FBase>::Value;  // true
// TIsDerivedFrom<FChildB, FBase>::Value;  // 컴파일 오류 C2243: 기반 클래스에 접근할 수 없습니다.

TIsDerivedFrom<FBase, FBase>::Value;    // true
TIsDerivedFrom<FBase, FChildA>::Value;  // false
```

[선언 헤더](../../../Core/Public/Templates/TypeTraits.h) · [TypeTraits 목록](#목차)

## 타입 변환

- [`TIdentity`](#tidentity) — 입력 타입을 `Type`으로 그대로 노출합니다.
- [`TRemoveReference`](#tremovereference) — 참조 한 겹을 제거하고 대상의 `const` `volatile` 한정자를 유지합니다.
- [`TRemovePointer`](#tremovepointer) — `T*`에서 포인터 한 겹을 제거합니다.
- [`TRemoveConstVolatile`](#tremoveconstvolatile) — 타입 자체의 `const`와 `volatile`을 제거합니다.
- [`TRemoveCVReference`](#tremovecvreference) — 참조를 먼저 제거하고 남은 타입의 최상위 `const` `volatile`을 제거합니다.
- [`TDecay`](#tdecay) — 참조를 제거한 후 배열은 원소 포인터로, 일반 함수 타입은 함수 포인터로, 그 외에는 최상위 `const` `volatile`를 제거한 타입으로 변환합니다.
- [`TElementType`](#telementtype) — 컨테이너의 중첩 `ElementType` 또는 고정 길이 배열의 원소 타입을 얻습니다.
- [`TVoid`](#tvoid) — 유효한 타입 하나를 `void`로 치환합니다.
- [`TMakeSigned`](#tmakesigned) — 프로젝트 고정폭 정수를 같은 폭의 부호 있는 타입으로 매핑합니다.
- [`TMakeUnsigned`](#tmakeunsigned) — 프로젝트 고정폭 정수를 같은 폭의 부호 없는 타입으로 매핑합니다.
- [`TSelectSIntType`](#tselectsinttype) — 바이트 수 1, 2, 4, 8에 대응하는 부호 있는 고정폭 정수를 선택합니다.
- [`TSelectUIntType`](#tselectuinttype) — 바이트 수 1, 2, 4, 8에 대응하는 부호 없는 고정폭 정수를 선택합니다.
- [`TSelectSLongType`](#tselectslongtype) — 4이면 `long`, 8이면 `long long`을 선택합니다.
- [`TSelectULongType`](#tselectulongtype) — 4 또는 8바이트의 `long` 계열 타입을 고른 뒤 부호 없는 타입으로 변환합니다.

### TIdentity

`TIdentity<T>`

함수의 특정 매개변수를 타입 추론에서 제외하려면 `typename TIdentity<T>::Type`으로 선언할 수 있습니다. `Type`은 참조와 한정자를 포함해 원래의 `T`를 그대로 가리키므로, `ImplicitConv`처럼 호출자가 지정한 타입으로 변환을 요구할 때 사용할 수 있습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TIdentity<int32>::Type;         // int32
using Result2 = TIdentity<const int32&>::Type;  // const int32&
using Result3 = TIdentity<int32*>::Type;        // int32*
```

[선언 헤더](../../../Core/Public/Templates/IsIdentity.h) · [TypeTraits 목록](#목차)

### TRemoveReference

`TRemoveReference<T>`

전달 참조에서 추론한 타입에 포인터나 새 참조를 구성하려면 먼저 기존 참조를 벗겨야 할 수 있습니다. `TRemoveReference`는 참조 한 겹만 제거하므로 원본 객체의 `const`와 `volatile`은 유지됩니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TRemoveReference<int32&>::Type;        // int32
using Result2 = TRemoveReference<const int32&>::Type;  // const int32
using Result3 = TRemoveReference<int32&&>::Type;       // int32
using Result4 = TRemoveReference<int32*>::Type;        // int32*
```

[선언 헤더](../../../Core/Public/Templates/RemoveReference.h) · [TypeTraits 목록](#목차)

### TRemovePointer

`TRemovePointer<T>`

원시 포인터를 한 번 역참조했을 때의 대상 타입이 필요하면 `TRemovePointer`를 사용하세요. `int32**`에서는 `int32*`를 얻습니다. 포인터 자체에 `const`가 붙으면 `T*` 특수화에 해당하지 않아 입력 타입이 그대로 남습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TRemovePointer<int32*>::Type;        // int32
using Result2 = TRemovePointer<const int32*>::Type;  // const int32
using Result3 = TRemovePointer<int32**>::Type;       // int32*
using Result4 = TRemovePointer<int32* const>::Type;  // int32* const
```

[선언 헤더](../../../Core/Public/Templates/RemovePointer.h) · [TypeTraits 목록](#목차)

### TRemoveConstVolatile

`TRemoveConstVolatile<T>`

코드 유닛의 인코딩처럼 최상위 한정자가 결과에 영향을 주지 않는 판정에서는 `const`와 `volatile`을 먼저 제거하세요. 한정자 유무에 따라 같은 특수화를 반복할 필요가 없고, 포인터가 가리키는 대상의 한정자는 보존됩니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TRemoveConstVolatile<const volatile int32>::Type;  // int32
using Result2 = TRemoveConstVolatile<const int32*>::Type;          // const int32*
using Result3 = TRemoveConstVolatile<const int32* const>::Type;    // const int32*
```

[선언 헤더](../../../Core/Public/Templates/RemoveConstVolatile.h) · [TypeTraits 목록](#목차)

### TRemoveCVReference

`TRemoveCVReference<T>`

값과 `const` 참조로 전달된 인자를 같은 타입으로 분류하려면 참조부터 제거해야 합니다. 이 특성은 참조를 벗긴 뒤 남은 타입의 최상위 `const`와 `volatile`을 제거해 `const int32&`와 `int32` 모두에서 `int32`를 얻습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TRemoveCVReference<const int32&>::Type;      // int32
using Result2 = TRemoveCVReference<volatile int32&&>::Type;  // int32
using Result3 = TRemoveCVReference<const int32*&>::Type;     // const int32*
```

[선언 헤더](../../../Core/Public/Templates/TypeTraits.h) · [TypeTraits 목록](#목차)

### TDecay

`TDecay<T>`

템플릿 인자를 값으로 저장할 때는 배열과 함수에도 값 전달에 해당하는 변환이 필요합니다. 참조를 제거한 뒤 배열은 원소 포인터로, 일반 함수 타입은 함수 포인터로 변환합니다. 그 외 타입은 최상위 cv 한정자를 제거합니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TDecay<const int32&>::Type;       // int32
using Result2 = TDecay<const int32(&)[4]>::Type;  // const int32*
using Result3 = TDecay<int32(bool)>::Type;        // int32(*)(bool)
```

[선언 헤더](../../../Core/Public/Templates/Decay.h) · [TypeTraits 목록](#목차)

### TElementType

`TElementType<T>`

문자열 범위를 처리하는 함수는 C 배열과 컨테이너에서 같은 방식으로 원소 타입을 읽을 수 있습니다. `Type`은 컨테이너의 중첩 `ElementType` 또는 고정 길이 배열에서 최상위 cv를 제거한 원소 타입입니다. 지원하는 형태가 아니면 `Type`이 정의되지 않습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

struct FBuffer
{
	using ElementType = uint32;
};

using Result1 = TElementType<int32[4]>::Type;           // int32
using Result2 = TElementType<const int32(&)[4]>::Type;  // int32
using Result3 = TElementType<FBuffer>::Type;            // uint32
```

[선언 헤더](../../../Core/Public/Templates/Element.h) · [TypeTraits 목록](#목차)

### TVoid

`TVoid<T>`

중첩 타입이 있을 때만 부분 특수화를 선택하려면 `typename TVoid<typename T::ElementType>::Type`처럼 검사할 타입을 전달하세요. 유효한 타입은 모두 `void`로 치환되므로 원소 타입의 종류나 크기를 열거할 필요가 없습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TVoid<int32>::Type;         // void
using Result2 = TVoid<const int32&>::Type;  // void
using Result3 = TVoid<int32*>::Type;        // void
```

[선언 헤더](../../../Core/Public/Templates/Void.h) · [TypeTraits 목록](#목차)

### TMakeSigned

`TMakeSigned<T>`

두 인덱스의 차이처럼 음수가 될 수 있는 값을 다룰 때 원래 정수의 폭을 유지할 수 있습니다. 프로젝트의 고정폭 정수를 전달하면 같은 폭의 부호 있는 타입을 `Type`으로 제공합니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TMakeSigned<uint8>::Type;   // int8
using Result2 = TMakeSigned<uint32>::Type;  // int32
using Result3 = TMakeSigned<int64>::Type;   // int64
```

[선언 헤더](../../../Core/Public/Templates/MakeSigned.h) · [TypeTraits 목록](#목차)

### TMakeUnsigned

`TMakeUnsigned<T>`

부호가 다른 크기 타입에 같은 용량 계산식을 적용하려면 먼저 폭을 유지하면서 부호 없는 정수로 변환하세요. 프로젝트 고정폭 정수에는 대응하는 부호 없는 타입을, `long`에는 `unsigned long`을 제공합니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TMakeUnsigned<int16>::Type;  // uint16
using Result2 = TMakeUnsigned<int32>::Type;  // uint32
using Result3 = TMakeUnsigned<long>::Type;   // unsigned long
```

[선언 헤더](../../../Core/Public/Templates/MakeUnsigned.h) · [TypeTraits 목록](#목차)

### TSelectSIntType

`TSelectSIntType<Size>`

바이너리 필드의 크기가 바이트 단위로 정해져 있으면 그 폭을 템플릿 인자로 직접 지정할 수 있습니다. 1, 2, 4, 8 중 하나를 전달하면 해당 폭의 부호 있는 고정폭 정수를 선택합니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TSelectSIntType<1>::Type;  // int8
using Result2 = TSelectSIntType<2>::Type;  // int16
using Result3 = TSelectSIntType<4>::Type;  // int32
using Result4 = TSelectSIntType<8>::Type;  // int64
```

[선언 헤더](../../../Core/Public/Templates/SelectSIntType.h) · [TypeTraits 목록](#목차)

### TSelectUIntType

`TSelectUIntType<Size>`

바이트 수로 지정된 필드에 음수 없는 정수를 저장하려면 원하는 폭을 전달하세요. 1, 2, 4, 8바이트에 해당하는 부호 있는 타입을 먼저 고른 뒤 같은 폭의 부호 없는 타입으로 변환합니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TSelectUIntType<1>::Type;  // uint8
using Result2 = TSelectUIntType<2>::Type;  // uint16
using Result3 = TSelectUIntType<4>::Type;  // uint32
using Result4 = TSelectUIntType<8>::Type;  // uint64
```

[선언 헤더](../../../Core/Public/Templates/SelectSIntType.h) · [TypeTraits 목록](#목차)

### TSelectSLongType

`TSelectSLongType<Size>`

Windows 인터페이스가 특정 long 계열 타입을 요구할 때는 바이트 폭과 타입 이름을 함께 맞춰야 합니다. 4를 전달하면 `long`, 8을 전달하면 `long long`을 선택합니다. 다른 값에는 `Type`이 없습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TSelectSLongType<4>::Type;  // long
using Result2 = TSelectSLongType<8>::Type;  // long long
```

[선언 헤더](../../../Core/Public/Templates/SelectSIntType.h) · [TypeTraits 목록](#목차)

### TSelectULongType

`TSelectULongType<Size>`

Windows 인터페이스가 요구하는 부호 없는 long 계열 타입을 바이트 수로 선택할 수 있습니다. 4를 전달하면 `unsigned long`, 8을 전달하면 `unsigned long long`을 얻습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TSelectULongType<4>::Type;  // unsigned long
using Result2 = TSelectULongType<8>::Type;  // unsigned long long
```

[선언 헤더](../../../Core/Public/Templates/SelectSIntType.h) · [TypeTraits 목록](#목차)

## 조건과 제약

- [`TAnd`](#tand) — 하나 이상의 특성에서 `Value`가 모두 참인지 검사합니다.
- [`TOr`](#tor) — 하나 이상의 특성 중 `Value`가 참인 것이 있는지 검사합니다.
- [`TNot`](#tnot) — 특성 `T`의 `Value`를 반전합니다.
- [`TConditional`](#tconditional) — `Test`가 참이면 `T1`, 거짓이면 `T2`를 Type으로 노출합니다.
- [`TEnableIf`](#tenableif) — 참일 때 `Type`과 `type`을 `Result`로 정의합니다.
- [`TEMPLATE_REQUIRES`](#template_requires) — 조건을 만족할 때만 유효한 기본 템플릿 타입 매개변수를 추가합니다.

### TAnd

`TAnd<First, Rest...>`

여러 조건을 모두 만족해야 하는 오버로드에서는 전제조건을 첫 번째 특성으로 전달하세요. `TAnd`는 하나 이상의 특성에서 `Value`를 순서대로 검사하며, 첫 `false`를 만나면 뒤쪽 특성의 값을 평가하지 않습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TAnd<TIsPointer<int32*>, TIsArithmetic<int32>>::Value;  // true
TAnd<TIsPointer<int32>, TIsArithmetic<int32>>::Value;   // false
```

[선언 헤더](../../../Core/Public/Templates/AndOrNot.h) · [TypeTraits 목록](#목차)

### TOr

`TOr<First, Rest...>`

서로 다른 입력 조건 중 하나만 충족해도 같은 구현을 사용할 수 있다면 조건들을 `TOr`에 전달하세요. 하나 이상의 특성에서 첫 `true`를 만나면 뒤쪽 특성의 값을 평가하지 않습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TOr<TIsPointer<int32>, TIsArithmetic<int32>>::Value;  // true
TOr<TIsPointer<int32>, TIsEnum<int32>>::Value;        // false
```

[선언 헤더](../../../Core/Public/Templates/AndOrNot.h) · [TypeTraits 목록](#목차)

### TNot

`TNot<T>`

기존 특성이 허용하는 타입을 제외하려면 해당 특성을 `TNot`으로 감싸세요. `T::Value`를 반전한 결과도 특성이므로 별도의 특수화 없이 `TAnd`나 `TOr`에 전달할 수 있습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TNot<TIsPointer<int32>>::Value;   // true
TNot<TIsPointer<int32*>>::Value;  // false
```

[선언 헤더](../../../Core/Public/Templates/AndOrNot.h) · [TypeTraits 목록](#목차)

### TConditional

`TConditional<Test, T1, T2>`

클래스의 멤버나 함수의 반환 타입이 컴파일 시점의 조건에 따라 달라질 때 사용하세요. `Test`가 참이면 `Type`은 `T1`, 거짓이면 `T2`이므로 두 경우를 하나의 선언으로 표현할 수 있습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TConditional<true, int32, uint32>::Type;   // int32
using Result2 = TConditional<false, int32, uint32>::Type;  // uint32
```

[선언 헤더](../../../Core/Public/Templates/Conditional.h) · [TypeTraits 목록](#목차)

### TEnableIf

`TEnableIf<Predicate, Result = void>`

같은 이름의 함수를 입력 타입에 따라 다르게 구현하려면 반환 타입이나 템플릿 매개변수에 이 특성을 적용하세요. 조건이 참이면 `Type`과 `type`이 모두 `Result`로 정의됩니다. 거짓이면 두 별칭이 없어 템플릿 인자 치환 과정에서 해당 오버로드가 후보에서 제외됩니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Default = TEnableIf<true>::Type;             // void
using Result = TEnableIf<true, int32>::Type;       // int32
// using Missing = TEnableIf<false, int32>::Type;  // 컴파일 오류: Type이 없습니다.
```

[선언 헤더](../../../Core/Public/Templates/EnableIf.h) · [TypeTraits 목록](#목차)

### TEMPLATE_REQUIRES

`TEMPLATE_REQUIRES(...)`

특정 타입만 받는 함수에서는 템플릿 매개변수 옆에 허용 조건을 적을 수 있습니다. 이 매크로는 `TEnableIf`로 기본 타입 매개변수를 구성하므로 조건을 만족하는 입력에서만 해당 오버로드가 후보에 남습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

template <typename PointerType, TEMPLATE_REQUIRES(TIsPointer<PointerType>::Value)>
constexpr bool HasAddress(PointerType Pointer)
{
	return Pointer != nullptr;
}

int32 Value = 0;
HasAddress(&Value);                        // true
HasAddress(static_cast<int32*>(nullptr));  // false
// HasAddress(Value);                      // 컴파일 오류: 포인터 조건을 만족하지 않습니다.
```

[선언 헤더](../../../Core/Public/Templates/TypeTraits.h) · [TypeTraits 목록](#목차)

## 문자와 컨테이너

- [`TIsChar`](#tischar) — 프로젝트의 ANSI, 와이드, UTF-8·16·32 코드 유닛 타입과 그 `const` `volatile` 한정 형태를 인식합니다.
- [`TIsFixedWidthCharEncoding`](#tisfixedwidthcharencoding) — 이 구현은 `const` `volatile` 제거 후 `ANSICHAR`, `WIDECHAR`, `UTF32CHAR`와 일치하는지를 검사합니다.
- [`TIsCharEncodingCompatibleWith`](#tischarencodingcompatiblewith) — 같은 타입, ANSI에서 UTF-8 방향, WIDECHAR와 UTF16CHAR 양방향을 허용합니다.
- [`TIsCharEncodingCompatibleWithTCHAR`](#tischarencodingcompatiblewithtchar) — 목적지를 `wchar_t`로 고정한 호환성 별칭입니다.
- [`TIsCharEncodingSimplyConvertibleTo`](#tischarencodingsimplyconvertibleto) — 인코딩이 호환되거나, 원본이 구현상 고정폭이고 목적 코드 유닛이 원본 이상 크기이면 참입니다.
- [`TIsContiguousContainer`](#tiscontiguouscontainer) — 기본값은 `false`입니다.
- [`TIsArrayOrRefOfTypeByPredicate`](#tisarrayorrefoftypebypredicate) — C 배열 또는 고정 길이 배열의 `lvalue` 참조에서 원소의 `const` `volatile`를 제거하고 Predicate를 적용합니다.
- [`TIsValidVariadicFunctionArg`](#tisvalidvariadicfunctionarg) — 열거형을 허용하고, 그 외에는 내부 `Tester` 오버로드가 지원하는 인자로 전달 가능한지 검사합니다.

### TIsChar

`TIsChar<T>`

Argus 문자열 API가 버퍼의 원소를 코드 유닛으로 받아들일 수 있는지 판정합니다. 지원 타입을 한곳에 정의하므로 단일 문자와 문자 범위에 같은 기준을 적용할 수 있습니다. 예를 들어 `FGenericString::CanConvertCodepoint`는 원본과 목적 타입을 각각 검사하고, `FKrnlString`은 입력 범위에서 원소 타입을 추출한 뒤 검사합니다. 읽기 전용 버퍼에도 같은 규칙을 적용하도록 `const`와 `volatile` 한정 형태는 원래 타입의 판정을 따릅니다.

판정 대상은 원소의 타입입니다. Argus에서 `UTF8CHAR`는 `uint8`의 별칭이므로 `TIsChar<uint8>::Value`도 참입니다. 따라서 임의의 바이트 버퍼도 이 타입 검사를 통과할 수 있으며, 실제 바이트열의 UTF-8 유효성은 내용을 읽어야 판단할 수 있습니다. [문자 타입 정의](../../../Core/Public/Misc/Types.h) · [문자 범위 판정](../../../Kernel/Public/Containers/KrnlString.h)

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsChar<ANSICHAR>::Value;        // true
TIsChar<const WIDECHAR>::Value;  // true
TIsChar<UTF8CHAR>::Value;        // true
TIsChar<bool>::Value;            // false
```

[선언 헤더](../../../Core/Public/Templates/IsChar.h) · [TypeTraits 목록](#목차)

### TIsFixedWidthCharEncoding

`TIsFixedWidthCharEncoding<Encoding>`

Argus가 어떤 문자 타입을 원소 단위로 처리하는 고정폭 변환 경로에 넣을지 정합니다. 예를 들어 UTF-8의 코드 유닛 크기는 항상 1바이트지만, ‘가’를 디코딩하려면 세 코드 유닛을 함께 읽어야 합니다. 따라서 `sizeof`만으로 이 경로를 선택할 수 없습니다. 이 특성은 문자 타입인지 먼저 검사하고, cv 한정자를 제거한 타입이 `ANSICHAR`, `WIDECHAR`, `UTF32CHAR` 가운데 하나일 때 참을 반환합니다.

`FGenericString::CanConvertCodepoint`는 원본 타입이 이 조건을 만족할 때 원소 하나를 받아 목적 타입에 담을 수 있는지 검사합니다. 여기서 ‘고정폭’은 Argus의 처리 기준입니다. 예를 들어 16비트 `WIDECHAR`는 이 경로에 들어가지만, UTF-16 서로게이트 쌍으로 표현한 코드 포인트 하나는 여전히 버퍼 원소 두 개를 차지합니다. [원소 변환 판정](../../../Core/Public/Misc/GenericString.h)

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsFixedWidthCharEncoding<ANSICHAR>::Value;   // true
TIsFixedWidthCharEncoding<WIDECHAR>::Value;   // true
TIsFixedWidthCharEncoding<UTF32CHAR>::Value;  // true
TIsFixedWidthCharEncoding<UTF8CHAR>::Value;   // false
```

[선언 헤더](../../../Core/Public/Templates/IsFixedWidthCharEncoding.h) · [TypeTraits 목록](#목차)

### TIsCharEncodingCompatibleWith

`TIsCharEncodingCompatibleWith<SrcEncoding, DestEncoding>`

원본 코드 유닛의 비트 표현을 목적 버퍼에 그대로 복사해도 되는 조합을 정합니다. 같은 문자 타입끼리는 이 조건을 만족합니다. `FGenericString::Convert`는 이 조건을 먼저 검사하고, 참이면 목적 버퍼의 용량을 확인한 뒤 `SrcSize * sizeof(SourceEncoding)`바이트를 한 번에 복사합니다.

**`WIDECHAR` ↔ `UTF16CHAR`는 Windows의 와이드 문자열 표현을 반영한 예외입니다.** Windows에서 `wchar_t` 한 개는 16비트 UTF-16 코드 유닛 하나를 담습니다. 따라서 Argus의 `WIDECHAR`(`wchar_t`) 버퍼와 `UTF16CHAR`(`uint16`) 버퍼 사이에서는 서로게이트 쌍을 포함한 코드 유닛열을 어느 방향으로 복사해도 값과 순서가 보존됩니다. 다른 OS에서는 `wchar_t`의 크기와 와이드 문자열의 인코딩이 달라질 수 있으므로, 이 복사 규칙을 적용하려면 해당 플랫폼도 같은 UTF-16 표현을 사용하는지 확인해야 합니다. 현재 구현은 두 방향을 명시적으로 허용하고 `static_assert`로 두 타입의 크기가 같은지 검사합니다. [Windows 문자열 규약](https://learn.microsoft.com/en-us/windows/win32/learnwin32/working-with-strings) · [Argus 문자 타입 정의](../../../Core/Public/Misc/Types.h)

첫 번째 인자는 원본, 두 번째 인자는 목적 타입입니다. Argus는 `ANSICHAR → UTF8CHAR`에 바이트 복사를 허용하고, 역방향은 별도 변환 경로로 보냅니다. ASCII 문자 `A`를 복사하면 양쪽에서 같은 `0x41`을 읽습니다. 특정 ANSI 코드 페이지로 인코딩한 한글을 넘겨도 이 경로는 원본 바이트를 그대로 옮기므로, UTF-8 출력이 필요하다면 원본의 실제 인코딩을 알아야 합니다. [문자 버퍼 변환](../../../Core/Public/Misc/GenericString.h)

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsCharEncodingCompatibleWith<ANSICHAR, UTF8CHAR>::Value;   // true
TIsCharEncodingCompatibleWith<UTF8CHAR, ANSICHAR>::Value;   // false
TIsCharEncodingCompatibleWith<WIDECHAR, UTF16CHAR>::Value;  // true
TIsCharEncodingCompatibleWith<UTF16CHAR, WIDECHAR>::Value;  // true
```

[선언 헤더](../../../Core/Public/Templates/IsCharEncodingCompatibleWith.h) · [TypeTraits 목록](#목차)

### TIsCharEncodingCompatibleWithTCHAR

`TIsCharEncodingCompatibleWithTCHAR<SrcEncoding>`

출력 버퍼가 `wchar_t`로 정해져 있다면 원본 코드 유닛 타입만 전달하세요. 이 별칭은 `TIsCharEncodingCompatibleWith`의 목적 타입을 고정하므로 호출부에서 변환 방향을 바꿔 적을 여지가 없습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsCharEncodingCompatibleWithTCHAR<WIDECHAR>::Value;   // true
TIsCharEncodingCompatibleWithTCHAR<UTF16CHAR>::Value;  // true
TIsCharEncodingCompatibleWithTCHAR<UTF8CHAR>::Value;   // false
```

[선언 헤더](../../../Core/Public/Templates/IsCharEncodingCompatibleWith.h) · [TypeTraits 목록](#목차)

### TIsCharEncodingSimplyConvertibleTo

`TIsCharEncodingSimplyConvertibleTo<SrcEncoding, DestEncoding>`

`SimplyConvertible`은 바이트 복사 또는 원소별 1:1 캐스트로 처리할 수 있다는 뜻입니다. `FGenericString::Convert`는 다음 순서로 경로를 선택합니다.

1. `TIsCharEncodingCompatibleWith<SrcEncoding, DestEncoding>::Value`가 참이면 원본 바이트를 그대로 복사합니다.
2. 그 밖에는 `TIsFixedWidthCharEncoding<SrcEncoding>::Value`가 참이고 `sizeof(DestEncoding) >= sizeof(SrcEncoding)`일 때 각 입력 원소를 목적 타입으로 캐스팅합니다. 예를 들어 `ANSICHAR`의 ASCII 문자 `A`를 `UTF32CHAR` 원소 하나에 담는 경우입니다.

두 조건을 모두 벗어나면 이 특성은 거짓입니다. 예를 들어 `UTF32CHAR → ANSICHAR`는 입력과 출력의 원소 수가 같아도 목적 원소의 폭이 줄어듭니다. Argus는 이런 고정폭 축소 변환을 별도 경로에서 처리하며, 각 값을 목적 타입으로 표현할 수 있는지 검사합니다.

바이트 복사와 원소별 캐스트는 모두 코드 유닛 수를 보존하므로 길이를 명시한 `ConvertedLength`는 원본을 훑지 않고 `SrcLen`을 목적 원소 수로 반환할 수 있습니다. 이 특성은 타입만 검사하므로 입력 데이터의 인코딩 유효성은 별도로 확인해야 합니다. 예를 들어 `WIDECHAR → UTF32CHAR`의 원소별 캐스트 경로에 UTF-16 서로게이트 쌍을 넘기면 두 값이 각각 넓어져 출력 원소 두 개가 됩니다. 하나의 UTF-32 코드 포인트를 얻으려면 쌍을 함께 디코딩해야 합니다. [변환과 출력 길이 계산](../../../Core/Public/Misc/GenericString.h)

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsCharEncodingSimplyConvertibleTo<ANSICHAR, UTF32CHAR>::Value;  // true
TIsCharEncodingSimplyConvertibleTo<WIDECHAR, UTF32CHAR>::Value;  // true
TIsCharEncodingSimplyConvertibleTo<UTF32CHAR, ANSICHAR>::Value;  // false
TIsCharEncodingSimplyConvertibleTo<UTF8CHAR, WIDECHAR>::Value;   // false
```

[선언 헤더](../../../Core/Public/Templates/IsCharEncodingSimplyConvertibleTo.h) · [TypeTraits 목록](#목차)

### TIsContiguousContainer

`TIsContiguousContainer<T>`

시작 주소와 원소 수만으로 범위를 읽으려면 모든 원소가 연속된 메모리에 있어야 합니다. 이 특성은 기본적으로 `false`이며, 기본 헤더에는 고정 길이 C 배열이 등록되어 있습니다. 참조와 cv 한정자는 판정에서 제거합니다. `GetData()` 멤버가 있는 사용자 정의 타입도 연속성을 보장할 때만 등록하세요.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsContiguousContainer<int32[3]>::Value;           // true
TIsContiguousContainer<const int32(&)[3]>::Value;  // true
TIsContiguousContainer<int32*>::Value;             // false
TIsContiguousContainer<int32[]>::Value;            // false
```

[선언 헤더](../../../Core/Public/Templates/IsContiguousContainer.h) · [TypeTraits 목록](#목차)

### TIsArrayOrRefOfTypeByPredicate

`TIsArrayOrRefOfTypeByPredicate<T, Predicate>`

서식 리터럴을 받는 함수에서는 입력이 배열인지, 원소가 허용한 문자 타입인지 함께 확인해야 합니다. 이 특성은 C 배열 또는 고정 길이 배열의 lvalue 참조에서 원소의 cv 한정자를 제거한 뒤 `Predicate`를 적용합니다. 다른 입력은 `false`이므로 포인터를 배열로 잘못 받아들이지 않습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsArrayOrRefOfTypeByPredicate<WIDECHAR[4], TIsChar>::Value;           // true
TIsArrayOrRefOfTypeByPredicate<const WIDECHAR(&)[4], TIsChar>::Value;  // true
TIsArrayOrRefOfTypeByPredicate<WIDECHAR*, TIsChar>::Value;             // false
TIsArrayOrRefOfTypeByPredicate<int32[4], TIsChar>::Value;              // false
```

[선언 헤더](../../../Core/Public/Templates/IsArrayOrRefOfTypeByPredicate.h) · [TypeTraits 목록](#목차)

### TIsValidVariadicFunctionArg

`TIsValidVariadicFunctionArg<T>`

서식 함수의 가변 인자는 호출 경계를 넘기 전에 허용 타입인지 검사할 수 있습니다. 열거형은 허용하고, 나머지 타입은 내부 `Tester` 오버로드에 전달할 수 있는지 확인합니다. 각 인자가 서식 지정자와 일치하는지는 호출부에서 확인하세요.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

enum class EMode
{
	Read
};

struct FRecord
{
};

TIsValidVariadicFunctionArg<int32>::Value;        // true
TIsValidVariadicFunctionArg<const void*>::Value;  // true
TIsValidVariadicFunctionArg<EMode>::Value;        // true
TIsValidVariadicFunctionArg<FRecord>::Value;      // false
```

[선언 헤더](../../../Core/Public/Templates/IsValidVariadicFunctionArg.h) · [TypeTraits 목록](#목차)

## 생성과 재배치

- [`TIsMoveConstructible`](#tismoveconstructible) — `T`를 `T&&`로 생성할 수 있는지 검사합니다.
- [`TIsMoveConstructibleFrom`](#tismoveconstructiblefrom) — 목적 타입 `T`를 `U&&`로 생성할 수 있는지 검사합니다.
- [`TIsTriviallyCopyConstructible`](#tistriviallycopyconstructible) — 구현은 컴파일러의 `__is_trivially_copyable(T)`를 사용합니다.
- [`TIsTriviallyMoveConstructible`](#tistriviallymoveconstructible) — `T&&`를 인자로 하는 `T`의 생성이 `trivial`인지 검사합니다.
- [`TIsTriviallyDestructible`](#tistriviallydestructible) — 컴파일러 내장 판정으로 소멸이 `trivial`인지 검사합니다.
- [`TIsTriviallyRelocatable`](#tistriviallyrelocatable) — `trivial` 이동 생성과 `trivial` 소멸이 모두 가능할 때 `true`입니다.
- [`TIsBitwiseConstructible`](#tisbitwiseconstructible) — 목적 타입 `T`를 원본 `Arg`의 바이트 표현으로 생성할 수 있는지 판정합니다.

### TIsMoveConstructible

`TIsMoveConstructible<T>`

컨테이너가 원소를 새 슬롯으로 옮길 때는 `T&&`를 전달해 `T`를 생성할 수 있는지가 중요합니다. 이 특성은 해당 생성식이 유효한지 검사하므로 `const T&`를 받는 복사 생성자로 생성할 수 있는 경우에도 `true`입니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

struct FImmovable
{
	FImmovable(FImmovable&&) = delete;
};

TIsMoveConstructible<int32>::Value;       // true
TIsMoveConstructible<FImmovable>::Value;  // false
```

[선언 헤더](../../../Core/Public/Templates/IsMoveConstructible.h) · [TypeTraits 목록](#목차)

### TIsMoveConstructibleFrom

`TIsMoveConstructibleFrom<T, U>`

서로 다른 타입의 원소를 옮길 때는 원본과 목적 타입의 조합으로 생성 가능성을 확인해야 합니다. 목적 타입 `T`를 첫 번째 인자로, 원본 타입 `U`를 두 번째 인자로 전달하면 `U&&`로 `T`를 생성할 수 있는지 검사합니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsMoveConstructibleFrom<int64, int32>::Value;   // true
TIsMoveConstructibleFrom<int32*, int32>::Value;  // false
```

[선언 헤더](../../../Core/Public/Templates/IsMoveConstructible.h) · [TypeTraits 목록](#목차)

### TIsTriviallyCopyConstructible

`TIsTriviallyCopyConstructible<T>`

원소별 생성 대신 객체의 바이트 표현을 복사할 수 있는지 검사할 때 사용하세요. Argus 구현은 컴파일러의 `__is_trivially_copyable(T)`를 사용하므로 복사 생성자 하나의 속성보다 넓은 조건을 검사합니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

struct FRecord
{
	FRecord(const FRecord&)
	{
	}
};

TIsTriviallyCopyConstructible<uint32>::Value;   // true
TIsTriviallyCopyConstructible<FRecord>::Value;  // false
```

[선언 헤더](../../../Core/Public/Templates/IsTriviallyCopyConstructible.h) · [TypeTraits 목록](#목차)

### TIsTriviallyMoveConstructible

`TIsTriviallyMoveConstructible<T>`

원소를 새 위치로 옮길 때 이동 생성 과정에서 사용자 코드가 실행될 수 있습니다. 이 특성은 `T&&`로 `T`를 생성하는 연산이 trivial한지 검사해 원소 이동 경로를 선택할 수 있게 합니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

struct FRecord
{
	FRecord(FRecord&&)
	{
	}
};

TIsTriviallyMoveConstructible<int32>::Value;    // true
TIsTriviallyMoveConstructible<FRecord>::Value;  // false
```

[선언 헤더](../../../Core/Public/Templates/IsTriviallyMoveConstructible.h) · [TypeTraits 목록](#목차)

### TIsTriviallyDestructible

`TIsTriviallyDestructible<T>`

컨테이너에서 원소를 제거할 때는 자원을 정리하는 소멸자가 호출되어야 합니다. 이 특성은 컴파일러 내장 판정으로 소멸이 trivial한 타입을 구분하므로, 소멸 과정에 수행할 작업이 있는 원소를 별도로 처리할 수 있습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

struct FRecord
{
	~FRecord()
	{
	}
};

TIsTriviallyDestructible<int32>::Value;    // true
TIsTriviallyDestructible<FRecord>::Value;  // false
```

[선언 헤더](../../../Core/Public/Templates/IsTriviallyDestructible.h) · [TypeTraits 목록](#목차)

### TIsTriviallyRelocatable

`TIsTriviallyRelocatable<T>`

배열의 저장소를 재할당하면 원소를 새 위치로 옮기고 이전 위치에서의 수명을 끝내야 합니다. Argus는 이동 생성과 소멸이 모두 trivial할 때 원소를 바이트 단위로 재배치할 수 있다고 판정합니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

struct FRecord
{
	~FRecord()
	{
	}
};

TIsTriviallyRelocatable<uint32>::Value;   // true
TIsTriviallyRelocatable<FRecord>::Value;  // false
```

[선언 헤더](../../../Core/Public/Templates/IsTriviallyRelocatable.h) · [TypeTraits 목록](#목차)

### TIsBitwiseConstructible

`TIsBitwiseConstructible<T, Arg>`

배열의 원소를 새 버퍼로 옮길 때, 원본의 바이트를 그대로 옮겨도 올바른 목적 원소가 만들어지는 타입 조합이 있습니다. 예를 들어 Argus는 `int32`에서 `uint32`로 이동할 때 32비트 표현을 그대로 사용할 수 있습니다. 반면 `int32`에서 `int64`로 이동하려면 각 값을 64비트 정수로 변환해야 합니다.

`TIsBitwiseConstructible<T, Arg>`는 **목적 타입 `T`를 원본 타입 `Arg`의 바이트 표현으로 생성할 수 있는지** 컴파일 시점에 판정합니다. 방향도 중요합니다. `int32*`를 `const int32*`로 옮기면 읽기 전용 접근을 유지할 수 있지만, 반대 방향은 쓰기 권한을 추가하므로 허용하지 않습니다.

- **동일한 타입** — `TIsTriviallyCopyConstructible<T>::Value`를 따릅니다.
- **원시 포인터** — 같은 포인터 타입과 `U*`에서 `const U*`로의 변환을 허용합니다.
- **고정폭 정수** — 프로젝트의 `8·16·32·64`비트 정수 중 폭이 같은 `signed`/`unsigned` 쌍을 양방향으로 허용합니다.
- **그 밖의 서로 다른 타입** — 기본값은 `false`입니다. 암묵적인 형변환이 가능하다는 것만으로는 허용하지 않으며, 크기가 같거나 C++ 값 변환이 가능하다는 조건만으로는 바이트 복사를 허용하지 않습니다.

전달 참조에서 타입을 추론했다면 먼저 참조를 제거하고 원소 타입으로 검사하세요.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

TIsBitwiseConstructible<uint32, int32>::Value;         // true
TIsBitwiseConstructible<const int32*, int32*>::Value;  // true
TIsBitwiseConstructible<int32*, const int32*>::Value;  // false
TIsBitwiseConstructible<int64, int32>::Value;          // false
TIsBitwiseConstructible<float, int32>::Value;          // false, 같은 크기여도 값 변환이 필요합니다.
```

#### TArray에서 이동 경로를 선택하는 과정

`Dest.InitializeFromMove(Source)`는 원소 수와 용량이 모두 0인 목적 배열을 받습니다. 내부의 `MoveToEmpty`는 먼저 **기존 할당 블록을 그대로 인수할 수 있는지** 확인합니다. 

두 배열의 원소 타입이 같고 `TryMoveAllocationFromOther`가 성공하면 목적 배열이 기존 버퍼를 소유합니다. 이 경로에서는 원소 주소가 유지되며 원소별 생성이나 바이트 복사가 발생하지 않습니다. [배열 구현](../../../Kernel/Public/Containers/KrnlArray.h)

기존 블록을 인수할 수 없으면 목적 배열이 새 버퍼를 확보합니다. 옮길 원소가 있으면 `RelocateItemsFrom<DestElementType, SourceElementType>`이 다음 기준으로 작업을 선택합니다. [재배치 구현](../../../Core/Public/Memory/Memory.h)

- **원소 타입이 같음** — [`TIsTriviallyRelocatable`](#tistriviallyrelocatable)이 참이면 원소 구간을 `FMemory::Memmove`로 옮깁니다. 거짓이면 목적 원소를 하나씩 생성하고 원본 원소를 소멸시킵니다.
- **원소 타입이 다르고 `TIsBitwiseConstructible<Dest, Source>`와 [`TIsTriviallyDestructible<Source>`](#tistriviallydestructible)가 모두 참** — 원본 원소마다 소멸자를 호출할 필요가 없으므로 구간 전체를 `FMemory::Memmove` 한 번으로 옮깁니다. 이 분기에서는 `static_assert`로 두 원소의 크기도 확인합니다.
- **서로 다른 타입에서 위 조건을 충족하지 않음** — 각 원본 원소를 전달해 목적 원소를 생성한 뒤 원본 원소를 소멸시킵니다. 해당 인자로 목적 타입을 생성할 수 있어야 합니다.

다음 예에서는 원소 타입이 다르므로 새 버퍼를 확보합니다. `TIsBitwiseConstructible<uint32, int32>`와 원본 `int32`의 trivial 소멸 조건이 모두 참이어서 두 원소를 한 번에 옮깁니다. 성공하면 원본 배열의 할당이 해제되고 원소 수와 용량이 0이 됩니다.

```cpp
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlArray.h"

TNonPageArray<int32> Source;
TNonPageArray<uint32> Dest;

const int32 Values[] = {-1, 42};

if (!ContainerSuccess(Source.InitializeFromCopy(Values, 2)))
{
	return false;
}
if (!ContainerSuccess(Dest.InitializeFromMove(Source)))
{
	return false;
}

Dest[0];       // 0xFFFFFFFFu (-1의 32비트 표현)
Dest[1];       // 42u

const int32 Remaining = Source.Num();  // 0
const int32 Capacity = Source.Max();   // 0
```

헤더의 내부 함수 `MoveOrCopy`에는 별도의 판정이 있습니다. 

`CanMoveTArrayPointersBetweenArrayTypes<FromArray, ToArray>()`는 할당자 타입이 같을 때 원소 타입의 일치 여부 또는 `TIsBitwiseConstructible<FromElementType, ToElementType>`를 검사합니다. 

이 헬퍼에 적힌 인자 순서는 위 재배치 함수와 반대입니다. 현재 공개 `InitializeFromMove`에서 실행되는 분기를 추적할 때는 `MoveToEmpty`와 `RelocateItemsFrom<Dest, Source>`를 따라가세요. [TArray API](../Containers/TArray.md#initializefrommove)

[선언 헤더](../../../Core/Public/Templates/TypeTraits.h) · [TypeTraits 목록](#목차)

## 타입 목록과 함수 분석

- [`TTypeList`](#ttypelist) — 순서를 보존하는 컴파일 시점 타입 목록입니다.
- [`TTypeAt`](#ttypeat) — `0`부터 시작하는 위치의 타입을 `Type`으로 반환합니다.
- [`TIndexSequence`](#tindexsequence) — 정수 인덱스 팩을 타입으로 묶어 함수 템플릿에서 전개합니다.
- [`TMakeIndexSequence`](#tmakeindexsequence) — `0`부터 `N-1`까지의 `TIndexSequence`를 생성하는 별칭입니다.
- [`TFunctionTraits`](#tfunctiontraits) — 일반 함수 포인터 및 `noexcept` 함수 포인터에서 반환 타입, 인자 목록, 개수, 위치별 타입을 얻습니다.
- [`TIsConstexprInvocable`](#tisconstexprinvocable) — 지정한 함수와 인자로 `Invoke(Fn, Args...)`를 상수식에서 평가할 수 있는지 검사합니다.

### TTypeList

`TTypeList<Args...>`

함수의 인자 타입을 다른 템플릿에 전달할 때는 값을 생성하지 않고도 선언 순서를 유지할 수 있습니다. 타입을 순서대로 `TTypeList`에 묶고, 특정 위치의 타입이 필요할 때 `TTypeAt`에 전달하세요.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using FFields = TTypeList<int32, bool>;
using FReversedFields = TTypeList<bool, int32>;

TIsSame<FFields, TTypeList<int32, bool>>::Value;       // true
TIsSame<FFields, FReversedFields>::Value;              // false
using First = TTypeAt<0, FFields>::Type;               // int32
using OtherFirst = TTypeAt<0, FReversedFields>::Type;  // bool
```

[선언 헤더](../../../Core/Public/Templates/TypeTraits.h) · [TypeTraits 목록](#목차)

### TTypeAt

`TTypeAt<Index, TypeList>`

함수의 첫 번째와 세 번째 매개변수가 같은 타입이어도 각 위치는 별도로 조회할 수 있습니다. 0부터 시작하는 인덱스와 타입 목록을 전달하면 해당 위치의 타입을 `Type`으로 얻습니다. 범위를 벗어난 인덱스에는 `Type`이 없습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using FFields = TTypeList<int32, bool, const WIDECHAR*>;

using Result1 = TTypeAt<0, FFields>::Type;  // int32
using Result2 = TTypeAt<1, FFields>::Type;  // bool
using Result3 = TTypeAt<2, FFields>::Type;  // const WIDECHAR*
```

[선언 헤더](../../../Core/Public/Templates/TypeTraits.h) · [TypeTraits 목록](#목차)

### TIndexSequence

`TIndexSequence<Indices...>`

튜플의 원소 타입이 위치마다 다르면 각 위치를 컴파일 시점에 지정해야 합니다. 정수 인덱스를 하나의 타입에 묶어 함수 템플릿에 전달하면, 인덱스 팩을 전개해 위치별 코드를 생성할 수 있습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

template <size_t... Indices>
constexpr size_t Count(TIndexSequence<Indices...>)
{
	return sizeof...(Indices);
}

Count(TIndexSequence<>{});      // 0
Count(TIndexSequence<4>{});     // 1
Count(TIndexSequence<0, 2>{});  // 2
```

[선언 헤더](../../../Core/Public/Templates/TypeTraits.h) · [TypeTraits 목록](#목차)

### TMakeIndexSequence

`TMakeIndexSequence<N>`

튜플의 모든 필드를 순회할 때는 필드 수 `N`을 전달하세요. `0`부터 `N - 1`까지의 `TIndexSequence`를 생성하므로 필드 수가 바뀌어도 인덱스 목록을 다시 작성할 필요가 없습니다. `N`이 0이면 빈 시퀀스입니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using Result1 = TMakeIndexSequence<0>;  // TIndexSequence<>
using Result2 = TMakeIndexSequence<1>;  // TIndexSequence<0>
using Result3 = TMakeIndexSequence<3>;  // TIndexSequence<0, 1, 2>
```

[선언 헤더](../../../Core/Public/Templates/TypeTraits.h) · [TypeTraits 목록](#목차)

### TFunctionTraits

`TFunctionTraits<FunctionPointer>`

함수를 그래프 노드로 표현할 때는 몇 개의 값을 입력받고 어떤 타입의 값을 출력하는지 알아야 합니다. 이 정보를 함수 선언과 별도로 작성하면 매개변수를 추가하거나 순서를 바꿀 때 노드 정의도 함께 고쳐야 합니다. `TFunctionTraits`를 사용하면 함수를 호출하지 않고도 함수 포인터 타입에서 필요한 정보를 컴파일 시점에 읽을 수 있습니다.

이미 선언된 함수에는 `TFunctionTraits<decltype(&함수명)>`을 사용하세요. 일반 함수 포인터와 `noexcept` 함수 포인터 모두 같은 방식으로 조회합니다. 정적 멤버 함수의 주소도 일반 함수 포인터이므로 사용할 수 있습니다. 함수 타입 자체, 비정적 멤버 함수 포인터, 람다 객체에는 직접 적용할 수 없습니다.

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

int32 ReadText(const WIDECHAR* Text, uint32& OutOffset) noexcept;
using FReadTextTraits = TFunctionTraits<decltype(&ReadText)>;

FReadTextTraits::ArgumentCount;                   // 2
using Result = FReadTextTraits::ReturnType;       // int32
using Params = FReadTextTraits::ArgumentsTypes;   // TTypeList<const WIDECHAR*, uint32&>
using First = FReadTextTraits::ArgumentType<0>;   // const WIDECHAR*
using Second = FReadTextTraits::ArgumentType<1>;  // uint32&
```

`ArgumentsTypes`는 매개변수를 선언 순서대로 담은 [타입 목록](#ttypelist)입니다. 목록 전체를 다른 템플릿에 전달할 때 사용하세요. 하나만 필요하면 `ArgumentType<Index>`로 바로 꺼낼 수 있습니다. 위 예제에서 두 번째 인자는 `uint32&`이므로 조회한 타입에도 참조가 남습니다. 첫 번째 인자의 `const` 역시 포인터가 가리키는 문자 타입에 그대로 남습니다.

인덱스는 0부터 시작합니다. `ReadText`에서 유효한 인덱스는 0과 1이며, `ArgumentType<2>`를 요청하면 컴파일 오류가 발생합니다. 매개변수가 없는 함수는 `ArgumentCount`가 0이고 `ArgumentsTypes`가 빈 목록입니다.

```cpp
#include "Core/Public/Templates/TypeTraits.h"

using FOnCompleteTraits = TFunctionTraits<void(*)()>;

FOnCompleteTraits::ArgumentCount;                   // 0
using Result = FOnCompleteTraits::ReturnType;       // void
using Inputs = FOnCompleteTraits::ArgumentsTypes;   // TTypeList<>
```

#### 그래프 노드의 입력과 출력에 적용하는 방법

Argus의 `TGraphNodeBuilder`는 `ArgumentCount`로 입력 인덱스 목록을 만들고, 각 위치의 `ArgumentType<Index>`에서 참조와 최상위 `const` `volatile` 한정자를 제거한 뒤 입력 핀의 타입을 결정합니다. 예를 들어 `uint32&` 매개변수의 핀 타입을 조회할 때는 `uint32`를 사용합니다. 함수 시그니처는 그대로 보존되므로 참조를 제거하는 시점은 핀을 만드는 코드에서 선택할 수 있습니다. [그래프 노드 빌더](../../../Kernel/Private/PolicyInterpreter/Graph/GraphNode.h) · [TRemoveCVReference](#tremovecvreference)

출력 핀에는 `ReturnType`을 사용합니다. 위의 `FOnCompleteTraits`처럼 반환 타입이 `void`인 함수도 특성 조회는 가능하지만, 값을 출력해야 하는 이 빌더는 `static_assert`로 해당 함수를 제외합니다.

[선언 헤더](../../../Core/Public/Templates/TypeTraits.h) · [TypeTraits 목록](#목차)

### TIsConstexprInvocable

`TIsConstexprInvocable<Fn, Args...>`

`Fn`에는 함수 포인터를, `Args...`에는 호출에 사용할 컴파일 시점 값을 전달합니다. `Invoke(Fn, Args...)`가 유효하고 상수식에서 평가될 수 있으면 `::Value`가 `true`입니다. `::IsConstexpr`도 같은 값을 제공합니다.

아래 예제에서 `DoubleValue(3)`는 `Invoke`를 통해서도 컴파일 시점에 평가됩니다. 일반 함수를 전달하거나 호출에 필요한 인자를 생략하면 `false`입니다. [Invoke 구현](../../../Core/Public/Templates/Invoke.h)

#### 사용 예

```cpp
#include "Core/Public/Templates/TypeTraits.h"

constexpr int32 DoubleValue(int32 Value) { return Value * 2; }
int32 RuntimeDouble(int32 Value) { return Value * 2; }

Invoke(&DoubleValue, 3); // 6
TIsConstexprInvocable<&DoubleValue  , 3>::Value;   // true
TIsConstexprInvocable<&RuntimeDouble, 3>::Value;   // false
TIsConstexprInvocable<&DoubleValue>::IsConstexpr;  // false, 필수 인자가 누락되었습니다.
```

[선언 헤더](../../../Core/Public/Templates/TypeTraits.h) · [TypeTraits 목록](#목차)

## 커널 할당자

- [`TCanSwapAllocationBlocks`](#tcanswapallocationblocks) — 두 할당자가 원소를 제자리에 둔 채 저장소의 소유권을 교환할 수 있는지 검사합니다.

### TCanSwapAllocationBlocks

`TCanSwapAllocationBlocks<A, B>`

두 배열에 이미 값이 들어 있고 그 내용을 맞바꾸려는 경우를 생각해 보세요. 각 배열이 별도로 할당한 메모리 블록을 소유한다면, 원소를 새 위치에 하나씩 생성하는 대신 **어느 배열이 어느 블록을 소유하는지** 바꿀 수 있습니다. 이때 새 소유자는 기존 원소를 올바른 타입으로 읽고, 나중에 그 블록을 해제할 수 있어야 합니다.

`Argus::Allocator::TypeTraits::TCanSwapAllocationBlocks<A, B>::Value`는 두 **할당자 타입**이 이 방식의 교환을 지원하는지 컴파일 시점에 판정합니다. 기본값은 `false`입니다. 현재 헤더는 양쪽 모두 타입 지정 선형 할당자 `TKrnlElLinearAllocator<ElementType, SizeType, PoolType>`인 경우에만 다음 조건을 검사합니다.

- **원소 타입**이 정확히 같아야 합니다. 블록을 넘겨도 이미 생성된 객체는 원래 타입으로 계속 살아 있습니다. 예를 들어 `int32`와 `uint32`는 폭이 같고 바이트 단위 생성이 가능한 조합이지만, 기존 `int32` 객체가 들어 있는 블록을 `uint32` 배열의 저장소로 인수하는 조건은 충족하지 않습니다.
- **크기 타입**이 정확히 같아야 합니다. 양쪽 할당자가 원소 수와 용량을 같은 타입으로 표현하는 조합만 허용합니다. 현재 두 배열의 원소 수가 작은 경우에도 `int32`와 `int64`를 사용하는 할당자 쌍의 결과는 `false`입니다.
- **메모리 풀 종류**가 같아야 합니다. 블록을 교환해도 메모리는 처음 할당된 풀에 남습니다. `NonPaged` 배열이 `Paged` 블록을 인수하면, 이후 `DISPATCH_LEVEL`에서 그 배열의 원소에 안전하게 접근할 수 없습니다. 따라서 두 할당자가 사용하는 풀 종류가 다르면 `false`입니다. 풀이 같더라도 현재 IRQL에서 해당 메모리에 접근할 수 있는지는 호출자가 확인해야 합니다.

**선형 할당자**는 커널 풀에서 확보한 별도 블록에 원소를 저장합니다. 두 배열이 블록의 소유권을 교환하면 원소는 원래 주소에 남고, 각 배열은 자신이 인수한 블록을 나중에 풀에 반환합니다. 할당을 추적하는 풀 태그도 블록과 함께 인계되므로 두 태그의 값이 달라도 교환할 수 있습니다.

**고정 할당자**는 각 배열 안에 정해진 크기의 공간을 두고 그곳에 원소를 저장합니다. 두 배열의 용량이 같아도 한쪽의 저장 공간은 그 배열의 수명이 끝날 때 함께 사라집니다. 따라서 두 배열의 내용을 바꾸려면 원소를 서로의 저장 공간으로 옮겨야 하며, 블록의 소유권만 교환할 수 있는지를 묻는 이 특성은 `false`입니다.

#### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlContainerAllocator.h"

using namespace Argus::Allocator::TypeTraits;

using FLinearAllocator       = TKrnlElLinearAllocator<int32,  int32, EPoolType::NonPaged>;
using FOtherElementAllocator = TKrnlElLinearAllocator<uint32, int32, EPoolType::NonPaged>;
using FOtherSizeAllocator    = TKrnlElLinearAllocator<int32,  int64, EPoolType::NonPaged>;
using FOtherPoolAllocator    = TKrnlElLinearAllocator<int32,  int32, EPoolType::Paged>;
using FFixedAllocator        = TKrnlElFixedAllocator<int32, int32, 8>;

TCanSwapAllocationBlocks<FLinearAllocator, FLinearAllocator>::Value;        // true
TCanSwapAllocationBlocks<FLinearAllocator, FOtherElementAllocator>::Value;  // false, 원소 타입이 다릅니다.
TCanSwapAllocationBlocks<FLinearAllocator, FOtherSizeAllocator>::Value;     // false, 크기 타입이 다릅니다.
TCanSwapAllocationBlocks<FLinearAllocator, FOtherPoolAllocator>::Value;     // false, 풀 종류가 다릅니다.
TCanSwapAllocationBlocks<FFixedAllocator, FFixedAllocator>::Value;          // false, 각 객체가 내부 버퍼를 보유합니다.
```

#### TArray에서 교환한 뒤의 상태

`TArray::Swap`은 두 할당자 타입이 블록 교환을 지원하는지 컴파일 시점에 확인합니다. 허용된 조합이면 블록의 소유권과 함께 원소 수와 용량을 교환합니다. 추가 할당과 원소별 생성·소멸이 없어 원소 수에 관계없이 O(1)입니다. 교환 전에 얻은 원소 포인터는 같은 주소의 같은 객체를 가리키고, 그 객체를 소유하는 배열만 바뀝니다. 같은 배열을 두 번 전달하면 그대로 반환합니다. [Swap 및 TrySwap 구현](../../../Kernel/Public/Containers/KrnlArray.h)

```cpp
#include "Kernel/Public/Containers/KrnlContainerForward.h"
#include "Kernel/Public/Containers/KrnlArray.h"

using FArray = TNonPageArray<int32>;
FArray First;
FArray Second;

const int32 Values[] = {10, 20};

if (!ContainerSuccess(First.InitializeFromCopy(Values, 2)))
{
	return false;
}
if (Second.Push(42) == INDEX_NONE)
{
	return false;
}

const int32* Original = First.GetData();
FArray::Swap(First, Second);
// First = [42], Second = [10, 20]
// Second.GetData() == Original, *Original == 10

TPageArray<int32> Paged;
const bool bSwapped = FArray::TrySwap(First, Paged);  // false, First와 Paged 모두 기존 상태 유지
```

여러 종류의 할당자를 받는 템플릿에서 지원 여부에 따라 다음 작업을 선택하려면 `TrySwap`을 사용하세요. `Value`가 참이면 `Swap`을 호출하고 `true`를 반환합니다. 거짓이면 두 배열을 그대로 두고 `false`를 반환합니다. 이때 원소를 복사하거나 이동하는 대체 경로는 실행되지 않습니다.

새 저장소로 원소를 옮겨야 하는 경우에는 객체의 주소와 수명이 달라지므로 별도의 판정이 필요합니다. Argus의 원소 재배치 코드는 조건이 맞으면 바이트 단위로 옮기고, 그렇지 않으면 목적 원소를 생성한 뒤 원본 원소를 소멸시킵니다. 블록 교환에서는 원소가 제자리에 남으므로 이 특성 자체는 원소의 trivial 재배치 가능성을 요구하지 않습니다. [`TIsTriviallyRelocatable`](#tistriviallyrelocatable) · [`TIsBitwiseConstructible`과 배열 이동](#tisbitwiseconstructible)

[선언 헤더](../../../Kernel/Public/Containers/KrnlContainerAllocator.h) · [TypeTraits 목록](#목차)

## 스마트 포인터

- [`TIsSharedPtr`](#tissharedptr) — 공유 포인터와 그 `const` `volatile` 한정 타입을 인식합니다.
- [`TIsWeakPtr`](#tisweakptr) — 약한 포인터 타입과 그 `const` `volatile` 한정 형태인지 검사합니다.
- [`TIsWeakPtr_V`](#tisweakptr_v) — 약한 포인터 여부를 `bool` 변수 템플릿으로 직접 읽습니다.
- [`TIsUniquePtr`](#tisuniqueptr) — 삭제자 타입에 관계없이 단독 소유 포인터의 특수화를 인식합니다.

### TIsSharedPtr

`TIsSharedPtr<T>`

핸들을 복사해 객체의 수명을 연장하는 오버로드에서는 공유 포인터 타입인지 먼저 확인하세요. 이 특성은 Argus 공유 포인터와 그 cv 한정 형태를 인식합니다. 전달 참조로 받은 인자를 검사할 때는 먼저 참조를 제거하세요.

#### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlSmartPointer.h"

TIsSharedPtr<TKrnlSharedPtr<int32>>::Value;        // true
TIsSharedPtr<const TKrnlSharedPtr<int32>>::Value;  // true
TIsSharedPtr<TKrnlSharedPtr<int32>&>::Value;       // false
TIsSharedPtr<TUniquePtr<int32>>::Value;            // false
```

[선언 헤더](../../../Kernel/Public/Containers/KrnlSmartPointer.h) · [TypeTraits 목록](#목차)

### TIsWeakPtr

`TIsWeakPtr<T>`

약한 참조를 보관하는 동안 객체가 소멸할 수 있습니다. 이 특성은 Argus 약한 포인터와 그 cv 한정 형태를 인식하므로, 제네릭 코드에서 객체에 접근하기 전에 강한 참조로 승격하는 경로를 선택할 수 있습니다.

#### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlSmartPointer.h"

TIsWeakPtr<TKrnlWeakPtr<int32>>::Value;        // true
TIsWeakPtr<const TKrnlWeakPtr<int32>>::Value;  // true
TIsWeakPtr<TKrnlWeakPtr<int32>&>::Value;       // false
TIsWeakPtr<TKrnlSharedPtr<int32>>::Value;      // false
```

[선언 헤더](../../../Kernel/Public/Containers/KrnlSmartPointer.h) · [TypeTraits 목록](#목차)

### TIsWeakPtr_V

`TIsWeakPtr_V<T>`

약한 포인터 전용 처리 경로를 `if constexpr`로 선택할 때는 `TIsWeakPtr_V<T>`를 조건식에 바로 사용할 수 있습니다. 이 변수 템플릿은 약한 포인터와 그 cv 한정 형태를 `bool` 상수로 판정합니다.

#### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlSmartPointer.h"

TIsWeakPtr_V<TKrnlWeakPtr<int32>>;        // true
TIsWeakPtr_V<const TKrnlWeakPtr<int32>>;  // true
TIsWeakPtr_V<TKrnlWeakPtr<int32>&>;       // false
TIsWeakPtr_V<TKrnlSharedPtr<int32>>;      // false
```

[선언 헤더](../../../Kernel/Public/Containers/KrnlSmartPointer.h) · [TypeTraits 목록](#목차)

### TIsUniquePtr

`TIsUniquePtr<T>`

단독 소유 핸들을 전달할 때는 객체의 해제 책임도 함께 이동해야 합니다. 삭제자 타입과 최상위 cv 한정자에 관계없이 Argus 단독 소유 포인터를 인식하므로, 같은 소유권 규칙을 적용하는 오버로드를 하나로 작성할 수 있습니다.

#### 사용 예

```cpp
#include "Kernel/Public/Containers/KrnlSmartPointer.h"

TIsUniquePtr<TUniquePtr<int32>>::Value;        // true
TIsUniquePtr<const TUniquePtr<int32>>::Value;  // true
TIsUniquePtr<TUniquePtr<int32>&>::Value;       // false
TIsUniquePtr<TKrnlSharedPtr<int32>>::Value;    // false
```

[선언 헤더](../../../Kernel/Public/Containers/KrnlSmartPointer.h) · [TypeTraits 목록](#목차)
