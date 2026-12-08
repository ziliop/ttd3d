#include <catch2/catch_test_macros.hpp>

#include "sim_core/Physics/SignalPathfinder.hpp"
#include "sim_core/TrackNetwork.hpp"
#include "sim_core/TtdConstants.hpp"
#include "sim_core/Types.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

using namespace ttd3d::sim;

namespace {

SubTileCoord CenterOf(TileCoord tile) noexcept {
    return SubTileCoord{
        tile.x * TILE_SIZE + TILE_SIZE / 2,
        tile.y * TILE_SIZE + TILE_SIZE / 2,
        static_cast<int32_t>(tile.z) * TILE_HEIGHT,
    };
}

}  // namespace

TEST_CASE("TrackNetwork node/edge creation, bidirectional pairs, length_progress, removal, and TopologyVersion",
          "[track]") {
    TrackNetwork net;
    REQUIRE(net.NodeCount() == 0u);
    REQUIRE(net.EdgeCount() == 0u);
    REQUIRE(net.TopologyVersion() == 0u);

    const TileCoord t0{0, 0, 0};
    const TileCoord t1{1, 0, 0};
    const TileCoord t2{2, 1, 1};

    const NodeId n0 = net.AddNode(t0, CenterOf(t0), false);
    const uint64_t v_after_n0 = net.TopologyVersion();
    REQUIRE(v_after_n0 == 1u);

    // FindOrAddNode reuses existing active node with identical sub_tile
    const NodeId n0_again = net.FindOrAddNode(t0, CenterOf(t0), true);
    REQUIRE(n0_again == n0);
    REQUIRE(net.NodeCount() == 1u);
    REQUIRE(net.TopologyVersion() == v_after_n0);
    REQUIRE_FALSE(net.GetNode(n0).is_depot);

    // FindOrAddNode creates new node for distinct sub_tile
    const NodeId n1 = net.FindOrAddNode(t1, CenterOf(t1), true);
    REQUIRE(n1 != n0);
    REQUIRE(net.GetNode(n1).is_depot);
    REQUIRE(net.TopologyVersion() == 2u);

    const NodeId n2 = net.AddNode(t2, CenterOf(t2), false);
    REQUIRE(net.TopologyVersion() == 3u);

    // Invalid node endpoints rejected without mutating topology version
    const EdgeId invalid_edge = net.AddDirectedEdge(n0, NodeId::Invalid(), Direction::E);
    REQUIRE_FALSE(invalid_edge.IsValid());
    REQUIRE(net.TopologyVersion() == 3u);

    // Bidirectional pair: axial direction (E -> W), Up <-> Down slope
    const auto [e01, e10] = net.AddBidirectionalEdgePair(n0, n1, Direction::E, SlopeType::Up, 16u);
    REQUIRE(e01.IsValid());
    REQUIRE(e10.IsValid());
    REQUIRE(net.TopologyVersion() == 5u);

    const DirectedEdge& fwd = net.GetEdge(e01);
    const DirectedEdge& rev = net.GetEdge(e10);
    REQUIRE(fwd.heading == Direction::E);
    REQUIRE(rev.heading == Direction::W);
    REQUIRE(fwd.slope == SlopeType::Up);
    REQUIRE(rev.slope == SlopeType::Down);
    REQUIRE(fwd.length_progress == 16u * TILE_AXIAL_DISTANCE);
    REQUIRE(rev.length_progress == 16u * TILE_AXIAL_DISTANCE);
    REQUIRE(net.FindReverseEdge(e01) == e10);
    REQUIRE(net.FindReverseEdge(e10) == e01);

    // Non-diagonal corner direction uses TILE_CORNER_DISTANCE (128)
    const auto [e12, e21] = net.AddBidirectionalEdgePair(n1, n2, Direction::SE, SlopeType::Flat, 12u);
    REQUIRE(e12.IsValid());
    REQUIRE(e21.IsValid());
    REQUIRE(net.GetEdge(e12).heading == Direction::SE);
    REQUIRE(net.GetEdge(e21).heading == Direction::NW);
    REQUIRE(net.GetEdge(e12).length_progress == 12u * TILE_CORNER_DISTANCE);
    REQUIRE(net.GetEdge(e21).length_progress == 12u * TILE_CORNER_DISTANCE);

    // n1 now has 2 outgoing and 2 incoming edges -> junction flag set
    REQUIRE(net.GetNode(n1).is_junction);
    REQUIRE_FALSE(net.GetNode(n0).is_junction);

    // Signal placement & clearing updates TopologyVersion and resets aspect to Green when None
    const uint64_t v_before_sig = net.TopologyVersion();
    REQUIRE(net.SetSignal(e01, SignalKind::OneWay));
    REQUIRE(net.GetEdge(e01).signal_kind == SignalKind::OneWay);
    REQUIRE(net.TopologyVersion() == v_before_sig + 1u);

    net.SetSignalAspect(e01, SignalAspect::Red);
    REQUIRE(net.GetEdge(e01).signal_aspect == SignalAspect::Red);
    REQUIRE(net.SetSignal(e01, SignalKind::None));
    REQUIRE(net.GetEdge(e01).signal_kind == SignalKind::None);
    REQUIRE(net.GetEdge(e01).signal_aspect == SignalAspect::Green);

    // RemoveEdge updates adjacency, FindReverseEdge, junction flag, and TopologyVersion
    const uint64_t v_before_remove = net.TopologyVersion();
    REQUIRE(net.RemoveEdge(e12));
    REQUIRE(net.TopologyVersion() == v_before_remove + 1u);
    REQUIRE_FALSE(net.GetEdge(e12).active);
    REQUIRE_FALSE(net.FindReverseEdge(e21).IsValid());
    REQUIRE_FALSE(net.RemoveEdge(e12));  // idempotent false on already-removed edge

    REQUIRE(net.RemoveEdge(e21));
    REQUIRE_FALSE(net.GetNode(n1).is_junction);
}

