#pragma once

#include "Agent/Public/PGraph/GraphNode.h"

namespace Argus::Graph
{
    class FPGraphCompiler;

    struct FPGraphNodeConnection
    {
        uint64 From; // Source output pin ID
        uint64 To;   // Target input pin ID
    };

    class FPGraph
    {
        friend class FPGraphCompiler;

    public:
        FPGraph() noexcept = default;
        FPGraph(const FPGraph&) = delete;
        FPGraph& operator=(const FPGraph&) = delete;
        FPGraph(FPGraph&&) = delete;
        FPGraph& operator=(FPGraph&&) = delete;

        ~FPGraph() noexcept = default;

    public:
        NODISCARD FORCEINLINE bool IsCompiled() const noexcept { return bCompiled; }

        template <auto NodeFunction>
        NODISCARD FORCEINLINE bool CreateNodeFrom(uint32& OutNodeId, FPGraphNodeBase*& OutGraphNode) noexcept
        {
            return CreateNodeImpl<TFunctionNode<NodeFunction>>(OutNodeId, OutGraphNode);
        }

        template <EPGNodeOperatorType Op>
        NODISCARD FORCEINLINE bool CreateNodeOperator(uint32& OutNodeId, FPGraphNodeBase*& OutGraphNode) noexcept
        {
            return CreateNodeImpl<TOperatorNode<Op>>(OutNodeId, OutGraphNode);
        }

        template <typename T>
        NODISCARD FORCEINLINE bool CreateNodeLiteral(T Value, uint32& OutNodeId, FPGraphNodeBase*& OutGraphNode) noexcept
        {
            using FValue = typename TRemoveCVReference<T>::Type;
            return CreateNodeImpl<TLiteralNode<FValue>>(OutNodeId, OutGraphNode, std::move(Value));
        }

        // External inputs have one parameter node per zero-based index. The
        // compiler requires indices to be unique and contiguous from zero.
        template <typename T>
        NODISCARD FORCEINLINE bool CreateNodeParameter(uint32 ParameterIndex, uint32& OutNodeId,
            FPGraphNodeBase*& OutGraphNode) noexcept
        {
            using FValue = typename TRemoveCVReference<T>::Type;
            return CreateNodeImpl<TParameterNode<FValue>>(OutNodeId, OutGraphNode, ParameterIndex);
        }

        // Target-first argument order matches ConnectNodeFromLiteralBy.
        NODISCARD FORCEINLINE bool ConnectNodeFromNodeBy(
            uint32 GraphNodeId, uint32 GraphNodePinIndex,
            uint32 SourceGraphNodeId, uint32 SourceGraphNodePinIndex) noexcept
        {
            return ConnectBy(SourceGraphNodeId, SourceGraphNodePinIndex, GraphNodeId, GraphNodePinIndex);
        }

        NODISCARD FORCEINLINE bool ConnectNodeFromLiteralBy(uint32 GraphNodeId, uint32 GraphNodePinIndex, uint32 LiteralGraphNodeId) noexcept
        {
            const FPGraphNodeBase* LiteralNode = FindNode(LiteralGraphNodeId);
            if (LiteralNode == nullptr || LiteralNode->GetNodeType() != EPGNodeType::Literal)
            {
                return false;
            }

            return ConnectBy(LiteralGraphNodeId, 0, GraphNodeId, GraphNodePinIndex);
        }

        NODISCARD FORCEINLINE uint32 GetConnectionCount() const noexcept
        {
            return static_cast<uint32>(Connections.size());
        }

        NODISCARD FORCEINLINE bool GetConnection(uint32 Index, FPGraphNodeConnection& OutConnection) const noexcept
        {
            const bool bIsValid = Index < GetConnectionCount();
            if (bIsValid)
            {
                OutConnection = Connections[Index];
                return true;
            }

            return  false;
        }

    public:
        NODISCARD FORCEINLINE bool GetNode(uint32 NodeId, const FPGraphNodeBase*& OutNode) const noexcept
        {
            OutNode = FindNode(NodeId);
            return OutNode != nullptr;
        }

        NODISCARD FORCEINLINE bool GetNodeFrom(uint64 PinId, const FPGraphNodeBase*& OutNode) const noexcept
        {
            return GetNode(static_cast<uint32>(PinId >> 32), OutNode);
        }

        NODISCARD FORCEINLINE uint64 FindOutputPinId(uint64 InputPinId) const noexcept
        {
            for (size_t Index = 0; Index < Connections.size(); ++Index)
            {
                if (InputPinId == Connections[Index].To)
                {
                    return Connections[Index].From;
                }
            }

            return static_cast<uint64>(INDEX_NONE);
        }

