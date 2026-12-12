# Graph runtime design draft

설계 초안. [GUI_PLAN](../../ArgusGUI/docs/GUI_PLAN.md)의 규칙 실행 의미를 Argus에 적용하기 위한 제안이다. 아래 구현 단계는 아직 완료되지 않았다. GUI의 JSON v2는 편집 문서이며 Deploy SIM은 모의 활성화다. 실제 서비스 등록 형식과 결과 처리 방식은 별도로 확정한다.

## 설계 요약

- 규칙 하나가 그래프 하나를 소유한다. 실행선은 Entry부터 어느 노드가 언제 실행될지 결정하고, 데이터선은 그 시점에 필요한 값을 계산한다. 첫 버전은 반복을 허용하지 않는다.
- C++ 템플릿으로 노드의 타입과 핀 정의를 검증한다. 규칙 등록 시 선택한 노드를 슬롯 기반 바이트코드로 변환한다. 이벤트 처리 중에는 원본 노드를 순회하지 않는다.
- **`TLiteralNode<T>`는 타입만 지정한다.** 실제 값은 컴파일 전에는 그래프의 상수 테이블에, 컴파일 후에는 FPExecutableGraph의 상수 테이블에 둔다. 리터럴마다 별도의 T 객체를 할당하거나 변수 슬롯을 만들 필요가 없다.
- FPExecutableGraph는 불변이며 여러 실행이 공유한다. FPExecutableGraphContext는 규칙의 실행 한 번에만 귀속된다.

~~~text
편집 문서에서 추출한 규칙 또는 기존 postfix 규칙
    → FPGraph                 노드, 연결, 상수, 변수 정의
    → FPGraphCompiler         검증, 제어 흐름 구성, 슬롯 배치, 명령 생성 및 검증
    → FPExecutableGraph       명령, 피연산자, 상수, 슬롯 배치, 선택적 디버그 정보
    → FPGraphExecutor         이벤트 입력과 독립된 Context로 실행
~~~

## 현재 구현과 변경 지점

| 파일 | 현재 동작 | 변경 방향 |
|---|---|---|
| [Graph.h](../Kernel/Private/PolicyInterpreter/Graph.h) | CreateNodeImpl은 구체 타입의 크기와 정렬을 사용한다. ConnectBy는 입력당 출처 하나를 허용하며 데이터 출력의 복수 연결은 이미 가능하다. FindInputPinId는 첫 대상만 반환한다. | 노드 소유권을 유지하고 핀 종류별 연결 검증과 전체 대상 열거를 추가한다. |
| [GraphNode.h](../Kernel/Private/PolicyInterpreter/Graph/GraphNode.h) | DestroySelf로 구체 타입을 파괴한다. 활성 빌더는 일반 함수 반환값 하나를 출력 하나로 만들고 Literal은 `TUniquePtr<T>`를 소유한다. | 값 소유권을 분리하고 다중 출력과 제어 노드에 맞는 빌더를 제공한다. |
| [GraphNodeTypes.h](../Kernel/Private/PolicyInterpreter/Graph/GraphNodeTypes.h) | Literal, Function, Operator, Parameter와 데이터 타입을 정의한다. | 실행 핀 종류, 제어 노드, 변수 노드와 등록된 연산 식별자를 추가한다. |
| [GraphCompiler.cpp](../Kernel/Private/PolicyInterpreter/Graph/GraphCompiler.cpp) | CheckGraph는 출력 하나, 모든 입력 연결, 연속된 ParameterIndex, 단일 Bool 결과를 요구한다. Sources는 출처 노드만 저장한다. Compile은 순서 검증 후 NotImplemented를 반환한다. | 출력 핀까지 보존하고 실행 지점별로 필요한 계산을 생성한다. |
| [GraphExecutionContext.h](../Kernel/Private/PolicyInterpreter/Graph/GraphExecutionContext.h) | FPGraph에 대한 비소유 포인터만 있다. | FPExecutableGraph의 레이아웃에 따라 실행별 저장 공간을 준비한다. |

## 1. 템플릿과 값의 소유권

### 빌드 시점과 등록 시점

`TLiteralNode<T>`, `TParameterNode<T>`, `TFunctionNode<Fn>`, `TOperatorNode<Op>`와 TGraphNodeBuilder의 특수화 방식을 유지한다. 템플릿 인자는 커널 빌드 시 확정한다. 등록 시에는 허용된 타입과 함수 목록에서 이미 인스턴스화된 팩터리를 선택한다. 값, 변수 ID, 콜백 필드 ID, 연결과 분기 대상은 런타임 데이터다.

