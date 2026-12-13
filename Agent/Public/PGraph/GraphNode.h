#pragma once
#include "Core/Public/Memory/Memory.h"
#include "Core/Public/Templates/TypeTraits.h"
#include "Core/Public/Templates/IsTriviallyRelocatable.h"
#include "Kernel/Public/Containers/KrnlArray.h"
#include "Kernel/Public/Containers/KrnlSmartPointer.h"
#include "Agent/Public/PGraph/GraphNodeFunction.h"

namespace Argus::Graph
{
    struct FPGraphNodePin
    {
        uint64 PinId = 0;
        EPGNodePinDirection Direction = EPGNodePinDirection::DirectionInput;
        EPGNodePinType PinType = EPGNodePinType::Bool;
        bool bEnableDefaultValue = false;
    };

    NODISCARD FORCEINLINE constexpr uint64 CreateGraphPinId(uint32 NodeId, uint32 PinIndex) noexcept
    {
        return (static_cast<uint64>(NodeId) << 32) | PinIndex;
    }

    template <typename NodeType>
    struct TGraphNodeBuilder;

    template <EPoolType InPoolType>
    class FPGraphNodeBase
    {
        template <typename NodeType> 
        friend struct TGraphNodeBuilder;

    public:
        static constexpr EPoolType PoolType = InPoolType;

        FPGraphNodeBase(const FPGraphNodeBase&) = delete;
        FPGraphNodeBase& operator=(const FPGraphNodeBase&) = delete;

        // The graph owns nodes through a pointer-sized, stateless deleter.
        virtual void DestroySelf() noexcept = 0;

        NODISCARD FORCEINLINE uint32 GetNodeId() const noexcept 
        { 
            return NodeId; 
        }

        NODISCARD FORCEINLINE EPGNodeType GetNodeType() const noexcept 
        { 
            return NodeType; 
        }

        NODISCARD FORCEINLINE uint32 GetInputPinCount() const noexcept 
        { 
            return static_cast<uint32>(InputPins.Num()); 
        }

        NODISCARD FORCEINLINE uint32 GetOutputPinCount() const noexcept 
        { 
            return static_cast<uint32>(OutputPins.Num()); 
        }

        NODISCARD FORCEINLINE bool GetInputPin(uint32 Index, FPGraphNodePin& OutPin) const noexcept
        {
            if (Index >= GetInputPinCount())
            {
                return false;
            }

            OutPin = InputPins[Index];
            return true;
        }

        NODISCARD FORCEINLINE bool GetOutputPin(uint32 Index, FPGraphNodePin& OutPin) const noexcept
        {
            if (Index >= GetOutputPinCount())
            {
                return false;
            }

            OutPin = OutputPins[Index];
            return true;
        }

    protected:
        ~FPGraphNodeBase() noexcept = default;

        FORCEINLINE explicit FPGraphNodeBase(uint32 InNodeId, EPGNodeType InNodeType) noexcept
            : NodeId(InNodeId)
            , NodeType(InNodeType) 
        {}

    private:
        uint32 NodeId;
        EPGNodeType NodeType;
        TArray<PoolType, FPGraphNodePin> InputPins;
        TArray<PoolType, FPGraphNodePin> OutputPins;
    };

    template <typename T>
    struct TDefaultLiteralConstructor
    {
        template <typename... ArgsType>
        FORCEINLINE T operator()(ArgsType&&... Args) const noexcept
        {
            return T{ Forward<ArgsType>(Args)... };
        }
    };

    template <typename T, EPoolType InPoolType = EPoolType::NonPaged, typename ConstructorType = TDefaultLiteralConstructor<T>>
    class TLiteralNode final : 
        public FPGraphNodeBase<InPoolType>
    {
        using FValueType = T;
        using FBase = FPGraphNodeBase<InPoolType>;

    public:
        template <typename... ArgsType>
        FORCEINLINE explicit TLiteralNode(uint32 InNodeId) noexcept
            : FBase(InNodeId, EPGNodeType::Literal)
        {
        }
    };

