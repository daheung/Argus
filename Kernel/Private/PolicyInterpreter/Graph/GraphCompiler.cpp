// DEPRECATED: Use Agent/Public/PGraph/GraphCompiler.cpp for new code.
#include "GraphCompiler.h"

namespace Argus::Graph
{
    namespace
    {
        using FNode = FPGraphNodeBase<EPoolType::NonPaged>;

        struct FVisitFrame
        {
            uint32 NodeIndex;
            uint32 NextInput;
        };

        enum class EVisitState : uint8
        {
            Unseen,
            Visiting,
            Complete,
        };

        EPGraphCompileStatus AllocateStatus(EContainerStatus Status) noexcept
        {
            return Status == EContainerStatus::SizeOverflow
                ? EPGraphCompileStatus::LimitExceeded : EPGraphCompileStatus::AllocationFailed;
        }
    }

    bool FPGraphCompiler::FindRoot(const FPGraph& Graph, const TNonPageArray<uint8>& HasConsumer, uint32& OutRootId) noexcept
    {
        OutRootId = 0;
        if (Graph.Nodes.Num() == 0 || HasConsumer.Num() != Graph.Nodes.Num())
        {
            return false;
        }

        bool bInvalid = false;
        const bool bAllNodesPresent = ForEach(Graph,
            [&](const FNode* Node, const FPGraph&) noexcept
            {
                const uint32 NodeId = Node->GetNodeId();
                if (NodeId == 0 || NodeId > static_cast<uint32>(HasConsumer.Num()))
                {
                    bInvalid = true;
                    return;
                }
                if (HasConsumer[NodeId - 1] == 0)
                {
                    if (OutRootId != 0)
                    {
                        bInvalid = true;
                    }
                    else
                    {
                        OutRootId = NodeId;
                    }
                }
            });

        if (!bAllNodesPresent || bInvalid || OutRootId == 0)
        {
            OutRootId = 0;
            return false;
        }
        return true;
    }

