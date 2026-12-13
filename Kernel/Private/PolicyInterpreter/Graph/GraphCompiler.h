// DEPRECATED: Use Agent/Public/PGraph/GraphCompiler.h for new code.
#pragma once

#include "Kernel/Public/Misc/KernelTypes.h"
#include "Kernel/Public/Containers/KrnlArray.h"
#include "Kernel/Private/PolicyInterpreter/Graph.h"
#include "Kernel/Private/PolicyInterpreter/Graph/GraphExecutionContext.h"

namespace Argus::Graph
{
    enum class EPGraphCompileStatus : uint8
    {
        Success,
        InvalidGraph,
        AllocationFailed,
        LimitExceeded,
        NotImplemented,
    };

    enum class EPGraphOrderType : uint8
    {
        PreOrder,
        InOrder,
        PostOrder
    };

    class DEPRECATED("Use Agent/Public/PGraph/GraphCompiler.h for new code.") FPGraphCompiler
    {
    public:
        // Bounds also limit compilation work and temporary nonpaged allocations.
        static constexpr int32 MaxNodes = 8192;
        static constexpr int32 MaxConnections = 16384;
        static constexpr int32 MaxInputPins = 16384;

        /**
         * Validates the graph and returns every node ID in dependency order.
         * Input pins are visited in index order; a shared dependency appears once.
         * On failure, OutNodeIds is unchanged. A DAG order needs value slots and
         * is not necessarily a postfix stack program.
         */
        static EPGraphCompileStatus BuildExecutionOrder(
            const FPGraph& Graph, TNonPageArray<uint32>& OutNodeIds) noexcept;

        /**
         * Validates the source graph before bytecode generation. Bytecode,
         * constants, and execution context creation are not implemented yet.
         * Both output objects remain unchanged on failure.
         */
        static EPGraphCompileStatus Compile(
            const FPGraph& Graph,
            FPExecutableGraph& OutExecutableGraph,
            FPExecutableGraphContext& OutExecutableGraphContext) noexcept;

    private:
        using FNode = FPGraphNodeBase<EPoolType::NonPaged>;

        struct FCheckedGraph
        {
            uint32 RootId = 0;
            uint32 ParameterCount = 0;
            TNonPageArray<uint32> InputOffsets;
            TNonPageArray<uint32> Sources;
        };

        // Assumes FPGraph contains no cycles. Validates pins, connections,
        // required inputs, contiguous parameter indices, and one Boolean result.
        static EPGraphCompileStatus CheckGraph(
            const FPGraph& Graph, FCheckedGraph& OutChecked) noexcept;

        static FORCEINLINE const FNode* FindParent(const FPGraph& Graph, const FNode* Node) noexcept
        {
            if (Node == nullptr)
            {
                return nullptr;
            }

            if (Node->GetInputPinCount() != 1)
            {
                return nullptr;
            }

            FPGraphNodePin OutputPin{};
            const bool bValidOutputPin = Node->GetOutputPin(0, OutputPin);
            if (!bValidOutputPin)
            {
                return nullptr;
            }

            const uint64 ParentPin = Graph.FindInputPinId(OutputPin.PinId);
            if (ParentPin == INDEX_NONE)
            {
                return nullptr;
            }

            const uint32 ParentNode = static_cast<uint32>(ParentPin >> 32);
            return Graph.FindNode(ParentNode);
        }

        static FORCEINLINE const FNode* FindRoot(const FPGraph& Graph, bool& bOutIsParamNode) noexcept
        {
            const FNode* Root = nullptr;
            bool bHasRoot = false;
            bool bHasOutParamater = false;

            for (int32 Index = 0; Index < Graph.Nodes.Num(); ++Index)
            {
                const FNode* Node = Graph.Nodes[Index].Get();
                if (Node == nullptr)
                {
                    return nullptr;
                }

                FPGraphNodePin OutputPin{};
                const bool bIsPinConnected = Node->GetOutputPin(0, OutputPin);
                if (!bIsPinConnected)
                {
                    if (bHasRoot)
                    {
                        return nullptr;
                    }

                    Root = Node;
                    bHasRoot = true;
                    bHasOutParamater = Node->GetNodeType() == EPGNodeType::Parameter;
                }
            }

            bOutIsParamNode = bHasOutParamater;
            return Root;
        }