TEST_CASE("TrackNetwork Serialize/Deserialize round-trip and malformed rejection", "[track]") {
    TrackNetwork net;
    const NodeId n0 = net.AddNode(TileCoord{0, 0, 0}, CenterOf(TileCoord{0, 0, 0}), false);
    const NodeId n1 = net.AddNode(TileCoord{1, 0, 0}, CenterOf(TileCoord{1, 0, 0}), false);
    const auto [e01, e10] = net.AddBidirectionalEdgePair(n0, n1, Direction::E, SlopeType::Down, 16u);
    REQUIRE(net.SetSignal(e01, SignalKind::TwoWay));
    net.SetSignalAspect(e01, SignalAspect::Red);
    net.SetBlockId(e01, BlockId{7});
    net.SetReservedBy(e01, TrainId{3});

    std::vector<uint8_t> bytes;
    BinaryWriter w(bytes);
    net.Serialize(w);

    TrackNetwork loaded;
    BinaryReader r(bytes);
    REQUIRE(loaded.Deserialize(r));
    REQUIRE(r.Ok());
    REQUIRE(r.Remaining() == 0u);
    REQUIRE(loaded.TopologyVersion() == net.TopologyVersion());
    REQUIRE(loaded.NodeCount() == net.NodeCount());
    REQUIRE(loaded.EdgeCount() == net.EdgeCount());
    REQUIRE(loaded.GetEdge(e01).signal_kind == SignalKind::TwoWay);
    REQUIRE(loaded.GetEdge(e01).signal_aspect == SignalAspect::Red);
    REQUIRE(loaded.GetEdge(e01).slope == SlopeType::Down);
    REQUIRE(loaded.GetEdge(e01).block_id == BlockId{7});
    REQUIRE(loaded.GetEdge(e01).reserved_by == TrainId{3});
    REQUIRE(loaded.FindReverseEdge(e01) == e10);

    // Malformed: truncated bytes should fail without mutating loaded
    const uint64_t expected_topo = loaded.TopologyVersion();
    const size_t expected_edges = loaded.EdgeCount();
    std::vector<uint8_t> truncated(bytes.begin(), bytes.begin() + bytes.size() / 2);
    BinaryReader r_trunc(truncated);
    REQUIRE_FALSE(loaded.Deserialize(r_trunc));
    REQUIRE(loaded.TopologyVersion() == expected_topo);
    REQUIRE(loaded.EdgeCount() == expected_edges);

    // Malformed: absurd node_count exceeding remaining bytes
    std::vector<uint8_t> bad_count;
    BinaryWriter w_bad(bad_count);
    w_bad.WriteU64(1u);
    w_bad.WriteU32(0xFFFFFFFFu);
    BinaryReader r_bad(bad_count);
    REQUIRE_FALSE(loaded.Deserialize(r_bad));
    REQUIRE(loaded.TopologyVersion() == expected_topo);
}