    EPGraphCompileStatus FPGraphCompiler::CheckGraph(
        const FPGraph& Graph, FCheckedGraph& OutChecked) noexcept
    {
        const int32 NodeCount = Graph.Nodes.Num();
        const int32 EdgeCount = Graph.Connections.Num();
        if (NodeCount == 0)
        {
            return EPGraphCompileStatus::InvalidGraph;
        }
        if (NodeCount > MaxNodes || EdgeCount > MaxConnections)
        {
            return EPGraphCompileStatus::LimitExceeded;
        }

        // IDs are assigned consecutively and nodes cannot be removed. Verify
        // that invariant before using an ID as an array index.
        TNonPageArray<uint32>& InputOffsets = OutChecked.InputOffsets;
        TNonPageArray<uint32>& Sources = OutChecked.Sources;
        TNonPageArray<uint8> HasConsumer;
        TNonPageArray<uint8> ParameterSeen;
        EContainerStatus InitStatus = InputOffsets.Initialize(NodeCount + 1);
        if (InitStatus != EContainerStatus::Success)
        {
            return AllocateStatus(InitStatus);
        }
        InitStatus = HasConsumer.Initialize(NodeCount);
        if (InitStatus != EContainerStatus::Success)
        {
            return AllocateStatus(InitStatus);
        }
        InitStatus = ParameterSeen.Initialize(NodeCount);
        if (InitStatus != EContainerStatus::Success)
        {
            return AllocateStatus(InitStatus);
        }
        for (int32 Index = 0; Index < NodeCount; ++Index)
        {
            if (ParameterSeen.Push(0) == INDEX_NONE)
            {
                return EPGraphCompileStatus::AllocationFailed;
            }
        }

        uint32 TotalInputs = 0;
        uint32 ParameterCount = 0;
        for (int32 NodeIndex = 0; NodeIndex < NodeCount; ++NodeIndex)
        {
            const FNode* Node = Graph.Nodes[NodeIndex].Get();
            if (Node == nullptr || Node->GetNodeId() != static_cast<uint32>(NodeIndex + 1))
            {
                return EPGraphCompileStatus::InvalidGraph;
            }
            if (Node->GetNodeType() != EPGNodeType::Literal  &&
                Node->GetNodeType() != EPGNodeType::Function &&
                Node->GetNodeType() != EPGNodeType::Operator &&
                Node->GetNodeType() != EPGNodeType::Parameter)
            {
                return EPGraphCompileStatus::InvalidGraph;
            }

            const uint32 InputCount = Node->GetInputPinCount();
            if (InputCount > static_cast<uint32>(MaxInputPins) - TotalInputs)
            {
                return EPGraphCompileStatus::LimitExceeded;
            }
            if (Node->GetOutputPinCount() != 1 ||
               (Node->GetNodeType() == EPGNodeType::Literal  && InputCount != 0) ||
               (Node->GetNodeType() == EPGNodeType::Parameter && InputCount != 0) ||
               (Node->GetNodeType() == EPGNodeType::Operator && InputCount != 1 && InputCount != 2))
            {
                return EPGraphCompileStatus::InvalidGraph;
            }

            if (Node->GetNodeType() == EPGNodeType::Parameter)
            {
                const auto* ParameterNode =
                    static_cast<const FPGraphParameterNodeBase<EPoolType::NonPaged>*>(Node);
                const uint32 ParameterIndex = ParameterNode->GetParameterIndex();
                if (ParameterIndex >= static_cast<uint32>(NodeCount) ||
                    ParameterSeen[ParameterIndex] != 0)
                {
                    return EPGraphCompileStatus::InvalidGraph;
                }
                ParameterSeen[ParameterIndex] = 1;
                ++ParameterCount;
            }

            if (InputOffsets.Push(TotalInputs) == INDEX_NONE ||
                HasConsumer.Push(0) == INDEX_NONE)
            {
                return EPGraphCompileStatus::AllocationFailed;
            }

            for (uint32 PinIndex = 0; PinIndex < InputCount; ++PinIndex)
            {
                FPGraphNodePin Pin{};
                if (!Node->GetInputPin(PinIndex, Pin) ||
                    Pin.PinId != CreateGraphPinId(Node->GetNodeId(), PinIndex) ||
                    Pin.Direction != EPGNodePinDirection::DirectionInput ||
                    Pin.bEnableDefaultValue ||
                    (Node->GetNodeType() == EPGNodeType::Operator &&
                        Pin.PinType != EPGNodePinType::Bool))
                {
                    return EPGraphCompileStatus::InvalidGraph;
                }
            }

            FPGraphNodePin OutputPin{};
            if (!Node->GetOutputPin(0, OutputPin) ||
                OutputPin.PinId != CreateGraphPinId(Node->GetNodeId(), InputCount) ||
                OutputPin.Direction != EPGNodePinDirection::DirectionOutput ||
                OutputPin.bEnableDefaultValue ||
                (Node->GetNodeType() == EPGNodeType::Operator &&
                    OutputPin.PinType != EPGNodePinType::Bool))
            {
                return EPGraphCompileStatus::InvalidGraph;
            }

            TotalInputs += InputCount;
        }
        for (uint32 Index = 0; Index < ParameterCount; ++Index)
        {
            if (ParameterSeen[Index] == 0)
            {
                return EPGraphCompileStatus::InvalidGraph;
            }
        }
        if (InputOffsets.Push(TotalInputs) == INDEX_NONE)
        {
            return EPGraphCompileStatus::AllocationFailed;
        }
        InitStatus = Sources.Initialize(static_cast<int32>(TotalInputs));
        if (InitStatus != EContainerStatus::Success)
        {
            return AllocateStatus(InitStatus);
        }
        for (uint32 Index = 0; Index < TotalInputs; ++Index)
        {
            if (Sources.Push(0) == INDEX_NONE)
            {
                return EPGraphCompileStatus::AllocationFailed;
            }
        }

        // GetOutputPin uses an array index. The pin ID encodes its index after
        // the source node's input pins.
        for (int32 EdgeIndex = 0; EdgeIndex < EdgeCount; ++EdgeIndex)
        {
            const FPGraphNodeConnection& Edge = Graph.Connections[EdgeIndex];
            const uint32 SourceId = static_cast<uint32>(Edge.From >> 32);
            const uint32 TargetId = static_cast<uint32>(Edge.To >> 32);
            if (SourceId == 0 || SourceId > static_cast<uint32>(NodeCount) ||
                TargetId == 0 || TargetId > static_cast<uint32>(NodeCount) ||
                SourceId == TargetId)
            {
                return EPGraphCompileStatus::InvalidGraph;
            }

            const FNode* Source = Graph.Nodes[SourceId - 1].Get();
            const FNode* Target = Graph.Nodes[TargetId - 1].Get();
            const uint32 TargetPinIndex = static_cast<uint32>(Edge.To);
            const uint32 SourcePinIndex = static_cast<uint32>(Edge.From);
            const uint32 SourceInputCount = Source->GetInputPinCount();
            if (TargetPinIndex >= Target->GetInputPinCount() ||
                SourcePinIndex < SourceInputCount ||
                SourcePinIndex - SourceInputCount >= Source->GetOutputPinCount())
            {
                return EPGraphCompileStatus::InvalidGraph;
            }

            FPGraphNodePin OutputPin{};
            FPGraphNodePin InputPin{};
            if (!Source->GetOutputPin(SourcePinIndex - SourceInputCount, OutputPin) ||
                !Target->GetInputPin(TargetPinIndex, InputPin) ||
                OutputPin.PinId != Edge.From || InputPin.PinId != Edge.To ||
                OutputPin.PinType != InputPin.PinType)
            {
                return EPGraphCompileStatus::InvalidGraph;
            }

            const uint32 InputSlot = InputOffsets[TargetId - 1] + TargetPinIndex;
            if (Sources[InputSlot] != 0)
            {
                return EPGraphCompileStatus::InvalidGraph;
            }
            Sources[InputSlot] = SourceId;
            HasConsumer[SourceId - 1] = 1;
        }

        for (int32 NodeIndex = 0; NodeIndex < NodeCount; ++NodeIndex)
        {
            for (uint32 Input = InputOffsets[NodeIndex]; Input < InputOffsets[NodeIndex + 1]; ++Input)
            {
                if (Sources[Input] == 0)
                {
                    return EPGraphCompileStatus::InvalidGraph;
                }
            }
        }
        uint32 RootId = 0;
        if (!FindRoot(Graph, HasConsumer, RootId))
        {
            return EPGraphCompileStatus::InvalidGraph;
        }
        FPGraphNodePin RootOutput{};
        if (!Graph.Nodes[RootId - 1]->GetOutputPin(0, RootOutput) ||
            RootOutput.PinType != EPGNodePinType::Bool)
        {
            return EPGraphCompileStatus::InvalidGraph;
        }

        OutChecked.RootId = RootId;
        OutChecked.ParameterCount = ParameterCount;
        return EPGraphCompileStatus::Success;
    }

