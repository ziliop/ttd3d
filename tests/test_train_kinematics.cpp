#include <catch2/catch_test_macros.hpp>

#include "sim_core/Physics/SignalPathfinder.hpp"
#include "sim_core/Physics/TrainKinematics.hpp"
#include "sim_core/TrackNetwork.hpp"
#include "sim_core/TtdConstants.hpp"
#include "sim_core/Types.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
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

TrainState MakeBasicTrain(EdgeId edge, Direction heading, uint16_t max_speed, uint16_t accel) {
    TrainState t{};
    t.id = TrainId{0};
    t.owner = CompanyId{0};
    t.active = true;
    t.stopped = false;
    t.braking = false;
    t.cur_speed = 0;
    t.max_speed = max_speed;
    t.tempmax = max_speed;
    t.subspeed = 0;
    t.vehicle_accel = accel;
    t.progress = 0;
    t.current_edge = edge;
    t.edge_progress = 0;
    t.total_head_distance = 0;
    t.heading = heading;
    t.occupied_edges = {edge};
    TrainCar car{};
    car.length_progress = 8u * TILE_AXIAL_DISTANCE;
    t.cars = {car};
    return t;
}

}  // namespace

TEST_CASE("ClassicV1Kinematics UpdateTrainSpeed stopped reset, Q8 subspeed, slopes, and tempmax",
          "[kinematics]") {
    TrackNetwork net;
    const NodeId n0 = net.AddNode(TileCoord{0, 0, 0}, CenterOf(TileCoord{0, 0, 0}));
    const NodeId n1 = net.AddNode(TileCoord{1, 0, 0}, CenterOf(TileCoord{1, 0, 0}));
    const NodeId n2 = net.AddNode(TileCoord{2, 0, 1}, CenterOf(TileCoord{2, 0, 1}));
    const NodeId n3 = net.AddNode(TileCoord{3, 0, 0}, CenterOf(TileCoord{3, 0, 0}));

    const EdgeId e_flat = net.AddDirectedEdge(n0, n1, Direction::E, SlopeType::Flat, 16u);
    const EdgeId e_up = net.AddDirectedEdge(n1, n2, Direction::E, SlopeType::Up, 16u);
    const EdgeId e_down = net.AddDirectedEdge(n2, n3, Direction::E, SlopeType::Down, 16u);

    ClassicV1Kinematics kin;
    const IKinematicsModel& model = kin;

    // 1) Stopped train resets speed, subspeed, and progress
    TrainState stopped = MakeBasicTrain(e_flat, Direction::E, 100u, 20u);
    stopped.stopped = true;
    stopped.cur_speed = 55u;
    stopped.subspeed = 123u;
    stopped.progress = 99u;
    model.UpdateTrainSpeed(stopped, net);
    REQUIRE(stopped.cur_speed == 0u);
    REQUIRE(stopped.subspeed == 0u);
    REQUIRE(stopped.progress == 0u);

    // 2) Q8 subspeed accumulation across ticks: accel = 20 * 2 = 40 per tick
    TrainState q8 = MakeBasicTrain(e_flat, Direction::E, 100u, 20u);
    for (int i = 0; i < 6; ++i) {
        model.UpdateTrainSpeed(q8, net);
        REQUIRE(q8.cur_speed == 0u);
    }
    REQUIRE(q8.subspeed == 240u);
    // 7th tick: 240 + 40 = 280 -> cur_speed = 1, subspeed = 24
    model.UpdateTrainSpeed(q8, net);
    REQUIRE(q8.cur_speed == 1u);
    REQUIRE(q8.subspeed == 24u);

    // 3) Braking uses vehicle_accel * -4
    TrainState brake = MakeBasicTrain(e_flat, Direction::E, 100u, 20u);
    brake.cur_speed = 10u;
    brake.subspeed = 0u;
    brake.braking = true;
    model.UpdateTrainSpeed(brake, net);
    // spd = 0 + (-80) = -80 -> subspeed = 176 (0xB0), spd >> 8 = -1 -> cur_speed = 9
    REQUIRE(brake.cur_speed == 9u);
    REQUIRE(brake.subspeed == 176u);

    // 4) Slope Up slowdown vs Flat vs Down speedup (vehicle_accel = 64)
    TrainState t_up = MakeBasicTrain(e_up, Direction::E, 200u, 64u);
    TrainState t_flat = MakeBasicTrain(e_flat, Direction::E, 200u, 64u);
    TrainState t_down = MakeBasicTrain(e_down, Direction::E, 200u, 64u);
    for (int i = 0; i < 4; ++i) {
        model.UpdateTrainSpeed(t_up, net);
        model.UpdateTrainSpeed(t_flat, net);
        model.UpdateTrainSpeed(t_down, net);
    }
    REQUIRE(t_up.cur_speed == 1u);
    REQUIRE(t_flat.cur_speed == 2u);
    REQUIRE(t_down.cur_speed == 3u);

    // 5) tempmax overspeed gradual deceleration
    TrainState over = MakeBasicTrain(e_flat, Direction::E, 100u, 10u);
    over.cur_speed = 150u;
    model.UpdateTrainSpeed(over, net);
    // tempmax = max(150 - 15 - 1, 100) = 134; cur_speed clamps to tempmax (not 100!)
    REQUIRE(over.tempmax == 134u);
    REQUIRE(over.cur_speed == 134u);
    for (int i = 0; i < 20; ++i) {
        model.UpdateTrainSpeed(over, net);
    }
    REQUIRE(over.tempmax == 100u);
    REQUIRE(over.cur_speed == 100u);
}