TEST_CASE("SignalPathfinder RebuildBlocks partitioning, depot split, and junction merge", "[signals]") {
    TrackNetwork net;
    // Build a Y-shaped track:
    //   n0 <-> n1 (junction) <-> n2 <-> n3 (depot) <-> n4
    //                 |
    //                 v
    //                n5
    const NodeId n0 = net.AddNode(TileCoord{0, 0, 0}, CenterOf(TileCoord{0, 0, 0}), false);
    const NodeId n1 = net.AddNode(TileCoord{1, 0, 0}, CenterOf(TileCoord{1, 0, 0}), false);
    const NodeId n2 = net.AddNode(TileCoord{2, 0, 0}, CenterOf(TileCoord{2, 0, 0}), false);
    const NodeId n3 = net.AddNode(TileCoord{3, 0, 0}, CenterOf(TileCoord{3, 0, 0}), true);  // depot
    const NodeId n4 = net.AddNode(TileCoord{4, 0, 0}, CenterOf(TileCoord{4, 0, 0}), false);
    const NodeId n5 = net.AddNode(TileCoord{1, 1, 0}, CenterOf(TileCoord{1, 1, 0}), false);

    const auto [e01, e10] = net.AddBidirectionalEdgePair(n0, n1, Direction::E);
    const auto [e12, e21] = net.AddBidirectionalEdgePair(n1, n2, Direction::E);
    const auto [e23, e32] = net.AddBidirectionalEdgePair(n2, n3, Direction::E);
    const auto [e34, e43] = net.AddBidirectionalEdgePair(n3, n4, Direction::E);
    const auto [e15, e51] = net.AddBidirectionalEdgePair(n1, n5, Direction::S);

    SignalPathfinder pf;
    PathfinderScratch scratch;

    // Without signals, non-depot junction n1 merges {0<->1, 1<->2, 2<->3, 1<->5} into one block,
    // while depot n3 separates {3<->4} into a second block.
    pf.RebuildBlocks(net, scratch);
    REQUIRE(pf.Blocks().size() == 2u);

    const BlockId b_main = net.GetEdge(e01).block_id;
    REQUIRE(b_main.IsValid());
    REQUIRE(net.GetEdge(e10).block_id == b_main);
    REQUIRE(net.GetEdge(e12).block_id == b_main);
    REQUIRE(net.GetEdge(e21).block_id == b_main);
    REQUIRE(net.GetEdge(e23).block_id == b_main);
    REQUIRE(net.GetEdge(e32).block_id == b_main);
    REQUIRE(net.GetEdge(e15).block_id == b_main);
    REQUIRE(net.GetEdge(e51).block_id == b_main);

    const BlockId b_depot_branch = net.GetEdge(e34).block_id;
    REQUIRE(b_depot_branch.IsValid());
    REQUIRE(b_depot_branch != b_main);
    REQUIRE(net.GetEdge(e43).block_id == b_depot_branch);

    // Place a signal at n1 guarding entry into e12: splits {e12, e21, e23, e32} from {e01, e10, e15, e51}
    REQUIRE(net.SetSignal(e12, SignalKind::OneWay));
    pf.RebuildBlocks(net, scratch);
    REQUIRE(pf.Blocks().size() == 3u);

    const BlockId b_left = net.GetEdge(e01).block_id;
    const BlockId b_mid = net.GetEdge(e12).block_id;
    const BlockId b_right = net.GetEdge(e34).block_id;

    REQUIRE(net.GetEdge(e10).block_id == b_left);
    REQUIRE(net.GetEdge(e15).block_id == b_left);
    REQUIRE(net.GetEdge(e51).block_id == b_left);

    // Reverse twin e21 shares the same block as e12
    REQUIRE(net.GetEdge(e21).block_id == b_mid);
    REQUIRE(net.GetEdge(e23).block_id == b_mid);
    REQUIRE(net.GetEdge(e32).block_id == b_mid);

    REQUIRE(b_left != b_mid);
    REQUIRE(b_mid != b_right);
    REQUIRE(b_left != b_right);

    // entry_signals of b_mid contains e12
    const SignalBlock& mid_block = pf.Blocks()[b_mid.value];
    REQUIRE(std::find(mid_block.entry_signals.begin(), mid_block.entry_signals.end(), e12) !=
            mid_block.entry_signals.end());
}

