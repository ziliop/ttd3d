#include "sim_core/Physics/SignalPathfinder.hpp"

#include <algorithm>
#include <limits>

namespace ttd3d::sim {

namespace {

constexpr size_t kMinSignalBlockBytes = 13u;

struct OpenHeapGreater {
    [[nodiscard]] bool operator()(
        const PathfinderScratch::OpenEntry& a,
        const PathfinderScratch::OpenEntry& b) const noexcept {
        if (a.f != b.f) {
            return a.f > b.f;
        }
        return a.node.value > b.node.value;
    }
};

[[nodiscard]] bool IsEndpointSignaledAt(
    const TrackNetwork& network,
    const DirectedEdge& edge,
    NodeId node) noexcept {
    if (edge.from == node && edge.signal_kind != SignalKind::None) {
        return true;
    }
    const EdgeId rev_id = network.FindReverseEdge(edge.id);
    if (rev_id.IsValid()) {
        const DirectedEdge& rev = network.GetEdge(rev_id);
        if (rev.active && rev.from == node && rev.signal_kind != SignalKind::None) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool IsEdgeInBlock(
    const TrackNetwork& network,
    EdgeId edge_id,
    BlockId block_id) noexcept {
    if (!edge_id.IsValid() || edge_id.value >= network.EdgeCount()) {
        return false;
    }
    const DirectedEdge& edge = network.GetEdge(edge_id);
    return edge.active && edge.block_id == block_id;
}

[[nodiscard]] bool HasReverseOneWaySignal(
    const TrackNetwork& network,
    EdgeId edge_id) noexcept {
    const EdgeId rev_id = network.FindReverseEdge(edge_id);
    if (!rev_id.IsValid()) {
        return false;
    }
    const DirectedEdge& rev = network.GetEdge(rev_id);
    return rev.active && rev.signal_kind == SignalKind::OneWay;
}

[[nodiscard]] uint32_t ComputeHeuristic(TileCoord from, TileCoord goal) noexcept {
    const uint64_t dist = static_cast<uint64_t>(ManhattanDistance(from, goal));
    const uint64_t h = dist * static_cast<uint64_t>(TILE_CORNER_DISTANCE);
    const uint64_t max_u32 = static_cast<uint64_t>((std::numeric_limits<uint32_t>::max)());
    return static_cast<uint32_t>(h < max_u32 ? h : max_u32);
}

[[nodiscard]] uint32_t AddSaturatedU32(uint32_t a, uint32_t b) noexcept {
    const uint64_t sum = static_cast<uint64_t>(a) + static_cast<uint64_t>(b);
    const uint64_t max_u32 = static_cast<uint64_t>((std::numeric_limits<uint32_t>::max)());
    return static_cast<uint32_t>(sum < max_u32 ? sum : max_u32);
}

void WriteEdgeIdList(BinaryWriter& w, const std::vector<EdgeId>& list) {
    w.WriteU32(static_cast<uint32_t>(list.size()));
    for (EdgeId id : list) {
        w.WriteU32(id.value);
    }
}

bool ReadEdgeIdList(BinaryReader& r, std::vector<EdgeId>& out) {
    uint32_t count = 0;
    if (!r.ReadU32(count)) {
        return false;
    }
    if (static_cast<size_t>(count) > r.Remaining() / sizeof(uint32_t)) {
        return false;
    }
    out.clear();
    out.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t raw = 0;
        if (!r.ReadU32(raw)) {
            return false;
        }
        out.push_back(EdgeId{raw});
    }
    return true;
}

}  // namespace

void PathfinderScratch::EnsureCapacity(size_t node_count, size_t edge_count) {
    if (g_score.size() < node_count) {
        g_score.resize(node_count, 0u);
        f_score.resize(node_count, 0u);
        came_from_node.resize(node_count, NodeId::Invalid());
        came_from_edge.resize(node_count, EdgeId::Invalid());
        closed_gen.resize(node_count, 0u);
        open_gen.resize(node_count, 0u);
    }

    const size_t min_heap_capacity = node_count + edge_count;
    if (open_heap.capacity() < min_heap_capacity) {
        open_heap.reserve(min_heap_capacity);
    }
    if (bfs_queue.capacity() < edge_count) {
        bfs_queue.reserve(edge_count);
    }
    if (edge_visited.size() < edge_count) {
        edge_visited.resize(edge_count, 0u);
    }
}

void SignalPathfinder::RebuildBlocks(TrackNetwork& network, PathfinderScratch& scratch) {
    const size_t node_count = network.NodeCount();
    const size_t edge_count = network.EdgeCount();

    blocks_.clear();
    for (size_t i = 0; i < edge_count; ++i) {
        network.SetBlockId(EdgeId{static_cast<uint32_t>(i)}, BlockId::Invalid());
    }

    if (edge_count == 0u) {
        return;
    }

    scratch.EnsureCapacity(node_count, edge_count);
    std::fill_n(scratch.edge_visited.begin(), edge_count, uint8_t{0});

    auto enqueue_with_twin = [&](EdgeId eid) {
        if (!eid.IsValid() || eid.value >= edge_count) {
            return;
        }
        if (scratch.edge_visited[eid.value] != 0u || !network.GetEdge(eid).active) {
            return;
        }
        scratch.edge_visited[eid.value] = 1u;
        scratch.bfs_queue.push_back(eid);

        const EdgeId rev_id = network.FindReverseEdge(eid);
        if (rev_id.IsValid() && rev_id.value < edge_count &&
            scratch.edge_visited[rev_id.value] == 0u &&
            network.GetEdge(rev_id).active) {
            scratch.edge_visited[rev_id.value] = 1u;
            scratch.bfs_queue.push_back(rev_id);
        }
    };

    for (size_t seed_idx = 0; seed_idx < edge_count; ++seed_idx) {
        const EdgeId seed_id{static_cast<uint32_t>(seed_idx)};
        if (scratch.edge_visited[seed_idx] != 0u || !network.GetEdge(seed_id).active) {
            continue;
        }

        SignalBlock block{};
        block.id = BlockId{static_cast<uint32_t>(blocks_.size())};
        block.occupied = false;

        scratch.bfs_queue.clear();
        size_t q_head = 0u;
        enqueue_with_twin(seed_id);

        while (q_head < scratch.bfs_queue.size()) {
            const EdgeId e_id = scratch.bfs_queue[q_head++];
            const DirectedEdge& e = network.GetEdge(e_id);

            network.SetBlockId(e_id, block.id);
            block.member_edges.push_back(e_id);
            if (e.signal_kind != SignalKind::None) {
                block.entry_signals.push_back(e_id);
            }

            const NodeId endpoints[2] = {e.from, e.to};
            const size_t endpoint_count = (e.from == e.to) ? 1u : 2u;
            for (size_t ep_idx = 0; ep_idx < endpoint_count; ++ep_idx) {
                const NodeId u = endpoints[ep_idx];
                if (!u.IsValid() || u.value >= node_count) {
                    continue;
                }
                const TrackNode& node_u = network.GetNode(u);
                if (!node_u.active || node_u.is_depot) {
                    continue;
                }
                if (IsEndpointSignaledAt(network, e, u)) {
                    continue;
                }

                for (const EdgeId other_id : node_u.outgoing_edges) {
                    if (!other_id.IsValid() || other_id.value >= edge_count ||
                        scratch.edge_visited[other_id.value] != 0u) {
                        continue;
                    }
                    const DirectedEdge& other = network.GetEdge(other_id);
                    if (other.active && !IsEndpointSignaledAt(network, other, u)) {
                        enqueue_with_twin(other_id);
                    }
                }

                for (const EdgeId other_id : node_u.incoming_edges) {
                    if (!other_id.IsValid() || other_id.value >= edge_count ||
                        scratch.edge_visited[other_id.value] != 0u) {
                        continue;
                    }
                    const DirectedEdge& other = network.GetEdge(other_id);
                    if (other.active && !IsEndpointSignaledAt(network, other, u)) {
                        enqueue_with_twin(other_id);
                    }
                }
            }
        }

        blocks_.push_back(std::move(block));
    }
}

void SignalPathfinder::ReevaluateSignals(
    TrackNetwork& network,
    std::span<const TrainOccupancySpan> trains) {
    for (SignalBlock& block : blocks_) {
        block.occupied = false;
    }

    const size_t edge_count = network.EdgeCount();
    auto mark_edge_occupied = [&](EdgeId eid) {
        if (!eid.IsValid() || eid.value >= edge_count) {
            return;
        }
        const DirectedEdge& edge = network.GetEdge(eid);
        if (!edge.active || !edge.block_id.IsValid() || edge.block_id.value >= blocks_.size()) {
            return;
        }
        blocks_[edge.block_id.value].occupied = true;
    };

    for (const TrainOccupancySpan& train : trains) {
        mark_edge_occupied(train.current_edge);
        for (const EdgeId occ_edge : train.occupied_edges) {
            mark_edge_occupied(occ_edge);
        }
    }

    for (size_t i = 0; i < edge_count; ++i) {
        const DirectedEdge& edge = network.GetEdge(EdgeId{static_cast<uint32_t>(i)});
        if (!edge.active || edge.signal_kind == SignalKind::None) {
            continue;
        }
        bool is_occupied = false;
        if (edge.block_id.IsValid() && edge.block_id.value < blocks_.size()) {
            is_occupied = blocks_[edge.block_id.value].occupied;
        }
        network.SetSignalAspect(
            edge.id,
            is_occupied ? SignalAspect::Red : SignalAspect::Green);
    }
}

bool SignalPathfinder::CanEnterEdge(
    const TrackNetwork& network,
    EdgeId from_edge,
    EdgeId to_edge,
    TrainId train_id,
    std::span<const TrainOccupancySpan> trains) const {
    const size_t edge_count = network.EdgeCount();
    if (!to_edge.IsValid() || to_edge.value >= edge_count) {
        return false;
    }
    const DirectedEdge& to = network.GetEdge(to_edge);
    if (!to.active) {
        return false;
    }

    if (from_edge.IsValid()) {
        if (from_edge.value >= edge_count) {
            return false;
        }
        const DirectedEdge& from = network.GetEdge(from_edge);
        if (!from.active || from.to != to.from) {
            return false;
        }
        if (HasReverseOneWaySignal(network, from_edge)) {
            return false;
        }
    }

    if (HasReverseOneWaySignal(network, to_edge)) {
        return false;
    }

    bool has_entry_signal = (to.signal_kind != SignalKind::None);
    if (!has_entry_signal && from_edge.IsValid()) {
        const EdgeId from_rev = network.FindReverseEdge(from_edge);
        if (from_rev.IsValid() && from_rev.value < edge_count) {
            const DirectedEdge& rev = network.GetEdge(from_rev);
            const DirectedEdge& from = network.GetEdge(from_edge);
            if (rev.active && rev.signal_kind == SignalKind::TwoWay &&
                to.block_id != from.block_id) {
                has_entry_signal = true;
            }
        }
    }

    if (has_entry_signal && to.block_id.IsValid()) {
        if (!trains.empty()) {
            for (const TrainOccupancySpan& t : trains) {
                if (t.train_id == train_id) {
                    continue;
                }
                if (IsEdgeInBlock(network, t.current_edge, to.block_id)) {
                    return false;
                }
                for (const EdgeId occ_edge : t.occupied_edges) {
                    if (IsEdgeInBlock(network, occ_edge, to.block_id)) {
                        return false;
                    }
                }
            }
        } else {
            if (to.block_id.value < blocks_.size() && blocks_[to.block_id.value].occupied) {
                return false;
            }
        }
    }

    return true;
}

bool SignalPathfinder::FindPath(
    const TrackNetwork& network,
    NodeId start,
    NodeId goal,
    TrainId train_id,
    PathfinderScratch& scratch,
    std::vector<EdgeId>& out_edges) const {
    (void)train_id;
    out_edges.clear();

    const size_t node_count = network.NodeCount();
    const size_t edge_count = network.EdgeCount();
    if (!start.IsValid() || !goal.IsValid() ||
        start.value >= node_count || goal.value >= node_count) {
        return false;
    }
    if (!network.GetNode(start).active || !network.GetNode(goal).active) {
        return false;
    }
    if (start == goal) {
        return true;
    }

    scratch.EnsureCapacity(node_count, edge_count);

    if (scratch.generation == (std::numeric_limits<uint32_t>::max)()) {
        std::fill(scratch.closed_gen.begin(), scratch.closed_gen.end(), 0u);
        std::fill(scratch.open_gen.begin(), scratch.open_gen.end(), 0u);
        scratch.generation = 1u;
    } else {
        ++scratch.generation;
    }
    const uint32_t gen = scratch.generation;

    scratch.open_heap.clear();

    const TileCoord goal_tile = network.GetNode(goal).tile;
    const uint32_t start_h = ComputeHeuristic(network.GetNode(start).tile, goal_tile);
    scratch.open_gen[start.value] = gen;
    scratch.g_score[start.value] = 0u;
    scratch.f_score[start.value] = start_h;
    scratch.came_from_node[start.value] = NodeId::Invalid();
    scratch.came_from_edge[start.value] = EdgeId::Invalid();

    scratch.open_heap.push_back(PathfinderScratch::OpenEntry{start_h, start});
    std::push_heap(scratch.open_heap.begin(), scratch.open_heap.end(), OpenHeapGreater{});

    bool found = false;
    while (!scratch.open_heap.empty()) {
        std::pop_heap(scratch.open_heap.begin(), scratch.open_heap.end(), OpenHeapGreater{});
        const PathfinderScratch::OpenEntry current = scratch.open_heap.back();
        scratch.open_heap.pop_back();

        const NodeId u = current.node;
        if (scratch.closed_gen[u.value] == gen) {
            continue;
        }
        scratch.closed_gen[u.value] = gen;

        if (u == goal) {
            found = true;
            break;
        }

        const EdgeId from_edge = (u == start) ? EdgeId::Invalid() : scratch.came_from_edge[u.value];
        if (from_edge.IsValid() && HasReverseOneWaySignal(network, from_edge)) {
            continue;
        }

        const TrackNode& node_u = network.GetNode(u);
        const uint32_t u_g = scratch.g_score[u.value];

        for (const EdgeId e_id : node_u.outgoing_edges) {
            if (!e_id.IsValid() || e_id.value >= edge_count) {
                continue;
            }
            const DirectedEdge& e = network.GetEdge(e_id);
            if (!e.active || !e.to.IsValid() || e.to.value >= node_count) {
                continue;
            }
            const NodeId v = e.to;
            if (scratch.closed_gen[v.value] == gen || !network.GetNode(v).active) {
                continue;
            }
            if (HasReverseOneWaySignal(network, e_id)) {
                continue;
            }

            const uint32_t tentative_g = AddSaturatedU32(u_g, e.length_progress);
            if (scratch.open_gen[v.value] != gen || tentative_g < scratch.g_score[v.value]) {
                const uint32_t h = ComputeHeuristic(network.GetNode(v).tile, goal_tile);
                const uint32_t tentative_f = AddSaturatedU32(tentative_g, h);

                scratch.open_gen[v.value] = gen;
                scratch.g_score[v.value] = tentative_g;
                scratch.f_score[v.value] = tentative_f;
                scratch.came_from_node[v.value] = u;
                scratch.came_from_edge[v.value] = e_id;

                scratch.open_heap.push_back(PathfinderScratch::OpenEntry{tentative_f, v});
                std::push_heap(
                    scratch.open_heap.begin(),
                    scratch.open_heap.end(),
                    OpenHeapGreater{});
            }
        }
    }

    if (!found) {
        return false;
    }

    NodeId cur = goal;
    while (cur != start) {
        const EdgeId edge = scratch.came_from_edge[cur.value];
        if (!edge.IsValid()) {
            out_edges.clear();
            return false;
        }
        out_edges.push_back(edge);
        cur = scratch.came_from_node[cur.value];
        if (!cur.IsValid()) {
            out_edges.clear();
            return false;
        }
    }

    std::reverse(out_edges.begin(), out_edges.end());
    return true;
}

void SignalPathfinder::Serialize(BinaryWriter& w) const {
    w.WriteU32(static_cast<uint32_t>(blocks_.size()));
    for (const SignalBlock& block : blocks_) {
        w.WriteU32(block.id.value);
        w.WriteBool(block.occupied);
        WriteEdgeIdList(w, block.member_edges);
        WriteEdgeIdList(w, block.entry_signals);
    }
}

bool SignalPathfinder::Deserialize(BinaryReader& r) {
    uint32_t block_count = 0;
    if (!r.ReadU32(block_count)) {
        return false;
    }
    if (static_cast<size_t>(block_count) > r.Remaining() / kMinSignalBlockBytes) {
        return false;
    }

    std::vector<SignalBlock> parsed_blocks;
    parsed_blocks.reserve(block_count);
    for (uint32_t i = 0; i < block_count; ++i) {
        SignalBlock block{};
        if (!r.ReadU32(block.id.value) ||
            !r.ReadBool(block.occupied) ||
            !ReadEdgeIdList(r, block.member_edges) ||
            !ReadEdgeIdList(r, block.entry_signals)) {
            return false;
        }
        parsed_blocks.push_back(std::move(block));
    }

    if (!r.Ok()) {
        return false;
    }

    blocks_ = std::move(parsed_blocks);
    return true;
}

}  // namespace ttd3d::sim