| 노드 | 타입과 핀 정의 | 컴파일 결과 |
|---|---|---|
| `TLiteralNode<T>` | 입력 없음, T 출력 하나 | 상수 인덱스 |
| `TParameterNode<T>` | 입력 없음, T 출력 하나 | 읽기 전용 이벤트 슬롯 |
| `TFunctionNode<Fn>` | 인수는 TFunctionTraits, 결과는 출력 traits로 결정 | 등록된 함수 ID와 입출력 슬롯 목록 |
| `TOperatorNode<Op>` | 연산별 고정 시그니처 | 타입이 검증된 연산 명령 |
| `TGetVariableNode<T>`, `TSetVariableNode<T>` | T는 값 타입, VariableId는 그래프 내 참조 | 변수 슬롯 읽기 또는 쓰기 |
| Entry, Branch, Return | 전용 빌더가 실행 핀과 데이터 핀을 구성한다. Entry는 콜백 정의를 사용한다. | 진입 위치, 조건 이동, 종료 명령 |

FPGraphNodeBase로 접근하면 구체적인 Fn과 Op를 정적 타입에서 복원할 수 없다. 생성 시 등록된 정의 ID를 보존하고 컴파일러가 해당 정의의 스키마와 명령 생성 함수를 조회한다. 함수 호출 어댑터는 빌드 시 생성하며 입력 슬롯을 타입에 맞게 읽고 지정된 출력 슬롯에 결과를 쓴다. 외부 문서에서 함수 주소를 받지 않는다.

일반 함수는 기본적으로 반환값 하나를 출력 하나로 매핑한다. 여러 결과가 필요하면 반환 구조체의 필드별 키, 타입, 추출 방법을 출력 traits에 명시한다. 빌더와 호출 어댑터가 같은 정의를 사용한다. 출력이 없는 Return은 전용 빌더로 처리한다. 인스턴스마다 C++ 함수 시그니처를 바꾸는 기능은 첫 버전에서 제외한다.

### 리터럴 값의 수명

`TLiteralNode<T>`에는 기반 클래스의 노드 정보와 핀 외에 값 관련 멤버가 없다. T는 출력 타입 결정에만 사용한다. 예를 들어 `TLiteralNode<int32>` 두 개가 7과 42를 표현하려면 노드별 값의 출처가 필요하다. 다음과 같이 FPGraph가 매핑을 소유한다.

~~~text
Node 11  TLiteralNode<int32>  → LiteralBindings[11] → Constants[0] = int32(7)
Node 12  TLiteralNode<int32>  → LiteralBindings[12] → Constants[1] = int32(42)
~~~

1. CreateNodeLiteral(T Value, ...) 호출 방식은 유지한다. 그래프가 타입과 값을 상수 테이블에 넣고 NodeId와 ConstantIndex를 연결한다. 노드 생성자에는 NodeId만 전달한다. 생성 도중 실패하면 상수, 바인딩, 노드와 다음 ID를 이전 상태로 복구한다.
2. Literal 전용 ConstructorType, 값용 `TUniquePtr<T>`, HasValue(), GetValue()를 제거한다. 빌더는 핀만 구성한다. 값의 존재와 타입은 컴파일러가 그래프의 바인딩에서 검사한다. 노드 자체를 소유하는 FPGraphNode와 DestroySelf 경로는 유지한다.
3. 컴파일러는 참조된 상수를 FPExecutableGraph 소유 저장소에 복사하고 인덱스를 다시 매핑한다. 문자열은 내용까지 소유하며 원본 그래프나 편집 문서의 주소를 보관하지 않는다. 컴파일 실패 시 원본 값은 재시도에 사용할 수 있어야 한다.
4. 실행기는 상수 인덱스로 값을 읽는다. 필요한 경우 LoadConstant로 임시 슬롯에 적재한다. 입력 기본값과 변수 초기값도 같은 불변 상수 테이블을 사용할 수 있다. Set은 실행별 변수 슬롯만 수정한다.

## 2. 핀과 연결

PinKind는 Execution과 Data로 구분한다. 데이터 타입과 기본값은 Data에만 적용한다. 실행 핀에는 값 슬롯을 배정하지 않는다.