TEST_CASE("SignalPathfinder occupancy, aspects, and one-way vs two-way CanEnterEdge gating",
          "[signals]") {
    TrackNetwork net;
    // Line: n0 <-> n1 <-> n2 <-> n3
    const NodeId n0 = net.AddNode(TileCoord{0, 0, 0}, CenterOf(TileCoord{0, 0, 0}));
    const NodeId n1 = net.AddNode(TileCoord{1, 0, 0}, CenterOf(TileCoord{1, 0, 0}));
    const NodeId n2 = net.AddNode(TileCoord{2, 0, 0}, CenterOf(TileCoord{2, 0, 0}));
    const NodeId n3 = net.AddNode(TileCoord{3, 0, 0}, CenterOf(TileCoord{3, 0, 0}));

    const auto [e01, e10] = net.AddBidirectionalEdgePair(n0, n1, Direction::E);
    const auto [e12, e21] = net.AddBidirectionalEdgePair(n1, n2, Direction::E);
    const auto [e23, e32] = net.AddBidirectionalEdgePair(n2, n3, Direction::E);

    // OneWay signal guarding e12 (facing East); TwoWay signal guarding e23 (facing East)
    REQUIRE(net.SetSignal(e12, SignalKind::OneWay));
    REQUIRE(net.SetSignal(e23, SignalKind::TwoWay));

    SignalPathfinder pf;
    PathfinderScratch scratch;
    pf.RebuildBlocks(net, scratch);

    // No trains -> all signals Green
    pf.ReevaluateSignals(net, {});
    REQUIRE(net.GetEdge(e12).signal_aspect == SignalAspect::Green);
    REQUIRE(net.GetEdge(e23).signal_aspect == SignalAspect::Green);

    // Facing direction through OneWay (e01 -> e12) is allowed when free
    REQUIRE(pf.CanEnterEdge(net, e01, e12, TrainId{0}, {}));
    // Facing direction through TwoWay (e12 -> e23) is allowed when free
    REQUIRE(pf.CanEnterEdge(net, e12, e23, TrainId{0}, {}));

    // Passing the back of a OneWay signal on to_rev (entering e21 when e12 is OneWay) -> rejected
    REQUIRE_FALSE(pf.CanEnterEdge(net, e32, e21, TrainId{0}, {}));
    // Passing the back of a OneWay signal on from_rev (leaving e21 -> e10 when e12 is OneWay) -> rejected
    REQUIRE_FALSE(pf.CanEnterEdge(net, e21, e10, TrainId{0}, {}));

    // Passing the back of a TwoWay signal on to_rev (entering e32 when e23 is TwoWay) -> allowed if free
    REQUIRE(pf.CanEnterEdge(net, EdgeId::Invalid(), e32, TrainId{0}, {}));

    // Disconnected edge transition rejected
    REQUIRE_FALSE(pf.CanEnterEdge(net, e01, e23, TrainId{0}, {}));

    // Train 1 occupies block of e23 (via e23)
    const EdgeId t1_occ[1] = {e23};
    const TrainOccupancySpan occ_train1[1] = {
        TrainOccupancySpan{TrainId{1}, e23, t1_occ},
    };
    pf.ReevaluateSignals(net, occ_train1);

    REQUIRE(net.GetEdge(e12).signal_aspect == SignalAspect::Green);
    REQUIRE(net.GetEdge(e23).signal_aspect == SignalAspect::Red);

    // Train 0 cannot enter e23 while Train 1 occupies its block
    REQUIRE_FALSE(pf.CanEnterEdge(net, e12, e23, TrainId{0}, occ_train1));
    // Train 1 self-occupancy in the same block is permitted if Train 1 is the only occupant
    REQUIRE(pf.CanEnterEdge(net, e12, e23, TrainId{1}, occ_train1));
    // Empty trains span falls back to block.occupied
    REQUIRE_FALSE(pf.CanEnterEdge(net, e12, e23, TrainId{0}, {}));

    // Train 1 leaves block -> signal returns to Green and Train 0 can enter
    pf.ReevaluateSignals(net, {});
    REQUIRE(net.GetEdge(e23).signal_aspect == SignalAspect::Green);
    REQUIRE(pf.CanEnterEdge(net, e12, e23, TrainId{0}, {}));
}