        // HasConsumer is indexed by NodeId - 1 and contains one entry per node.
        // A valid expression graph has exactly one unused output: the root.
        static bool FindRoot(const FPGraph& Graph, const TNonPageArray<uint8>& HasConsumer, uint32& OutRootId) noexcept;

        // Iterator receives each node and the graph; false means a null node.
        template <typename IteratorType>
        static FORCEINLINE bool ForEach(const FPGraph& Graph, IteratorType&& Iterator) noexcept
        {
            for (int32 Index = 0; Index < Graph.Nodes.Num(); ++Index)
            {
                const FNode* Node = Graph.Nodes[Index].Get();
                if (Node == nullptr)
                {
                    return false;
                }

                ::Invoke(Iterator, Node, Graph);
            }

            return true;
        }

        // Postorder visits each DAG node once. Parent is the first consumer
        // reached by the walk; the root has no parent.
        // IteratorType = [...](const FNode* Node, const FNode* Parent, const FPGraph& Graph) -> void { ...; }
        template <EPGraphOrderType OrderType, typename IteratorType>
        static FORCEINLINE bool ForEachOrder(const FPGraph& Graph, IteratorType&& Iterator) noexcept
        {
            if constexpr (OrderType != EPGraphOrderType::PostOrder)
            {
                return false;
            }
            else
            {
                FCheckedGraph Checked;
                if (CheckGraph(Graph, Checked) != EPGraphCompileStatus::Success)
                {
                    return false;
                }

                struct FFrame
                {
                    uint32 NodeIndex;
                    uint32 NextInput;
                    const FNode* Parent;
                };

                const int32 NodeCount = Graph.Nodes.Num();
                TNonPageArray<uint8> State;
                TNonPageArray<FFrame> Frames;
                if (State.Initialize(NodeCount) != EContainerStatus::Success ||
                    Frames.Initialize(NodeCount) != EContainerStatus::Success)
                {
                    return false;
                }
                for (int32 Index = 0; Index < NodeCount; ++Index)
                {
                    if (State.Push(0) == INDEX_NONE)
                    {
                        return false;
                    }
                }

                const uint32 RootIndex = Checked.RootId - 1;
                State[RootIndex] = 1;
                if (Frames.Push({ RootIndex, 0, nullptr }) == INDEX_NONE)
                {
                    return false;
                }

                int32 VisitedCount = 0;
                while (!Frames.IsEmpty())
                {
                    FFrame& Frame = Frames.Last();
                    const uint32 NodeIndex = Frame.NodeIndex;
                    const uint32 FirstInput = Checked.InputOffsets[NodeIndex];
                    const uint32 InputCount = Checked.InputOffsets[NodeIndex + 1] - FirstInput;
                    if (Frame.NextInput < InputCount)
                    {
                        const uint32 SourceId = Checked.Sources[FirstInput + Frame.NextInput++];
                        const uint32 SourceIndex = SourceId - 1;
                        if (State[SourceIndex] == 1)
                        {
                            return false;
                        }
                        if (State[SourceIndex] == 0)
                        {
                            State[SourceIndex] = 1;
                            if (Frames.Push({ SourceIndex, 0, Graph.Nodes[NodeIndex].Get() }) == INDEX_NONE)
                            {
                                return false;
                            }
                        }
                        continue;
                    }

                    State[NodeIndex] = 2;
                    ::Invoke(Iterator, Graph.Nodes[NodeIndex].Get(), Frame.Parent, Graph);
                    ++VisitedCount;
                    Frames.Pop(false);
                }

                return VisitedCount == NodeCount;
            }
        }
    };
}