        // Returns the first input pin connected to SourceOutputPinId, or INDEX_NONE.
        NODISCARD FORCEINLINE uint64 FindInputPinId(uint64 OutputPinId) const noexcept
        {
            for (size_t Index = 0; Index < Connections.size(); ++Index)
            {
                if (OutputPinId == Connections[Index].From)
                {
                    return Connections[Index].To;
                }
            }

            return static_cast<uint64>(INDEX_NONE);
        }

    private:
        NODISCARD FORCEINLINE const FPGraphNodeBase* FindNode(uint32 NodeId) const noexcept
        {
            for (size_t Index = 0; Index < Nodes.size(); ++Index)
            {
                const auto* Node = Nodes[Index].get();
                if (Node == nullptr)
                {
                    // Unexpected node.
                    return nullptr;
                }

                if (Node->GetNodeId() == NodeId)
                {
                    return Node;
                }
            }

            return nullptr;
        }

        // A new Source -> Target edge is cyclic when Target already reaches Source.
        NODISCARD FORCEINLINE bool HasPath(uint32 StartNodeId, uint32 EndNodeId, bool& OutHasPath) const noexcept
        try
        {
            OutHasPath = false;
            std::vector<uint32> Reachable;
            Reachable.push_back(StartNodeId);

            for (size_t Index = 0; Index < Reachable.size(); ++Index)
            {
                const uint32 CurrentNodeId = Reachable[Index];
                if (CurrentNodeId == EndNodeId)
                {
                    OutHasPath = true;
                    return true;
                }

                for (size_t EdgeIndex = 0; EdgeIndex < Connections.size(); ++EdgeIndex)
                {
                    const FPGraphNodeConnection& Edge = Connections[EdgeIndex];
                    if (static_cast<uint32>(Edge.From >> 32) != CurrentNodeId)
                    {
                        continue;
                    }

                    const uint32 NextNode = static_cast<uint32>(Edge.To >> 32);
                    bool bSeen = false;
                    for (size_t SeenIndex = 0; SeenIndex < Reachable.size(); ++SeenIndex)
                    {
                        if (Reachable[SeenIndex] == NextNode)
                        {
                            bSeen = true;
                            break;
                        }
                    }
                    if (!bSeen)
                    {
                        Reachable.push_back(NextNode);
                    }
                }
            }
            return true;
        }
        catch (const std::bad_alloc&)
        {
            return false;
        }

        template <typename NodeType, typename... ArgsType>
        NODISCARD bool CreateNodeImpl(uint32& OutNodeId, FPGraphNodeBase*& OutNode, ArgsType&&... Args) noexcept
        try
        {
            if (bCompiled || NextNodeId == 0)
            {
                return false;
            }

            auto Owner = std::make_unique<NodeType>(NextNodeId, std::forward<ArgsType>(Args)...);
            if (!TGraphNodeBuilder<NodeType>::Build(*Owner))
            {
                return false;
            }

            auto* NodeView = Owner.get();
            Nodes.push_back(std::move(Owner));

            OutNodeId = NextNodeId++;
            OutNode = NodeView;
            return true;
        }
        catch (const std::bad_alloc&)
        {
            return false;
        }

        NODISCARD FORCEINLINE bool ConnectBy(
            uint32 SourceNodeId, uint32 SourcePinIndex,
            uint32 TargetNodeId, uint32 TargetPinIndex) noexcept
        try
        {
            if (bCompiled || SourceNodeId == TargetNodeId)
            {
                return false;
            }

            const FPGraphNodeBase* Source = FindNode(SourceNodeId);
            const FPGraphNodeBase* Target = FindNode(TargetNodeId);
            FPGraphNodePin SourcePin{};
            FPGraphNodePin TargetPin{};
            if (Source == nullptr || Target == nullptr ||
                !Source->GetOutputPin(SourcePinIndex, SourcePin) ||
                !Target->GetInputPin(TargetPinIndex, TargetPin) ||
                SourcePin.PinType != TargetPin.PinType)
            {
                return false;
            }

            const uint64 SourcePinId = SourcePin.PinId;
            const uint64 TargetPinId = TargetPin.PinId;
            for (size_t Index = 0; Index < Connections.size(); ++Index)
            {
                if (Connections[Index].To == TargetPinId)
                {
                    return Connections[Index].From == SourcePinId;
                }
            }

            bool bCreatesCycle = false;
            if (!HasPath(TargetNodeId, SourceNodeId, bCreatesCycle) || bCreatesCycle)
            {
                return false;
            }

            Connections.push_back({ SourcePinId, TargetPinId });
            return true;
        }
        catch (const std::bad_alloc&)
        {
            return false;
        }


    private:
        std::vector<FPGraphNode> Nodes;
        std::vector<FPGraphNodeConnection> Connections;
        uint32 NextNodeId = 1;
        mutable bool bCompiled = false;
    };
}