TEST_CASE("SignalPathfinder FindPath shortest path, one-way restriction, and scratch reuse",
          "[signals][pathfinder]") {
    TrackNetwork net;
    // Diamond with two routes from n0 to n3:
    //   Upper route: n0 -> n1 -> n3 (total 20 steps * 192 = 3840)
    //   Lower route: n0 -> n2 -> n3 (total 32 steps * 192 = 6144)
    const NodeId n0 = net.AddNode(TileCoord{0, 1, 0}, CenterOf(TileCoord{0, 1, 0}));
    const NodeId n1 = net.AddNode(TileCoord{1, 0, 0}, CenterOf(TileCoord{1, 0, 0}));
    const NodeId n2 = net.AddNode(TileCoord{1, 2, 0}, CenterOf(TileCoord{1, 2, 0}));
    const NodeId n3 = net.AddNode(TileCoord{2, 1, 0}, CenterOf(TileCoord{2, 1, 0}));

    const auto [e01, e10] = net.AddBidirectionalEdgePair(n0, n1, Direction::E, SlopeType::Flat, 10u);
    const auto [e13, e31] = net.AddBidirectionalEdgePair(n1, n3, Direction::E, SlopeType::Flat, 10u);
    const auto [e02, e20] = net.AddBidirectionalEdgePair(n0, n2, Direction::E, SlopeType::Flat, 16u);
    const auto [e23, e32] = net.AddBidirectionalEdgePair(n2, n3, Direction::E, SlopeType::Flat, 16u);

    SignalPathfinder pf;
    PathfinderScratch scratch;
    // Warm scratch beyond current graph size so reuse does not allocate/grow
    scratch.EnsureCapacity(32u, 64u);
    const size_t cap_g = scratch.g_score.capacity();
    const size_t cap_f = scratch.f_score.capacity();
    const size_t cap_heap = scratch.open_heap.capacity();

    pf.RebuildBlocks(net, scratch);

    std::vector<EdgeId> path;
    // 1) Shorter upper route is preferred
    REQUIRE(pf.FindPath(net, n0, n3, TrainId{0}, scratch, path));
    REQUIRE(path == std::vector<EdgeId>{e01, e13});

    // 2) Place a OneWay signal against the upper route (on e31 or e10):
    //    Put OneWay on e10 (facing n1 -> n0), so e01's reverse twin e10 has a OneWay signal -> n0->n1 is blocked!
    REQUIRE(net.SetSignal(e10, SignalKind::OneWay));
    pf.RebuildBlocks(net, scratch);

    REQUIRE(pf.FindPath(net, n0, n3, TrainId{0}, scratch, path));
    REQUIRE(path == std::vector<EdgeId>{e02, e23});

    // 3) Also block lower route with OneWay on e20 -> no valid forward path from n0 to n3
    REQUIRE(net.SetSignal(e20, SignalKind::OneWay));
    pf.RebuildBlocks(net, scratch);
    REQUIRE_FALSE(pf.FindPath(net, n0, n3, TrainId{0}, scratch, path));
    REQUIRE(path.empty());

    // 4) Reverse direction n3 -> n0 works through OneWay signals facing that way, and chooses shorter upper route
    REQUIRE(pf.FindPath(net, n3, n0, TrainId{0}, scratch, path));
    REQUIRE(path == std::vector<EdgeId>{e31, e10});

    // 5) start == goal succeeds with empty path
    REQUIRE(pf.FindPath(net, n0, n0, TrainId{0}, scratch, path));
    REQUIRE(path.empty());

    // Scratch capacities never grew beyond warmed size across repeated calls
    REQUIRE(scratch.g_score.capacity() == cap_g);
    REQUIRE(scratch.f_score.capacity() == cap_f);
    REQUIRE(scratch.open_heap.capacity() == cap_heap);

    // SignalPathfinder Serialize/Deserialize round-trip
    std::vector<uint8_t> bytes;
    BinaryWriter w(bytes);
    pf.Serialize(w);

    SignalPathfinder pf_loaded;
    BinaryReader r(bytes);
    REQUIRE(pf_loaded.Deserialize(r));
    REQUIRE(r.Ok());
    REQUIRE(r.Remaining() == 0u);
    REQUIRE(pf_loaded.Blocks().size() == pf.Blocks().size());
}