| 종류 | 입력 한 핀의 출처 수 | 출력 한 핀의 대상 수 |
|---|---:|---:|
| Execution | 0~N | 0~1 |
| Data | 0~1 | 0~N |

- 핀 개수는 노드 정의에 따라 각 방향으로 0~N개다. 연결 가능한 수와 실행 가능한 그래프의 필수 연결 조건은 별도로 검사한다.
- 저장 문서의 안정적인 노드 ID와 PinKey를 내부 NodeId 및 방향별 PinIndex로 매핑한다. 현재 CreateGraphPinId의 입력 개수 기반 출력 오프셋은 문서 식별자로 사용하지 않는다. 핀 순서 변경은 연결 대상을 바꾸지 않는다. 사라진 핀이나 타입 변경은 오류로 보고한다.
- 핀 배열은 조밀하게 유지한다. 각 입력은 미지정, 연결된 (NodeId, OutputPinIndex), 기본값 상수 중 하나로 해석한다. 입력 0과 2만 연결되면 1은 허용된 기본값을 사용한다. 필수 입력에 값이 없으면 오류다. 연결 중에도 기존 기본값을 보존한다.
- 방향, 종류, 데이터 타입, 중복, 자기 연결 및 순환을 검사한다. 연결 교체는 후보 그래프 검증에 성공한 뒤 반영한다. 가져온 그래프도 같은 기준을 적용한다.
- 콜백 정의가 제공하는 필드 키와 타입을 검증한다. 필드 2와 7만 사용하면 필요한 두 필드를 내부 슬롯 0과 1로 매핑할 수 있다. 동일 필드를 Entry와 Parameter에서 읽어도 같은 입력을 참조한다.

## 3. 규칙 실행과 변수

규칙 그래프는 콜백에 맞는 Entry 하나에서 시작한다. Branch는 Bool 조건으로 True와 False 중 하나를 선택한다. 여러 실행선이 합쳐지는 입력은 실제 도달한 경로에서 한 번 실행한다. 첫 버전에서는 모든 도달 가능한 실행 경로가 명시적인 Return으로 끝나도록 한다. 연결되지 않은 필수 분기와 도달할 수 없는 실행 노드는 오류로 처리한다.

| 노드 | 입력 | 출력 | 의미 |
|---|---|---|---|
| Entry | 없음 | Execute, 콜백 필드들 | 이벤트의 읽기 전용 입력 제공 |
| Branch | Execute, Condition | True, False | 선택한 실행선만 진행 |
| GetVariable | 없음 | Value | 사용 시점의 현재 값 |
| SetVariable | Execute, Value | Then, Value | 입력 평가 후 기록하고 기록 당시의 값도 제공 |
| Return | Execute | 없음 | 이 규칙의 결과로 종료 |

- 변수 정의는 규칙별 VariableId, 이름, 타입, 초기값으로 구성한다. 이름은 앞뒤 공백을 제거한 뒤 빈 이름과 중복을 거부한다. 이름 변경은 참조에 영향을 주지 않는다. Boolean, Integer, String의 기본값은 각각 false, 0, 빈 문자열이다.
- 변수 ID는 현재 그래프에서만 해석한다. 중복 ID, 없는 변수, 다른 규칙 참조, 타입 불일치, 실행선 없는 Set은 오류다. 미사용 변수는 경고한다.
- 실행 노드가 입력을 요구할 때 데이터 의존성을 평가한다. 첫 버전은 같은 실행 지점에서만 순수 계산을 공유한다. 다음 실행 지점으로 넘어가면 Get과 그 값에 의존하는 식을 다시 평가한다. And, Or, Not은 기존 규칙과 동일하게 모든 피연산자를 평가한다.
- Set은 실행선이 도달한 경우에만 쓴다. Set.Value는 기록 당시의 값을 별도 출력 슬롯에 보존한다. 이후 다른 Set이 같은 변수를 변경해도 이전 출력은 유지된다.
- **분기 합류 시 제안**. 특정 Set.Value를 사용하는 모든 경로가 해당 Set을 먼저 거쳐야 한다. 중간에 순수 계산 노드가 있어도 최종 사용 지점에서 검사한다. 한쪽 분기에서만 Set이 실행되었다면 합류 후 Get은 허용하고 해당 Set.Value의 직접 사용은 거부한다.

## 4. 컴파일과 바이트코드