    EPGraphCompileStatus FPGraphCompiler::BuildExecutionOrder(
        const FPGraph& Graph, TNonPageArray<uint32>& OutNodeIds) noexcept
    {
        FCheckedGraph Checked;
        const EPGraphCompileStatus CheckStatus = CheckGraph(Graph, Checked);
        if (CheckStatus != EPGraphCompileStatus::Success)
        {
            return CheckStatus;
        }

        const int32 NodeCount = Graph.Nodes.Num();
        const TNonPageArray<uint32>& InputOffsets = Checked.InputOffsets;
        const TNonPageArray<uint32>& Sources = Checked.Sources;
        const uint32 RootId = Checked.RootId;
        TNonPageArray<EVisitState> States;
        TNonPageArray<FVisitFrame> Frames;
        TNonPageArray<uint32> Order;
        EContainerStatus InitStatus = States.Initialize(NodeCount);
        if (InitStatus != EContainerStatus::Success)
        {
            return AllocateStatus(InitStatus);
        }
        InitStatus = Frames.Initialize(NodeCount);
        if (InitStatus != EContainerStatus::Success)
        {
            return AllocateStatus(InitStatus);
        }
        InitStatus = Order.Initialize(NodeCount);
        if (InitStatus != EContainerStatus::Success)
        {
            return AllocateStatus(InitStatus);
        }

        for (int32 Index = 0; Index < NodeCount; ++Index)
        {
            if (States.Push(EVisitState::Unseen) == INDEX_NONE)
            {
                return EPGraphCompileStatus::AllocationFailed;
            }
        }

        States[RootId - 1] = EVisitState::Visiting;
        if (Frames.Push({ RootId - 1, 0 }) == INDEX_NONE)
        {
            return EPGraphCompileStatus::AllocationFailed;
        }

        while (!Frames.IsEmpty())
        {
            FVisitFrame& Frame = Frames.Last();
            const uint32 NodeIndex = Frame.NodeIndex;
            const uint32 InputCount = InputOffsets[NodeIndex + 1] - InputOffsets[NodeIndex];
            if (Frame.NextInput < InputCount)
            {
                const uint32 SourceId = Sources[InputOffsets[NodeIndex] + Frame.NextInput++];
                const uint32 SourceIndex = SourceId - 1;
                if (States[SourceIndex] == EVisitState::Visiting)
                {
                    return EPGraphCompileStatus::InvalidGraph;
                }
                if (States[SourceIndex] == EVisitState::Unseen)
                {
                    States[SourceIndex] = EVisitState::Visiting;
                    if (Frames.Push({ SourceIndex, 0 }) == INDEX_NONE)
                    {
                        return EPGraphCompileStatus::AllocationFailed;
                    }
                }
                continue;
            }

            States[NodeIndex] = EVisitState::Complete;
            if (Order.Push(NodeIndex + 1) == INDEX_NONE)
                return EPGraphCompileStatus::AllocationFailed;
            Frames.Pop(false);
        }
        if (Order.Num() != NodeCount)
        {
            return EPGraphCompileStatus::InvalidGraph;
        }

        TNonPageArray<uint32>::Swap(OutNodeIds, Order);
        return EPGraphCompileStatus::Success;
    }

    EPGraphCompileStatus FPGraphCompiler::Compile(
        const FPGraph& Graph,
        FPExecutableGraph& OutExecutableGraph,
        FPExecutableGraphContext& OutExecutableGraphContext) noexcept
    {
        CORE_UNREFERENCED_PARAMETER(OutExecutableGraph);
        CORE_UNREFERENCED_PARAMETER(OutExecutableGraphContext);

        TNonPageArray<uint32> Order;
        const EPGraphCompileStatus Status = BuildExecutionOrder(Graph, Order);
        return Status == EPGraphCompileStatus::Success
            ? EPGraphCompileStatus::NotImplemented
            : Status;
    }
}