TEST_CASE("SignalPathfinder Two-Way signal boundary symmetry when placed on reverse edge",
          "[signals][regression]") {
    TrackNetwork net;
    // A <-> B <-> C (ab, ba, bc, cb)
    const NodeId a = net.AddNode(TileCoord{0, 0, 0}, CenterOf(TileCoord{0, 0, 0}));
    const NodeId b = net.AddNode(TileCoord{1, 0, 0}, CenterOf(TileCoord{1, 0, 0}));
    const NodeId c = net.AddNode(TileCoord{2, 0, 0}, CenterOf(TileCoord{2, 0, 0}));

    const auto [ab, ba] = net.AddBidirectionalEdgePair(a, b, Direction::E);
    const auto [bc, cb] = net.AddBidirectionalEdgePair(b, c, Direction::E);

    // Place TwoWay signal ONLY on reverse edge ba (none on bc)
    REQUIRE(net.SetSignal(ba, SignalKind::TwoWay));

    SignalPathfinder pf;
    PathfinderScratch scratch;
    pf.RebuildBlocks(net, scratch);
    REQUIRE(pf.Blocks().size() == 2u);
    REQUIRE(net.GetEdge(ab).block_id != net.GetEdge(bc).block_id);

    // Train 1 occupies bc -> Train 0 entering bc from ab must be blocked by TwoWay signal on ba
    const EdgeId t1_occ[1] = {bc};
    const TrainOccupancySpan occ[1] = {TrainOccupancySpan{TrainId{1}, bc, t1_occ}};
    pf.ReevaluateSignals(net, occ);
    REQUIRE_FALSE(pf.CanEnterEdge(net, ab, bc, TrainId{0}, occ));

    // Once bc is free, Train 0 can enter bc from ab
    pf.ReevaluateSignals(net, {});
    REQUIRE(pf.CanEnterEdge(net, ab, bc, TrainId{0}, {}));
}
