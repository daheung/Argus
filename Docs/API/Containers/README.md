# Argus 커널 컨테이너 API

커널에서 이벤트를 처리할 때는 호출 중에만 읽을 데이터와 콜백이 끝난 뒤에도 보관할 데이터를 구분해야 합니다. 예를 들어 경로에서 파일 이름을 잠시 읽을 때는 `FStringView`로 원본을 참조하고, 그 이름을 이벤트와 함께 보관할 때는 `FString`에 복사할 수 있습니다. 아래 목록에서 필요한 타입을 선택하면 공개 함수의 호출 예와 반환값을 확인할 수 있습니다.

공개 헤더의 include 경로는 `Kernel/Public/Containers/`로 시작합니다.

## 용도에 맞는 타입 선택

- **값 추가 및 조회** — 인덱스로 임의 원소를 읽거나 중간에서 제거하려면 [`TArray`](TArray.md)를 사용하세요. 생산 순서대로 처리하려면 [`TQueue`](TQueue.md)의 용량과 가득 찼을 때의 반환값을 확인하세요.
- **경로 및 이름 처리** — 호출 중에 경로를 분리하려면 [`FStringView`](FStringView.md), 결과를 보관하고 편집하려면 [`FString`](FString.md)이 적합합니다. 최대 길이가 정해진 레코드 필드에는 [`FName`](FName.md)을 값으로 저장할 수 있습니다.
- **객체 수명 관리** — 소유자가 하나이면 [`TUniquePtr`](TUniquePtr.md), 여러 호출자가 수명을 공유하면 [`TKrnlSharedPtr`](TKrnlSharedPtr.md)를 사용하세요. 객체의 소멸을 허용하면서 관찰하려면 [`TKrnlWeakPtr`](TKrnlWeakPtr.md)로 참조한 뒤 접근 시점에 승격하세요.

## 클래스별 함수 레퍼런스

컨테이너에서 사용하는 타입 판정, 변환, 재배치 및 할당자 호환 조건은 [`TypeTraits API`](../TypeTraits/README.md)에서 확인할 수 있습니다.

각 문서 상단의 **함수 바로가기**에서 생성자, 함수 또는 연산자를 선택하면 해당 사용 예로 이동합니다. 이어지는 **설계 의도**에서는 타입별로 버퍼와 객체의 소유권, 할당 시점, 실패 처리 방식 등 호출자가 알아야 할 동작을 설명합니다.

- [`FStringView`](FStringView.md) — 외부 버퍼 대여, 부분 뷰, 비교와 검색
- [`FString`](FString.md) — UTF-16 문자열 [생성](FString.md#문자열-만들기), [결합](FString.md#문자열-결합하기), [비교와 검색](FString.md#비교와-검색), [부분 문자열 읽기](FString.md#부분-문자열-읽기)
- [`FName`](FName.md) — 고정 용량 이름의 생성, 복사와 문자 변경
- [`TArray`](TArray.md) — 연속 저장소, 원소 추가·제거, 검색과 용량 관리
- [`TIndexedContainerIterator`](TIndexedContainerIterator.md) — 배열과 원형 큐의 인덱스 기반 순회
- [`TKrnlSharedPtr`](TKrnlSharedPtr.md) — 공유 소유권, MakeShared와 포인터 비교
- [`TKrnlWeakPtr`](TKrnlWeakPtr.md) — 약한 참조의 생성, 대입과 승격
- [`TUniquePtr`](TUniquePtr.md) — 단독 소유권, 삭제자와 MakeUnique
- [`TQueue`](TQueue.md) — 고정 용량 FIFO에 넣기와 꺼내기
- [`TSpscCircularQueue`](TSpscCircularQueue.md) — 원형 큐의 슬롯, 조건부 제거와 순회

## 관련 문서

[TArray와 TQueue 성능 벤치마크](ContainerBenchmark.md)에서 배열 확장 시 이동량, 큐의 원자 연산 변경 전후 처리 시간, 같은 조건으로 측정하는 방법을 확인할 수 있습니다.

언리얼 엔진에서 대응하는 개념을 살펴볼 때는 Epic의 [배열 컨테이너](https://dev.epicgames.com/documentation/unreal-engine/array-containers-in-unreal-engine?lang=ko), [스트링 처리](https://dev.epicgames.com/documentation/unreal-engine/string-handling-in-unreal-engine?lang=ko), [스마트 포인터](https://dev.epicgames.com/documentation/unreal-engine/smart-pointers-in-unreal-engine?lang=ko) 문서를 참고하세요. Argus에서 사용할 함수 이름과 실패 시 반환값은 각 클래스의 공개 헤더와 사용 예에서 확인할 수 있습니다.

예제의 중괄호, 들여쓰기, 변수 이름은 [Epic의 C++ 코딩 표준](https://dev.epicgames.com/documentation/en-us/unreal-engine/epic-cplusplus-coding-standard-for-unreal-engine)을 따릅니다.