1. 노드 정의, 콜백, 핀, 값, 변수, 연결과 자원 한도를 검증한다. 연결되지 않은 컴포넌트도 순환 검사에 포함한다.
2. Entry에서 실행 흐름을 구성하고 분기, 합류, 종료와 도달 가능성을 검증한다. 각 지점에 도달하는 모든 선행 경로에서 정의된 출력의 교집합으로 Set.Value 사용 가능 여부를 판단한다.
3. 각 실행 지점에서 필요한 데이터 의존성을 정렬한다. 기존 BuildExecutionOrder의 의존성 순회는 이 범위에 한해 재사용한다. Set.Value를 읽을 때는 기존 슬롯을 참조하며 Set을 재실행하지 않는다.
4. 상수와 입력을 매핑하고 변수, 임시 값, 보존할 출력의 타입, 크기, 정렬과 오프셋을 계산한다. 같은 노드의 같은 타입 출력도 핀별로 구분한다.
5. 실행 블록별 명령을 생성하고 분기 대상을 확정한다. 함수 호출은 등록된 함수 ID와 입력 및 출력 슬롯 목록을 담은 피연산자 테이블을 참조한다.
6. 명령, 슬롯 타입과 범위, 초기화 전 읽기, 분기 대상, 모든 경로의 종료, 실행량과 저장 공간 한도를 검증한다. 성공한 결과만 교체한다. 실패하면 기존 출력 객체와 활성 규칙을 유지한다.

예를 들어 이미지 이름이 일치하는 경로에서만 IsMatch를 true로 기록하는 규칙은 다음 명령으로 표현할 수 있다. 명령 표기는 설명용이며 바이너리 형식은 미정이다.

~~~text
00  LoadParameter  R0, P0
01  LoadConstant   R1, C0
02  Call           EqualString, Inputs[R0,R1], Outputs[R2]
03  JumpIfFalse    R2, 07
04  LoadConstant   R3, C1
05  StoreVariable  V0, R3
06  Return         AuditAndContinue
07  Return         Continue
~~~

P0는 이벤트의 이미지 이름, C0는 비교 문자열, C1은 true, V0는 초기값이 false인 변수다. 이 예에서는 Set.Value 소비자가 없어 출력 복사를 생략했다. 일반적인 명령 집합에는 LoadVariable, Move, Jump와 논리 연산도 포함한다.

## 5. 실행 수명과 정책 경계

- FPExecutableGraph는 명령, 상수, 피연산자, 등록 함수 참조, 슬롯 배치와 필요한 Context 크기를 소유한다. 원본 FPGraph를 해제한 뒤에도 실행할 수 있어야 한다.
- FPExecutableGraphContext는 실행본을 비소유로 참조하며 이벤트 입력, 변수, 임시 슬롯, 명령 위치, 결과와 오류 상태를 관리한다. 실행마다 기본값과 유효 상태를 초기화한다. 미평가와 false, 0, 빈 문자열을 구분한다.
- 동시 실행은 Context를 각각 사용한다. 순차 재사용 시 이전 이벤트 참조를 해제한다. 문자열의 소유권, 최대 길이, 저장 공간 및 FPageString 사용 가능 여부는 콜백별 IRQL에 맞춰 검증한다. 콜백에서 컴파일하거나 실행 계획을 할당하지 않는다.
- 규칙 집합은 콜백별 순서를 소유한다. SIM은 선택된 규칙을 문서 순서로 독립 실행한다. Return은 현재 규칙만 종료한다. 전체 후보를 검증한 뒤 한 번에 활성화하고 기존 실행이 끝날 때까지 이전 리비전을 보존한다.
- [RegisterRuleProtocol.h](../Core/Public/DeviceControl/Protocols/RegisterRuleProtocol.h)의 기존 postfix 형식은 요청 64 KiB, predicate 4,096개, 토큰 8,192개로 제한된다. 기존 Bool 식은 호환 경로에서 하나의 조건으로 변환하고 결과의 기존 의미를 유지한다. 분기와 변수 전송에는 별도 버전의 명세가 필요하다. 내부 바이트코드나 C++ 객체를 그대로 전송하지 않는다.
- 현재 컴파일러 한도는 노드 8,192개, 연결 16,384개, 입력 핀 16,384개다. GUI 시안의 규칙당 노드 200개와 연결 600개는 별도 편집 한도다. 출력 핀, 변수, 상수 바이트, 명령 및 피연산자 수, Context 크기, 최악 경로 실행량에도 상한을 두고 크기 계산의 오버플로를 검사한다.
- 진단은 오류 코드와 콜백, 규칙, 노드, 핀, 변수의 내부 식별자를 제공한다. 선택적 DebugMap은 명령 위치를 노드와 핀에 대응시킨다. 실행 추적에는 실행 순서, 선택한 분기, 핀별 평가값과 변수 변경 전후를 남긴다. GUI는 표시명을 사용하고 실행값을 편집 문서에 저장하지 않는다.