    template <EPGNodeOperatorType Op> struct TOperatorNodeTraits;
    template <> struct TOperatorNodeTraits<EPGNodeOperatorType::And> : TFunctionTraits<decltype(&And)> { static constexpr auto Function = &And; };
    template <> struct TOperatorNodeTraits<EPGNodeOperatorType::Or > : TFunctionTraits<decltype(&Or) > { static constexpr auto Function = &Or; };
    template <> struct TOperatorNodeTraits<EPGNodeOperatorType::Not> : TFunctionTraits<decltype(&Not)> { static constexpr auto Function = &Not; };

    template <EPGNodeOperatorType Op, EPoolType InPoolType = EPoolType::NonPaged>
    class TOperatorNode final : 
        public FPGraphNodeBase<InPoolType>
    {
        using FBase = FPGraphNodeBase<InPoolType>;

    public:
        using FTraits = TOperatorNodeTraits<Op>;
        static constexpr EPGNodeOperatorType Operator = Op;

        FORCEINLINE explicit TOperatorNode(uint32 InNodeId) noexcept
            : FBase(InNodeId, EPGNodeType::Operator) 
        {}

        void DestroySelf() noexcept override
        {
            TOperatorNode* Self = this;
            DestructItem(Self);
            FKrnlMemory::Free(Self);
        }
    };

    template <typename NodeType>
    struct TGraphNodeBuilder
    {
        using FTraits = typename NodeType::FTraits;
        using FReturnType = typename FTraits::ReturnType;
        static_assert(!TIsSame<FReturnType, void>::Value, "A graph node function must return a value");

        template <size_t Index>
        static bool AddInputPin(NodeType& Node) noexcept
        {
            using FArgument = typename TRemoveCVReference<typename FTraits::template ArgumentType<Index>>::Type;
            const FPGraphNodePin Pin{ CreateGraphPinId(Node.GetNodeId(), static_cast<uint32>(Index)),
                EPGNodePinDirection::DirectionInput, TPGNodePinTypeTraits<FArgument>::NodeType, false };
            return Node.InputPins.Push(Pin) != INDEX_NONE;
        }

        template <size_t... Indices>
        static bool AddInputPins(NodeType& Node, TIndexSequence<Indices...>) noexcept
        {
            return (TGraphNodeBuilder<NodeType>::AddInputPin<Indices>(Node) && ...);
        }

        static bool Build(NodeType& Node) noexcept
        {
            if (Node.GetInputPinCount() != 0 || Node.GetOutputPinCount() != 0 ||
                !AddInputPins(Node, TMakeIndexSequence<FTraits::ArgumentCount>{}))
            {
                return false;
            }

            using FOutput = typename TRemoveCVReference<FReturnType>::Type;
            const FPGraphNodePin Pin{ CreateGraphPinId(Node.GetNodeId(), static_cast<uint32>(FTraits::ArgumentCount)),
                EPGNodePinDirection::DirectionOutput, TPGNodePinTypeTraits<FOutput>::NodeType, false };
            return Node.OutputPins.Push(Pin) != INDEX_NONE;
        }
    };

    template <typename T, EPoolType InPoolType, typename ConstructorType>
    struct TGraphNodeBuilder<TLiteralNode<T, InPoolType, ConstructorType>>
    {
        using FNode = TLiteralNode<T, InPoolType, ConstructorType>;

        static bool Build(FNode& Node) noexcept
        {
            if (!Node.HasValue() || Node.GetInputPinCount() != 0 || Node.GetOutputPinCount() != 0)
            {
                return false;
            }

            const FPGraphNodePin Pin{ CreateGraphPinId(Node.GetNodeId(), 0),
                EPGNodePinDirection::DirectionOutput, TPGNodePinTypeTraits<T>::NodeType, false };
            return Node.OutputPins.Push(Pin) != INDEX_NONE;
        }
    };

    struct FGraphNodeDeleter
    {
        using FBase = FPGraphNodeBase<EPoolType::NonPaged>;

        FORCEINLINE void operator()(FBase* Node) const noexcept
        {
            if (Node != nullptr)
            {
                Node->DestroySelf();
            }
        }
    };

    using FPGraphNode = TUniquePtr<FPGraphNodeBase<EPoolType::NonPaged>,
        EPoolType::NonPaged, ESPMode::ThreadSafe, FGraphNodeDeleter>;

    static_assert(TIsEmpty<FGraphNodeDeleter>::Value);
    static_assert(sizeof(FPGraphNode) == sizeof(void*));
}
