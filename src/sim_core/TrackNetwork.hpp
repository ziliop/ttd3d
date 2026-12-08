#pragma once

#include "sim_core/TtdConstants.hpp"
#include "sim_core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace ttd3d::sim {

enum class SlopeType : uint8_t {
    Flat = 0,
    Up = 1,
    Down = 2,
};

enum class SignalKind : uint8_t {
    None = 0,
    OneWay = 1,
    TwoWay = 2,
};

enum class SignalAspect : uint8_t {
    Green = 0,
    Red = 1,
};

struct TrackNode {
    NodeId id{};
    TileCoord tile{};
    SubTileCoord sub_tile{};
    std::vector<EdgeId> outgoing_edges{};
    std::vector<EdgeId> incoming_edges{};
    bool is_junction = false;
    bool is_depot = false;
    bool active = true;
};

struct DirectedEdge {
    EdgeId id{};
    NodeId from{};
    NodeId to{};
    TileCoord start_tile{};
    TileCoord end_tile{};
    Direction heading = Direction::N;
    SlopeType slope = SlopeType::Flat;
    uint16_t subtile_steps = static_cast<uint16_t>(TILE_SIZE);
    uint32_t length_progress = static_cast<uint32_t>(TILE_SIZE) * TILE_AXIAL_DISTANCE;
    BlockId block_id = BlockId::Invalid();
    SignalKind signal_kind = SignalKind::None;
    SignalAspect signal_aspect = SignalAspect::Green;
    TrainId reserved_by = TrainId::Invalid();
    bool active = true;
};

struct TrainOccupancySpan {
    TrainId train_id{};
    EdgeId current_edge{};
    std::span<const EdgeId> occupied_edges{};
};

class TrackNetwork;

class ISignalQuery {
public:
    virtual ~ISignalQuery() = default;

    [[nodiscard]] virtual bool CanEnterEdge(
        const TrackNetwork& network,
        EdgeId from_edge,
        EdgeId to_edge,
        TrainId train_id,
        std::span<const TrainOccupancySpan> trains) const = 0;
};

class TrackNetwork {
public:
    NodeId AddNode(TileCoord tile, SubTileCoord sub_tile, bool is_depot = false);
    NodeId FindOrAddNode(TileCoord tile, SubTileCoord sub_tile, bool is_depot = false);

    EdgeId AddDirectedEdge(
        NodeId from,
        NodeId to,
        Direction heading,
        SlopeType slope = SlopeType::Flat,
        uint16_t subtile_steps = static_cast<uint16_t>(TILE_SIZE));

    std::pair<EdgeId, EdgeId> AddBidirectionalEdgePair(
        NodeId a,
        NodeId b,
        Direction a_to_b_heading,
        SlopeType a_to_b_slope = SlopeType::Flat,
        uint16_t subtile_steps = static_cast<uint16_t>(TILE_SIZE));

    bool RemoveEdge(EdgeId edge_id);
    bool SetSignal(EdgeId edge_id, SignalKind kind);

    void SetBlockId(EdgeId edge_id, BlockId block_id);
    void SetSignalAspect(EdgeId edge_id, SignalAspect aspect);
    void SetReservedBy(EdgeId edge_id, TrainId train_id);

    [[nodiscard]] EdgeId FindReverseEdge(EdgeId edge_id) const noexcept;

    [[nodiscard]] const TrackNode& GetNode(NodeId id) const;
    [[nodiscard]] TrackNode& GetNode(NodeId id);
    [[nodiscard]] const DirectedEdge& GetEdge(EdgeId id) const;
    [[nodiscard]] DirectedEdge& GetEdge(EdgeId id);

    [[nodiscard]] const std::vector<TrackNode>& Nodes() const noexcept { return nodes_; }
    [[nodiscard]] const std::vector<DirectedEdge>& Edges() const noexcept { return edges_; }

    [[nodiscard]] size_t NodeCount() const noexcept { return nodes_.size(); }
    [[nodiscard]] size_t EdgeCount() const noexcept { return edges_.size(); }
    [[nodiscard]] uint64_t TopologyVersion() const noexcept { return topology_version_; }

    void Serialize(BinaryWriter& w) const;
    bool Deserialize(BinaryReader& r);

private:
    void UpdateNodeJunctionFlag(NodeId node_id) noexcept;

    std::vector<TrackNode> nodes_{};
    std::vector<DirectedEdge> edges_{};
    uint64_t topology_version_ = 0;
};

}  // namespace ttd3d::sim