TEST_CASE("ClassicV1Kinematics AdvanceTrainPosition sub-tile steps, route transitions, signals, dead-end, and tail trimming",
          "[kinematics]") {
    TrackNetwork net;
    // Short edges of 4 sub-tile steps each so tail trimming and transitions are easily observed:
    // n0 --(E,4)--> n1 --(NE,4)--> n2 --(E,4)--> n3 --(E,4)--> n4
    const NodeId n0 = net.AddNode(TileCoord{0, 1, 0}, SubTileCoord{0, 16, 0});
    const NodeId n1 = net.AddNode(TileCoord{1, 1, 0}, SubTileCoord{4, 16, 0});
    const NodeId n2 = net.AddNode(TileCoord{2, 0, 0}, SubTileCoord{8, 12, 0});
    const NodeId n3 = net.AddNode(TileCoord{3, 0, 0}, SubTileCoord{12, 12, 0});
    const NodeId n4 = net.AddNode(TileCoord{4, 0, 0}, SubTileCoord{16, 12, 0});

    const EdgeId e01 = net.AddDirectedEdge(n0, n1, Direction::E, SlopeType::Flat, 4u);
    const EdgeId e12 = net.AddDirectedEdge(n1, n2, Direction::NE, SlopeType::Flat, 4u);
    const EdgeId e23 = net.AddDirectedEdge(n2, n3, Direction::E, SlopeType::Flat, 4u);
    const EdgeId e34 = net.AddDirectedEdge(n3, n4, Direction::E, SlopeType::Flat, 4u);
    // Alternate branch from n1 to test planned_route selection
    const NodeId n_alt = net.AddNode(TileCoord{1, 2, 0}, SubTileCoord{4, 20, 0});
    const EdgeId e1_alt = net.AddDirectedEdge(n1, n_alt, Direction::S, SlopeType::Flat, 4u);
    (void)e1_alt;

    // Place a OneWay signal guarding e23
    REQUIRE(net.SetSignal(e23, SignalKind::OneWay));

    SignalPathfinder pf;
    PathfinderScratch scratch;
    pf.RebuildBlocks(net, scratch);

    ClassicV1Kinematics kin;

    // Case A: Axial step (192) & corner step (128), planned_route, and tail trimming
    TrainState train = MakeBasicTrain(e01, Direction::E, 512u, 100u);
    train.sub_tile = net.GetNode(n0).sub_tile;
    train.cars[0].length_progress = 6u * TILE_AXIAL_DISTANCE;  // 1152 progress (< 2 edges of length 768 + 512)
    train.planned_route = {e12, e23, e34};
    train.planned_route_index = 0u;

    // cur_speed = 256 -> advance_speed = (256 * 3) / 4 = 192 (exact 1 axial step)
    train.cur_speed = 256u;
    REQUIRE(kin.AdvanceTrainPosition(train, net, &pf, {}) == AdvanceStatus::Moving);
    REQUIRE(train.edge_progress == TILE_AXIAL_DISTANCE);
    REQUIRE(train.total_head_distance == TILE_AXIAL_DISTANCE);
    REQUIRE(train.sub_tile == SubTileCoord{1, 16, 0});
    REQUIRE(train.progress == 0u);

    // Advance 3 more ticks to reach end of e01 (edge_progress = 4 * 192 = 768)
    for (int i = 0; i < 3; ++i) {
        REQUIRE(kin.AdvanceTrainPosition(train, net, &pf, {}) == AdvanceStatus::Moving);
    }
    REQUIRE(train.current_edge == e01);
    REQUIRE(train.edge_progress == 4u * TILE_AXIAL_DISTANCE);
    REQUIRE(train.sub_tile == SubTileCoord{4, 16, 0});

    // Next tick transitions onto planned_route[0] == e12 (Direction::NE, step_dist = 128)
    // With advance_speed = 192, after transitioning to e12 it advances 1 corner step (128) leaving progress = 64
    REQUIRE(kin.AdvanceTrainPosition(train, net, &pf, {}) == AdvanceStatus::Moving);
    REQUIRE(train.current_edge == e12);
    REQUIRE(train.heading == Direction::NE);
    REQUIRE(train.planned_route_index == 1u);
    REQUIRE(train.edge_progress == TILE_CORNER_DISTANCE);
    REQUIRE(train.progress == 64u);
    REQUIRE(train.sub_tile == SubTileCoord{5, 15, 0});  // n1(4,16) + NE(1,-1)

    // Case B: BlockedBySignal when another train occupies e23's block
    const EdgeId blocker_occ[1] = {e34};  // e34 is in same block as e23 (no signal between them)
    const TrainOccupancySpan occ[1] = {TrainOccupancySpan{TrainId{9}, e34, blocker_occ}};
    pf.ReevaluateSignals(net, occ);

    // Advance until reaching end of e12 and attempting to enter e23
    AdvanceStatus st = AdvanceStatus::Moving;
    for (int i = 0; i < 10 && st == AdvanceStatus::Moving; ++i) {
        st = kin.AdvanceTrainPosition(train, net, &pf, occ);
    }
    REQUIRE(st == AdvanceStatus::BlockedBySignal);
    REQUIRE(train.current_edge == e12);
    REQUIRE(train.cur_speed == 0u);
    REQUIRE(train.progress == 0u);
    REQUIRE(train.braking);

    // Case C: Clear signal -> resumes, enters e23 -> e34, trims old tail edges, then hits dead-end at n4
    pf.ReevaluateSignals(net, {});
    train.braking = false;
    train.cur_speed = 256u;

    st = AdvanceStatus::Moving;
    for (int i = 0; i < 30 && st == AdvanceStatus::Moving; ++i) {
        st = kin.AdvanceTrainPosition(train, net, &pf, {});
    }
    REQUIRE(st == AdvanceStatus::ReachedDeadEnd);
    REQUIRE(train.current_edge == e34);
    REQUIRE(train.cur_speed == 0u);
    REQUIRE(train.progress == 0u);
    // Tail trimming removed earlier edges (e01, e12) once head distance exceeded train length (1152)
    REQUIRE(train.occupied_edges.size() <= 2u);
    REQUIRE(train.occupied_edges.back() == e34);
    REQUIRE(std::find(train.occupied_edges.begin(), train.occupied_edges.end(), e01) ==
            train.occupied_edges.end());
}

