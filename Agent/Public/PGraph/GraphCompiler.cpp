#include "GraphCompiler.h"

namespace Argus::Graph
{
    namespace
    {
        using FNode = FPGraphNodeBase;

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

    }

    bool FPGraphCompiler::FindRoot(const FPGraph& Graph, const std::vector<uint8>& HasConsumer, uint32& OutRootId) noexcept
    {
        OutRootId = 0;
        if (Graph.Nodes.size() == 0 || HasConsumer.size() != Graph.Nodes.size())
        {
            return false;
        }

        bool bInvalid = false;
        const bool bAllNodesPresent = ForEach(Graph,
            [&](const FNode* Node, const FPGraph&) noexcept
            {
                const uint32 NodeId = Node->GetNodeId();
                if (NodeId == 0 || NodeId > static_cast<uint32>(HasConsumer.size()))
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
    try
    {
        const size_t NodeCount = Graph.Nodes.size();
        const size_t EdgeCount = Graph.Connections.size();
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
        std::vector<uint32>& InputOffsets = OutChecked.InputOffsets;
        std::vector<uint32>& Sources = OutChecked.Sources;
        std::vector<uint8> HasConsumer(NodeCount);
        std::vector<uint8> ParameterSeen(NodeCount);
        InputOffsets.reserve(NodeCount + 1);

        uint32 TotalInputs = 0;
        uint32 ParameterCount = 0;
        for (size_t NodeIndex = 0; NodeIndex < NodeCount; ++NodeIndex)
        {
            const FNode* Node = Graph.Nodes[NodeIndex].get();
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
                    static_cast<const FPGraphParameterNodeBase*>(Node);
                const uint32 ParameterIndex = ParameterNode->GetParameterIndex();
                if (ParameterIndex >= static_cast<uint32>(NodeCount) ||
                    ParameterSeen[ParameterIndex] != 0)
                {
                    return EPGraphCompileStatus::InvalidGraph;
                }
                ParameterSeen[ParameterIndex] = 1;
                ++ParameterCount;
            }

            InputOffsets.push_back(TotalInputs);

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
        InputOffsets.push_back(TotalInputs);
        Sources.resize(TotalInputs);

        // GetOutputPin uses an array index. The pin ID encodes its index after
        // the source node's input pins.
        for (size_t EdgeIndex = 0; EdgeIndex < EdgeCount; ++EdgeIndex)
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

            const FNode* Source = Graph.Nodes[SourceId - 1].get();
            const FNode* Target = Graph.Nodes[TargetId - 1].get();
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

        for (size_t NodeIndex = 0; NodeIndex < NodeCount; ++NodeIndex)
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
    catch (const std::bad_alloc&)
    {
        return EPGraphCompileStatus::AllocationFailed;
    }

    EPGraphCompileStatus FPGraphCompiler::BuildExecutionOrder(
        const FPGraph& Graph, std::vector<uint32>& OutNodeIds) noexcept
    try
    {
        FCheckedGraph Checked;
        const EPGraphCompileStatus CheckStatus = CheckGraph(Graph, Checked);
        if (CheckStatus != EPGraphCompileStatus::Success)
        {
            return CheckStatus;
        }

        const size_t NodeCount = Graph.Nodes.size();
        const std::vector<uint32>& InputOffsets = Checked.InputOffsets;
        const std::vector<uint32>& Sources = Checked.Sources;
        const uint32 RootId = Checked.RootId;
        std::vector<EVisitState> States(NodeCount, EVisitState::Unseen);
        std::vector<FVisitFrame> Frames;
        std::vector<uint32> Order;
        Frames.reserve(NodeCount);
        Order.reserve(NodeCount);

        States[RootId - 1] = EVisitState::Visiting;
        Frames.push_back({ RootId - 1, 0 });

        while (!Frames.empty())
        {
            FVisitFrame& Frame = Frames.back();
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
                    Frames.push_back({ SourceIndex, 0 });
                }
                continue;
            }

            States[NodeIndex] = EVisitState::Complete;
            Order.push_back(NodeIndex + 1);
            Frames.pop_back();
        }
        if (Order.size() != NodeCount)
        {
            return EPGraphCompileStatus::InvalidGraph;
        }

        OutNodeIds.swap(Order);
        return EPGraphCompileStatus::Success;
    }
    catch (const std::bad_alloc&)
    {
        return EPGraphCompileStatus::AllocationFailed;
    }

    EPGraphCompileStatus FPGraphCompiler::Compile(
        const FPGraph& Graph,
        FPExecutableGraph& OutExecutableGraph,
        FPExecutableGraphContext& OutExecutableGraphContext) noexcept
    {
        (void)OutExecutableGraph;
        (void)OutExecutableGraphContext;

        std::vector<uint32> Order;
        const EPGraphCompileStatus Status = BuildExecutionOrder(Graph, Order);
        return Status == EPGraphCompileStatus::Success
            ? EPGraphCompileStatus::NotImplemented
            : Status;
    }
}
