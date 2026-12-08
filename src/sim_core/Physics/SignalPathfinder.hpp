#pragma once

#include "sim_core/TrackNetwork.hpp"
#include "sim_core/TtdConstants.hpp"
#include "sim_core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ttd3d::sim {

struct SignalBlock {
    BlockId id{};
    bool occupied = false;
    std::vector<EdgeId> member_edges{};
    std::vector<EdgeId> entry_signals{};
};

struct PathfinderScratch {
    struct OpenEntry {
        uint32_t f = 0;
        NodeId node{};
    };

    std::vector<uint32_t> g_score{};
    std::vector<uint32_t> f_score{};
    std::vector<NodeId> came_from_node{};
    std::vector<EdgeId> came_from_edge{};
    std::vector<uint32_t> closed_gen{};
    std::vector<uint32_t> open_gen{};
    uint32_t generation = 1u;
    std::vector<OpenEntry> open_heap{};
    std::vector<EdgeId> bfs_queue{};
    std::vector<uint8_t> edge_visited{};

    void EnsureCapacity(size_t node_count, size_t edge_count);
};

class SignalPathfinder final : public ISignalQuery {
public:
    void RebuildBlocks(TrackNetwork& network, PathfinderScratch& scratch);

    void ReevaluateSignals(
        TrackNetwork& network,
        std::span<const TrainOccupancySpan> trains);

    [[nodiscard]] bool CanEnterEdge(
        const TrackNetwork& network,
        EdgeId from_edge,
        EdgeId to_edge,
        TrainId train_id,
        std::span<const TrainOccupancySpan> trains) const override;

    bool FindPath(
        const TrackNetwork& network,
        NodeId start,
        NodeId goal,
        TrainId train_id,
        PathfinderScratch& scratch,
        std::vector<EdgeId>& out_edges) const;

    [[nodiscard]] const std::vector<SignalBlock>& Blocks() const noexcept {
        return blocks_;
    }

    void Serialize(BinaryWriter& w) const;
    bool Deserialize(BinaryReader& r);

private:
    std::vector<SignalBlock> blocks_{};
};

}  // namespace ttd3d::sim