TEST_CASE("ClassicV1Kinematics SampleCars follows multi-edge turns without cutting corners and interpolates alpha continuously",
          "[kinematics]") {
    TrackNetwork net;
    // L-shaped track:
    //   n0 (tile 0,0 -> sub 8,8) --E(16 steps, len=3072)--> n1 (tile 1,0 -> sub 24,8)
    //                                                             |
    //                                                        S(16 steps, len=3072)
    //                                                             v
    //                                                       n2 (tile 1,1 -> sub 24,24)
    const NodeId n0 = net.AddNode(TileCoord{0, 0, 0}, CenterOf(TileCoord{0, 0, 0}));
    const NodeId n1 = net.AddNode(TileCoord{1, 0, 0}, CenterOf(TileCoord{1, 0, 0}));
    const NodeId n2 = net.AddNode(TileCoord{1, 1, 0}, CenterOf(TileCoord{1, 1, 0}));

    const EdgeId e01 = net.AddDirectedEdge(n0, n1, Direction::E, SlopeType::Flat, 16u);
    const EdgeId e12 = net.AddDirectedEdge(n1, n2, Direction::S, SlopeType::Flat, 16u);

    ClassicV1Kinematics kin;
    TrainState train = MakeBasicTrain(e12, Direction::S, 256u, 50u);
    train.cars.resize(2u);
    train.cars[0].length_progress = 8u * TILE_AXIAL_DISTANCE;  // 1536
    train.cars[1].length_progress = 8u * TILE_AXIAL_DISTANCE;  // 1536

    // Head is halfway down e12 (edge_progress = 768 = 4 sub-tiles South of n1)
    train.occupied_edges = {e01, e12};
    train.current_edge = e12;
    train.heading = Direction::S;
    train.edge_progress = 4u * TILE_AXIAL_DISTANCE;            // 768
    train.total_head_distance = 20u * TILE_AXIAL_DISTANCE;     // 3840
    train.sub_tile = SubTileCoord{24, 12, 0};
    train.cur_speed = 128u;                                    // advance_speed = 96

    std::vector<CarSample> samples;
    kin.SampleCars(train, net, 0.0, samples);
    REQUIRE(samples.size() == 2u);

    // Car 0 is on e12 (heading S, sub_tile = {24, 12, 0})
    REQUIRE(samples[0].heading == Direction::S);
    REQUIRE(samples[0].sub_tile == SubTileCoord{24, 12, 0});
    REQUIRE(samples[0].distance_along_track == 3840u);

    // Car 1 is 1536 units behind head: 768 into e12 -> 768 before end of e01 -> 2304 along e01 (12 sub-tiles East of n0)
    // Must stay on e01 (y == 8, x == 20, heading E) and NOT cut diagonally across the corner!
    REQUIRE(samples[1].heading == Direction::E);
    REQUIRE(samples[1].sub_tile == SubTileCoord{20, 8, 0});
    REQUIRE(samples[1].distance_along_track == 3840u - 1536u);

    // Continuous alpha interpolation across sub-tick steps AND tick rollover (alpha=0.99 -> step -> alpha=0.0)
    train.max_speed = 128u;
    train.cur_speed = 128u;  // advance_speed = 96 (< step_dist 192, so progress accumulates)
    train.progress = 0u;

    uint32_t prev_dist = 0u;
    for (int tick = 0; tick < 6; ++tick) {
        const double alphas[4] = {0.0, 0.25, 0.5, 0.99};
        for (double a : alphas) {
            kin.SampleCars(train, net, a, samples);
            REQUIRE(samples[0].distance_along_track >= prev_dist);
            prev_dist = samples[0].distance_along_track;
        }
        kin.UpdateTrainSpeed(train, net);
        REQUIRE(kin.AdvanceTrainPosition(train, net, nullptr, {}) == AdvanceStatus::Moving);
        kin.SampleCars(train, net, 0.0, samples);
        REQUIRE(samples[0].distance_along_track >= prev_dist);
        prev_dist = samples[0].distance_along_track;
    }

    // Non-finite alpha safety
    kin.SampleCars(train, net, std::numeric_limits<double>::quiet_NaN(), samples);
    REQUIRE(samples.size() == 2u);

    // TrainState Serialize/Deserialize round-trip
    std::vector<uint8_t> bytes;
    BinaryWriter w(bytes);
    train.Serialize(w);
    TrainState loaded;
    BinaryReader r(bytes);
    REQUIRE(loaded.Deserialize(r));
    REQUIRE(r.Ok());
    REQUIRE(r.Remaining() == 0u);
    REQUIRE(loaded == train);
}