## 6. 단계별 구현 계획

각 단계의 완료 기준을 다음 단계의 회귀 테스트로 유지한다. 파일명은 현재 PolicyInterpreter 기준이며 새 파일명은 제안이다.

| 단계 | 구현 범위 | 완료 기준 |
|---|---|---|
| 1. 리터럴 분리 | Graph.h, GraphNode.h에 그래프 소유 상수와 노드별 바인딩을 도입한다. Literal 값용 포인터와 생성자 정책을 제거한다. | 같은 타입의 7과 42가 서로 다른 값으로 조회된다. 문자열 원본 해제 후 값이 유지된다. 할당 실패 시 부분 생성과 이중 해제가 없다. |
| 2. 핀과 스키마 | GraphNodeTypes.h, GraphNode.h, Graph.h에 PinKind, 고정 키, 기본값, 복수 대상 열거, 출력 traits와 정의 ID를 추가한다. | 입력 1만 비워 기본값을 적용한다. 필수 입력 누락은 거부한다. 같은 타입 출력 두 개의 순서를 바꿔도 연결이 유지된다. 한 대상 삭제 후 다른 연결이 남는다. |
| 3. 제어 노드와 변수 | Entry, Branch, Return, Get, Set 빌더와 콜백 필드 및 변수 정의를 추가한다. | 출력 0개인 Return과 Then 및 Value가 있는 Set을 생성한다. 비연속 필드 사용은 허용하고 다른 규칙 변수와 타입 불일치는 거부한다. |
| 4. 검증과 실행 흐름 | GraphCompiler의 단일 Root 검사를 규칙용 검증과 기존 식 호환 경로로 분리한다. 진단 위치를 수집한다. | 실행 및 데이터 순환, 누락된 분기, 도달 불가 Set, 합류 후 미정의 출력 사용을 거부한다. 같은 합류점의 Get은 허용한다. |
| 5. 바이트코드 생성 | GraphBytecode.h, GraphExecutable.h, GraphCompiler에 슬롯 배치, 등록 함수 어댑터, 명령 생성과 검증을 구현한다. | 예제의 두 분기 대상과 다중 출력 슬롯이 정확하다. 범위 초과와 할당 실패 시 기존 실행본이 보존된다. 원본 노드 주소가 남지 않는다. |
| 6. Context와 실행기 | GraphExecutionContext.h, GraphExecutor에 생성, 초기화, 실행, 해제를 구현한다. | 원본 그래프 해제 후 실행된다. 같은 Get이 Set 전후에 false와 true를 읽고 다음 실행은 false로 시작한다. 건너뛴 Set은 값을 바꾸지 않는다. 동시 실행 간 값이 섞이지 않는다. |
| 7. 규칙 집합과 호환성 | 기존 postfix 변환, 콜백별 순서, 후보 일괄 교체와 이전 실행본 수명 관리를 구현한다. | 기존 Bool 식 결과가 일치한다. 한 규칙의 종료가 다음 SIM 규칙을 막지 않는다. 후보 하나가 실패하면 이전 리비전이 유지된다. |
| 8. GUI 대조와 통합 검증 | 진단 및 DebugMap과 공통 테스트 입력을 연결한다. 자원 한도와 콜백별 실행 조건을 검증한다. | GUI 샘플의 DemoTool.exe는 Audit, Other.exe는 Continue로 종료된다. 같은 이름의 노드와 여러 출력의 추적이 구별된다. 한도 경계와 초과 사례를 검증한다. |

## 7. 실제 연동 전 확정할 항목

- 콜백별 필드 키와 타입, GUI Integer의 폭과 부호, 문자열 표현과 최대 길이
- 규칙 순서와 제어 흐름, 변수 정의를 전달할 프로토콜 버전 및 기존 결과와의 매핑
- 실제 콜백에서 규칙별 결과를 합치는 방식과 실행 실패 또는 Context 부족 시 처리
- 명령 수와 메모리 등 추가 자원 한도, 진단과 추적 정보의 수집 범위
