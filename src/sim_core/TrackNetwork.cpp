#include "sim_core/TrackNetwork.hpp"

#include <algorithm>
#include <cassert>

namespace ttd3d::sim {

namespace {

constexpr size_t kMinTrackNodeBytes = 36u;
constexpr size_t kMinDirectedEdgeBytes = 49u;

[[nodiscard]] constexpr SlopeType InvertSlope(SlopeType slope) noexcept {
    switch (slope) {
        case SlopeType::Up:   return SlopeType::Down;
        case SlopeType::Down: return SlopeType::Up;
        case SlopeType::Flat:
        default:              return SlopeType::Flat;
    }
}

void WriteTileCoord(BinaryWriter& w, TileCoord t) {
    w.WriteI32(t.x);
    w.WriteI32(t.y);
    w.WriteU8(t.z);
}

bool ReadTileCoord(BinaryReader& r, TileCoord& out) noexcept {
    return r.ReadI32(out.x) && r.ReadI32(out.y) && r.ReadU8(out.z);
}

void WriteSubTileCoord(BinaryWriter& w, SubTileCoord s) {
    w.WriteI32(s.x);
    w.WriteI32(s.y);
    w.WriteI32(s.z);
}

bool ReadSubTileCoord(BinaryReader& r, SubTileCoord& out) noexcept {
    return r.ReadI32(out.x) && r.ReadI32(out.y) && r.ReadI32(out.z);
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

NodeId TrackNetwork::AddNode(TileCoord tile, SubTileCoord sub_tile, bool is_depot) {
    const NodeId id{static_cast<uint32_t>(nodes_.size())};
    TrackNode node{};
    node.id = id;
    node.tile = tile;
    node.sub_tile = sub_tile;
    node.is_depot = is_depot;
    node.active = true;
    nodes_.push_back(std::move(node));
    ++topology_version_;
    return id;
}

NodeId TrackNetwork::FindOrAddNode(TileCoord tile, SubTileCoord sub_tile, bool is_depot) {
    for (const TrackNode& node : nodes_) {
        if (node.active && node.sub_tile == sub_tile) {
            return node.id;
        }
    }
    return AddNode(tile, sub_tile, is_depot);
}

EdgeId TrackNetwork::AddDirectedEdge(
    NodeId from,
    NodeId to,
    Direction heading,
    SlopeType slope,
    uint16_t subtile_steps) {
    if (!from.IsValid() || !to.IsValid() ||
        from.value >= nodes_.size() || to.value >= nodes_.size()) {
        return EdgeId::Invalid();
    }
    if (!nodes_[from.value].active || !nodes_[to.value].active) {
        return EdgeId::Invalid();
    }

    const uint32_t step_distance =
        IsDiagonalDirection(heading) ? TILE_AXIAL_DISTANCE : TILE_CORNER_DISTANCE;

    const EdgeId id{static_cast<uint32_t>(edges_.size())};
    DirectedEdge edge{};
    edge.id = id;
    edge.from = from;
    edge.to = to;
    edge.start_tile = nodes_[from.value].tile;
    edge.end_tile = nodes_[to.value].tile;
    edge.heading = heading;
    edge.slope = slope;
    edge.subtile_steps = subtile_steps;
    edge.length_progress = static_cast<uint32_t>(subtile_steps) * step_distance;
    edge.block_id = BlockId::Invalid();
    edge.signal_kind = SignalKind::None;
    edge.signal_aspect = SignalAspect::Green;
    edge.reserved_by = TrainId::Invalid();
    edge.active = true;

    edges_.push_back(edge);
    nodes_[from.value].outgoing_edges.push_back(id);
    nodes_[to.value].incoming_edges.push_back(id);
    UpdateNodeJunctionFlag(from);
    UpdateNodeJunctionFlag(to);
    ++topology_version_;
    return id;
}

std::pair<EdgeId, EdgeId> TrackNetwork::AddBidirectionalEdgePair(
    NodeId a,
    NodeId b,
    Direction a_to_b_heading,
    SlopeType a_to_b_slope,
    uint16_t subtile_steps) {
    const EdgeId e_ab = AddDirectedEdge(a, b, a_to_b_heading, a_to_b_slope, subtile_steps);
    if (!e_ab.IsValid()) {
        return {EdgeId::Invalid(), EdgeId::Invalid()};
    }
    const EdgeId e_ba = AddDirectedEdge(
        b, a, ReverseDirection(a_to_b_heading), InvertSlope(a_to_b_slope), subtile_steps);
    return {e_ab, e_ba};
}

bool TrackNetwork::RemoveEdge(EdgeId edge_id) {
    if (!edge_id.IsValid() || edge_id.value >= edges_.size()) {
        return false;
    }
    DirectedEdge& edge = edges_[edge_id.value];
    if (!edge.active) {
        return false;
    }

    edge.active = false;
    edge.block_id = BlockId::Invalid();
    edge.signal_kind = SignalKind::None;
    edge.signal_aspect = SignalAspect::Green;
    edge.reserved_by = TrainId::Invalid();

    if (edge.from.IsValid() && edge.from.value < nodes_.size()) {
        std::erase(nodes_[edge.from.value].outgoing_edges, edge_id);
        UpdateNodeJunctionFlag(edge.from);
    }
    if (edge.to.IsValid() && edge.to.value < nodes_.size()) {
        std::erase(nodes_[edge.to.value].incoming_edges, edge_id);
        UpdateNodeJunctionFlag(edge.to);
    }

    ++topology_version_;
    return true;
}

bool TrackNetwork::SetSignal(EdgeId edge_id, SignalKind kind) {
    if (!edge_id.IsValid() || edge_id.value >= edges_.size()) {
        return false;
    }
    DirectedEdge& edge = edges_[edge_id.value];
    if (!edge.active) {
        return false;
    }

    edge.signal_kind = kind;
    if (kind == SignalKind::None) {
        edge.signal_aspect = SignalAspect::Green;
    }
    ++topology_version_;
    return true;
}

void TrackNetwork::SetBlockId(EdgeId edge_id, BlockId block_id) {
    if (edge_id.IsValid() && edge_id.value < edges_.size()) {
        edges_[edge_id.value].block_id = block_id;
    }
}

void TrackNetwork::SetSignalAspect(EdgeId edge_id, SignalAspect aspect) {
    if (edge_id.IsValid() && edge_id.value < edges_.size()) {
        edges_[edge_id.value].signal_aspect = aspect;
    }
}

void TrackNetwork::SetReservedBy(EdgeId edge_id, TrainId train_id) {
    if (edge_id.IsValid() && edge_id.value < edges_.size()) {
        edges_[edge_id.value].reserved_by = train_id;
    }
}

EdgeId TrackNetwork::FindReverseEdge(EdgeId edge_id) const noexcept {
    if (!edge_id.IsValid() || edge_id.value >= edges_.size()) {
        return EdgeId::Invalid();
    }
    const DirectedEdge& edge = edges_[edge_id.value];
    if (!edge.active || !edge.to.IsValid() || edge.to.value >= nodes_.size()) {
        return EdgeId::Invalid();
    }
    const TrackNode& to_node = nodes_[edge.to.value];
    if (!to_node.active) {
        return EdgeId::Invalid();
    }

    for (EdgeId candidate_id : to_node.outgoing_edges) {
        if (!candidate_id.IsValid() || candidate_id.value >= edges_.size() ||
            candidate_id == edge_id) {
            continue;
        }
        const DirectedEdge& candidate = edges_[candidate_id.value];
        if (candidate.active && candidate.to == edge.from) {
            return candidate_id;
        }
    }
    return EdgeId::Invalid();
}

const TrackNode& TrackNetwork::GetNode(NodeId id) const {
    assert(id.IsValid() && id.value < nodes_.size());
    return nodes_[id.value];
}

TrackNode& TrackNetwork::GetNode(NodeId id) {
    assert(id.IsValid() && id.value < nodes_.size());
    return nodes_[id.value];
}

const DirectedEdge& TrackNetwork::GetEdge(EdgeId id) const {
    assert(id.IsValid() && id.value < edges_.size());
    return edges_[id.value];
}

DirectedEdge& TrackNetwork::GetEdge(EdgeId id) {
    assert(id.IsValid() && id.value < edges_.size());
    return edges_[id.value];
}

void TrackNetwork::UpdateNodeJunctionFlag(NodeId node_id) noexcept {
    if (!node_id.IsValid() || node_id.value >= nodes_.size()) {
        return;
    }
    TrackNode& node = nodes_[node_id.value];
    node.is_junction = (node.outgoing_edges.size() > 1u || node.incoming_edges.size() > 1u);
}

void TrackNetwork::Serialize(BinaryWriter& w) const {
    w.WriteU64(topology_version_);

    w.WriteU32(static_cast<uint32_t>(nodes_.size()));
    for (const TrackNode& node : nodes_) {
        w.WriteU32(node.id.value);
        WriteTileCoord(w, node.tile);
        WriteSubTileCoord(w, node.sub_tile);
        WriteEdgeIdList(w, node.outgoing_edges);
        WriteEdgeIdList(w, node.incoming_edges);
        w.WriteBool(node.is_junction);
        w.WriteBool(node.is_depot);
        w.WriteBool(node.active);
    }

    w.WriteU32(static_cast<uint32_t>(edges_.size()));
    for (const DirectedEdge& edge : edges_) {
        w.WriteU32(edge.id.value);
        w.WriteU32(edge.from.value);
        w.WriteU32(edge.to.value);
        WriteTileCoord(w, edge.start_tile);
        WriteTileCoord(w, edge.end_tile);
        w.WriteU8(static_cast<uint8_t>(edge.heading));
        w.WriteU8(static_cast<uint8_t>(edge.slope));
        w.WriteU16(edge.subtile_steps);
        w.WriteU32(edge.length_progress);
        w.WriteU32(edge.block_id.value);
        w.WriteU8(static_cast<uint8_t>(edge.signal_kind));
        w.WriteU8(static_cast<uint8_t>(edge.signal_aspect));
        w.WriteU32(edge.reserved_by.value);
        w.WriteBool(edge.active);
    }
}

bool TrackNetwork::Deserialize(BinaryReader& r) {
    uint64_t topo_version = 0;
    uint32_t node_count = 0;
    if (!r.ReadU64(topo_version) || !r.ReadU32(node_count)) {
        return false;
    }
    if (static_cast<size_t>(node_count) > r.Remaining() / kMinTrackNodeBytes) {
        return false;
    }

    std::vector<TrackNode> parsed_nodes;
    parsed_nodes.reserve(node_count);
    for (uint32_t i = 0; i < node_count; ++i) {
        TrackNode node{};
        if (!r.ReadU32(node.id.value) ||
            !ReadTileCoord(r, node.tile) ||
            !ReadSubTileCoord(r, node.sub_tile) ||
            !ReadEdgeIdList(r, node.outgoing_edges) ||
            !ReadEdgeIdList(r, node.incoming_edges) ||
            !r.ReadBool(node.is_junction) ||
            !r.ReadBool(node.is_depot) ||
            !r.ReadBool(node.active)) {
            return false;
        }
        parsed_nodes.push_back(std::move(node));
    }

    uint32_t edge_count = 0;
    if (!r.ReadU32(edge_count)) {
        return false;
    }
    if (static_cast<size_t>(edge_count) > r.Remaining() / kMinDirectedEdgeBytes) {
        return false;
    }

    std::vector<DirectedEdge> parsed_edges;
    parsed_edges.reserve(edge_count);
    for (uint32_t i = 0; i < edge_count; ++i) {
        DirectedEdge edge{};
        uint8_t heading_raw = 0;
        uint8_t slope_raw = 0;
        uint8_t signal_kind_raw = 0;
        uint8_t signal_aspect_raw = 0;

        if (!r.ReadU32(edge.id.value) ||
            !r.ReadU32(edge.from.value) ||
            !r.ReadU32(edge.to.value) ||
            !ReadTileCoord(r, edge.start_tile) ||
            !ReadTileCoord(r, edge.end_tile) ||
            !r.ReadU8(heading_raw) ||
            !r.ReadU8(slope_raw) ||
            !r.ReadU16(edge.subtile_steps) ||
            !r.ReadU32(edge.length_progress) ||
            !r.ReadU32(edge.block_id.value) ||
            !r.ReadU8(signal_kind_raw) ||
            !r.ReadU8(signal_aspect_raw) ||
            !r.ReadU32(edge.reserved_by.value) ||
            !r.ReadBool(edge.active)) {
            return false;
        }

        if (heading_raw >= static_cast<uint8_t>(Direction::Count) ||
            slope_raw > static_cast<uint8_t>(SlopeType::Down) ||
            signal_kind_raw > static_cast<uint8_t>(SignalKind::TwoWay) ||
            signal_aspect_raw > static_cast<uint8_t>(SignalAspect::Red)) {
            return false;
        }

        edge.heading = static_cast<Direction>(heading_raw);
        edge.slope = static_cast<SlopeType>(slope_raw);
        edge.signal_kind = static_cast<SignalKind>(signal_kind_raw);
        edge.signal_aspect = static_cast<SignalAspect>(signal_aspect_raw);

        parsed_edges.push_back(edge);
    }

    if (!r.Ok()) {
        return false;
    }

    topology_version_ = topo_version;
    nodes_ = std::move(parsed_nodes);
    edges_ = std::move(parsed_edges);
    return true;
}

}  // namespace ttd3d::sim
