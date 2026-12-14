#pragma once

#include "Agent/Public/Misc/Defines.h"
#include "Agent/Public/PGraph/GraphNodeFunction.h"

namespace Argus::Graph
{
    struct FPGraphNodePin
    {
    private:
        FPGraphNodeBase* Owner;

    public:
        GUID PinGuid;
        EPGNodePinDirection Direction = EPGNodePinDirection::DirectionUnset;
        EPGNodePinType PinType = EPGNodePinType::Bool;
        bool bEnableDefaultValue = false;

    protected:
        FPGraphNodePin(FPGraphNodeBase* InOwner, const GUID& InPinGuid)
            : Owner(InOwner)
            , PinGuid(InPinGuid)
            , Direction(EPGNodePinDirection::DirectionUnset)
            , PinType(EPGNodePinType::Unknown)
            , bEnableDefaultValue(false)
        {
        }
    };

    template <typename T>
    struct FPGraphNodeValuePin :
        public FPGraphNodePin
    {
    public:
        FORCEINLINE FPGraphNodeValuePin(FPGraphNodeBase* InOwner, const GUID& InPinGuid)
            : FPGraphNodePin(InOwner, InPinGuid)
        {
        }
    };

    NODISCARD FORCEINLINE constexpr uint64 CreateGraphPinId(uint32 NodeId, uint32 PinIndex) noexcept
    {
        return (static_cast<uint64>(NodeId) << 32) | PinIndex;
    }

    template <typename NodeType>
    struct TGraphNodeBuilder;

    class FPGraphNodeBase
    {
        template <typename NodeType> 
        friend struct TGraphNodeBuilder;

    public:
        FPGraphNodeBase(const FPGraphNodeBase&) = delete;
        FPGraphNodeBase& operator=(const FPGraphNodeBase&) = delete;

        virtual ~FPGraphNodeBase() noexcept = default;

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
            return static_cast<uint32>(InputPins.size());
        }

        NODISCARD FORCEINLINE uint32 GetOutputPinCount() const noexcept 
        { 
            return static_cast<uint32>(OutputPins.size());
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
        FORCEINLINE explicit FPGraphNodeBase(uint32 InNodeId, EPGNodeType InNodeType) noexcept
            : NodeId(InNodeId)
            , NodeType(InNodeType) 
        {}

    private:
        uint32 NodeId;
        EPGNodeType NodeType;
        std::vector<FPGraphNodePin> InputPins;
        std::vector<FPGraphNodePin> OutputPins;
    };

    template <typename T>
    class TLiteralNode final : public FPGraphNodeBase
    {
    public:
        using FTraits = TFunctionTraits<T(*)()>;

        TLiteralNode(uint32 InNodeId, T InValue)
            : FPGraphNodeBase(InNodeId, EPGNodeType::Literal)
            , Value(std::move(InValue))
        {}

        const T& GetValue() const noexcept { return Value; }

    private:
        T Value;
    };

    class FPGraphParameterNodeBase : public FPGraphNodeBase
    {
    public:
        uint32 GetParameterIndex() const noexcept { return ParameterIndex; }

    protected:
        FPGraphParameterNodeBase(uint32 InNodeId, uint32 InIndex) noexcept
            : FPGraphNodeBase(InNodeId, EPGNodeType::Parameter)
            , ParameterIndex(InIndex)
        {}

    private:
        uint32 ParameterIndex;
    };

    template <typename T>
    class TParameterNode final : public FPGraphParameterNodeBase
    {
    public:
        using FTraits = TFunctionTraits<T(*)()>;

        TParameterNode(uint32 InNodeId, uint32 InIndex) noexcept
            : FPGraphParameterNodeBase(InNodeId, InIndex)
        {}
    };

    template <auto NodeFunction>
    class TFunctionNode final : public FPGraphNodeBase
    {
    public:
        using FTraits = TFunctionTraits<decltype(NodeFunction)>;
        static constexpr auto Function = NodeFunction;

        explicit TFunctionNode(uint32 InNodeId) noexcept
            : FPGraphNodeBase(InNodeId, EPGNodeType::Function)
        {}
    };

    template <EPGNodeOperatorType Op> struct TOperatorNodeTraits;
    template <> struct TOperatorNodeTraits<EPGNodeOperatorType::And> : TFunctionTraits<decltype(&And)> { static constexpr auto Function = &And; };
    template <> struct TOperatorNodeTraits<EPGNodeOperatorType::Or > : TFunctionTraits<decltype(&Or) > { static constexpr auto Function = &Or; };
    template <> struct TOperatorNodeTraits<EPGNodeOperatorType::Not> : TFunctionTraits<decltype(&Not)> { static constexpr auto Function = &Not; };

    template <EPGNodeOperatorType Op>
    class TOperatorNode final : 
        public FPGraphNodeBase
    {
        using FBase = FPGraphNodeBase;

    public:
        using FTraits = TOperatorNodeTraits<Op>;
        static constexpr EPGNodeOperatorType Operator = Op;

        FORCEINLINE explicit TOperatorNode(uint32 InNodeId) noexcept
            : FBase(InNodeId, EPGNodeType::Operator) 
        {}
    };

    template <typename NodeType>
    struct TGraphNodeBuilder
    {
        using FTraits = typename NodeType::FTraits;
        using FReturnType = typename FTraits::ReturnType;
        static_assert(!TIsSame<FReturnType, void>::Value, "A graph node function must return a value");

        template <size_t Index>
        static void AddInputPin(NodeType& Node)
        {
            using FArgument = typename TRemoveCVReference<typename FTraits::template ArgumentType<Index>>::Type;
            const FPGraphNodePin Pin{ CreateGraphPinId(Node.GetNodeId(), static_cast<uint32>(Index)),
                EPGNodePinDirection::DirectionInput, TPGNodePinTypeTraits<FArgument>::NodeType, false };
            Node.InputPins.push_back(Pin);
        }

        template <size_t... Indices>
        static void AddInputPins(NodeType& Node, TIndexSequence<Indices...>)
        {
            (AddInputPin<Indices>(Node), ...);
        }

        static bool Build(NodeType& Node)
        {
            if (Node.GetInputPinCount() != 0 || Node.GetOutputPinCount() != 0)
            {
                return false;
            }

            Node.InputPins.reserve(FTraits::ArgumentCount);
            AddInputPins(Node, TMakeIndexSequence<FTraits::ArgumentCount>{});

            using FOutput = typename TRemoveCVReference<FReturnType>::Type;
            const FPGraphNodePin Pin{ CreateGraphPinId(Node.GetNodeId(), static_cast<uint32>(FTraits::ArgumentCount)),
                EPGNodePinDirection::DirectionOutput, TPGNodePinTypeTraits<FOutput>::NodeType, false };
            Node.OutputPins.push_back(Pin);
            return true;
        }
    };

    using FPGraphNode = std::unique_ptr<FPGraphNodeBase>;
}
