#include <catch2/catch_test_macros.hpp>

#include "sim_core/CommandQueue.hpp"
#include "sim_core/SimulationEngine.hpp"
#include "sim_core/TtdConstants.hpp"
#include "sim_core/Types.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

using namespace ttd3d::sim;

namespace {

SimCommand MakeBuildTrackCmd(int64_t tick, TileCoord a, TileCoord b, Direction dir, bool bidir = true) {
    SimCommand cmd{};
    cmd.execute_tick = tick;
    cmd.company = CompanyId{0};
    cmd.type = CommandType::BuildTrackEdge;
    cmd.tile_a = a;
    cmd.tile_b = b;
    cmd.direction = dir;
    cmd.param1 = static_cast<uint16_t>(TILE_SIZE);
    cmd.flag = bidir;
    return cmd;
}

SimCommand MakePlaceSignalCmd(int64_t tick, EdgeId edge, SignalKind kind) {
    SimCommand cmd{};
    cmd.execute_tick = tick;
    cmd.company = CompanyId{0};
    cmd.type = CommandType::PlaceSignal;
    cmd.edge_id = edge;
    cmd.signal_kind = static_cast<uint8_t>(kind);
    return cmd;
}

SimCommand MakeBuildStationCmd(
    int64_t tick, CompanyId company, TownId town, TileCoord tile, uint16_t radius = 4u) {
    SimCommand cmd{};
    cmd.execute_tick = tick;
    cmd.company = company;
    cmd.type = CommandType::BuildStation;
    cmd.town_id = town;
    cmd.tile_a = tile;
    cmd.param1 = radius;
    cmd.amount = 0;  // accept all classic cargos
    return cmd;
}

void SetupDeterministicScenario(SimulationEngine& engine) {
    const CompanyId comp = engine.AddCompany(100000LL, 100000LL, 500000LL);
    const TownId town = engine.AddTown(TileCoord{0, 0, 0}, 1000u);
    (void)engine.AddIndustry(TileCoord{0, 0, 0}, CargoTypeId{1}, 64u);  // Coal

    // Tick 0: Borrow loan (+25000 -> rounds to +20000), build 4 bidirectional track segments (0,0)<->(4,0)
    SimCommand borrow{};
    borrow.execute_tick = 0;
    borrow.company = comp;
    borrow.type = CommandType::BorrowRepayLoan;
    borrow.amount = 25000LL;
    engine.EnqueueCommand(borrow);

    engine.EnqueueCommand(MakeBuildTrackCmd(0, TileCoord{0, 0, 0}, TileCoord{1, 0, 0}, Direction::E, true));  // e0, e1
    engine.EnqueueCommand(MakeBuildTrackCmd(0, TileCoord{1, 0, 0}, TileCoord{2, 0, 0}, Direction::E, true));  // e2, e3
    engine.EnqueueCommand(MakeBuildTrackCmd(0, TileCoord{2, 0, 0}, TileCoord{3, 0, 0}, Direction::E, true));  // e4, e5
    engine.EnqueueCommand(MakeBuildTrackCmd(0, TileCoord{3, 0, 0}, TileCoord{4, 0, 0}, Direction::E, true));  // e6, e7

    // Place TwoWay signal on e4 (2->3) so blocks are {e0,e1,e2,e3} and {e4,e5,e6,e7}
    engine.EnqueueCommand(MakePlaceSignalCmd(0, EdgeId{4}, SignalKind::TwoWay));

    // Build Station 0 at (0,0) (catches industry) and Station 1 at (4,0) with radius 2 (outside industry catchment)
    engine.EnqueueCommand(MakeBuildStationCmd(0, comp, town, TileCoord{0, 0, 0}, 4u));
    engine.EnqueueCommand(MakeBuildStationCmd(0, comp, town, TileCoord{4, 0, 0}, 2u));

    // Tick 260 (just after industry production at tick 256): Buy Train 0 at e0 with orders Station 0 -> Station 1
    SimCommand buy_t0{};
    buy_t0.execute_tick = 260;
    buy_t0.company = comp;
    buy_t0.type = CommandType::BuyTrain;
    buy_t0.edge_id = EdgeId{0};
    buy_t0.cargo_type = CargoTypeId{1};
    buy_t0.num_cars = 2u;
    buy_t0.car_capacity = 40u;
    buy_t0.max_speed = 120u;
    buy_t0.vehicle_accel = 40u;
    buy_t0.orders = {
        OrderEntry{StationId{0}, true, true},
        OrderEntry{StationId{1}, true, true},
    };
    engine.EnqueueCommand(buy_t0);

    // Tick 265: Repay 10000 of loan
    SimCommand repay{};
    repay.execute_tick = 265;
    repay.company = comp;
    repay.type = CommandType::BorrowRepayLoan;
    repay.amount = -15000LL;
    engine.EnqueueCommand(repay);
}

}  // namespace

TEST_CASE("CommandQueue ordering, DrainForTick, and Serialize/Deserialize", "[simulation][commands]") {
    CommandQueue q;
    REQUIRE(q.PendingCount() == 0u);
    REQUIRE(q.NextSequenceId() == 0u);

    SimCommand c_tick5_a{};
    c_tick5_a.execute_tick = 5;
    c_tick5_a.type = CommandType::StartStopTrain;
    c_tick5_a.param1 = 10u;

    SimCommand c_tick2{};
    c_tick2.execute_tick = 2;
    c_tick2.type = CommandType::BorrowRepayLoan;
    c_tick2.amount = 10000LL;

    SimCommand c_tick5_b{};
    c_tick5_b.execute_tick = 5;
    c_tick5_b.type = CommandType::PlaceSignal;
    c_tick5_b.param1 = 20u;

    SimCommand c_tick10{};
    c_tick10.execute_tick = 10;
    c_tick10.type = CommandType::SetTrainOrders;
    c_tick10.orders = {OrderEntry{StationId{1}, true, false}};

    const uint32_t s0 = q.Enqueue(c_tick5_a);
    const uint32_t s1 = q.Enqueue(c_tick2);
    const uint32_t s2 = q.Enqueue(c_tick5_b);
    const uint32_t s3 = q.Enqueue(c_tick10);
    REQUIRE(s0 == 0u);
    REQUIRE(s1 == 1u);
    REQUIRE(s2 == 2u);
    REQUIRE(s3 == 3u);
    REQUIRE(q.PendingCount() == 4u);
    REQUIRE(q.NextSequenceId() == 4u);

    // Serialize / Deserialize round-trip before draining
    std::vector<uint8_t> bytes;
    BinaryWriter w(bytes);
    q.Serialize(w);

    CommandQueue restored;
    BinaryReader r(bytes);
    REQUIRE(restored.Deserialize(r));
    REQUIRE(r.Ok());
    REQUIRE(r.Remaining() == 0u);
    REQUIRE(restored.PendingCount() == 4u);
    REQUIRE(restored.NextSequenceId() == 4u);

    // Malformed rejection preserves existing state
    std::vector<uint8_t> truncated(bytes.begin(), bytes.begin() + 12);
    BinaryReader r_trunc(truncated);
    REQUIRE_FALSE(restored.Deserialize(r_trunc));
    REQUIRE(restored.PendingCount() == 4u);

    std::vector<SimCommand> drained;
    drained.reserve(16u);
    const size_t cap_before = drained.capacity();

    restored.DrainForTick(5, drained);
    REQUIRE(drained.capacity() == cap_before);
    REQUIRE(drained.size() == 3u);
    REQUIRE(drained[0].execute_tick == 2);
    REQUIRE(drained[0].sequence_id == s1);
    REQUIRE(drained[1].execute_tick == 5);
    REQUIRE(drained[1].sequence_id == s0);
    REQUIRE(drained[2].execute_tick == 5);
    REQUIRE(drained[2].sequence_id == s2);
    REQUIRE(restored.PendingCount() == 1u);

    restored.DrainForTick(10, drained);
    REQUIRE(drained.size() == 1u);
    REQUIRE(drained[0].execute_tick == 10);
    REQUIRE(drained[0].orders.size() == 1u);
    REQUIRE(restored.PendingCount() == 0u);
}

TEST_CASE("SimulationEngine end-to-end cargo delivery payout, command types, and signal block stop/resume",
          "[simulation]") {
    SimulationEngine engine(42ULL);
    SetupDeterministicScenario(engine);

    // Run through tick 266: borrow/repay applied, track/stations built, industry produced at tick 256,
    // Train 0 spawned at tick 260 and picked up Coal at Station 0.
    for (int i = 0; i < 270; ++i) {
        engine.StepTick();
    }

    // Borrowed 20000, repaid 10000 -> net +10000
    REQUIRE(engine.Companies()[0].cash == 110000LL);
    REQUIRE(engine.Companies()[0].loan == 110000LL);
    REQUIRE(engine.Trains().size() == 1u);
    REQUIRE(engine.Stations().GetStation(StationId{0}).waiting_cargo[1] == 0u);
    REQUIRE(engine.Trains()[0].cars[0].cargo_amount + engine.Trains()[0].cars[1].cargo_amount == 64u);

    // Step until Train 0 delivers Coal at Station 1 (tile 4,0) and earns cash payout
    const int64_t cash_before_delivery = engine.Companies()[0].cash;
    bool delivered = false;
    for (int i = 0; i < 400; ++i) {
        engine.StepTick();
        if (engine.Companies()[0].cash > cash_before_delivery) {
            delivered = true;
            break;
        }
    }
    REQUIRE(delivered);
    REQUIRE(engine.Companies()[0].cash > cash_before_delivery);

    // Wait a couple ticks until Train 0 is on EdgeId{6} or EdgeId{7} (inside the second block),
    // then stop Train 0 via StartStopTrain (flag=false) and spawn Train 1 behind it on EdgeId{0}.
    SimCommand stop_t0{};
    stop_t0.execute_tick = engine.CurrentTick();
    stop_t0.company = CompanyId{0};
    stop_t0.type = CommandType::StartStopTrain;
    stop_t0.train_id = TrainId{0};
    stop_t0.flag = false;
    engine.EnqueueCommand(stop_t0);

    // Also test SetTrainOrders on Train 0 to keep it parked at Station 1
    SimCommand set_orders_t0{};
    set_orders_t0.execute_tick = engine.CurrentTick();
    set_orders_t0.company = CompanyId{0};
    set_orders_t0.type = CommandType::SetTrainOrders;
    set_orders_t0.train_id = TrainId{0};
    set_orders_t0.orders = {OrderEntry{StationId{1}, true, true}};
    engine.EnqueueCommand(set_orders_t0);

    // Spawn Train 1 at EdgeId{0} heading toward Station 1
    SimCommand buy_t1{};
    buy_t1.execute_tick = engine.CurrentTick();
    buy_t1.company = CompanyId{0};
    buy_t1.type = CommandType::BuyTrain;
    buy_t1.edge_id = EdgeId{0};
    buy_t1.cargo_type = CargoTypeId{1};
    buy_t1.num_cars = 1u;
    buy_t1.car_capacity = 40u;
    buy_t1.max_speed = 120u;
    buy_t1.vehicle_accel = 40u;
    buy_t1.orders = {OrderEntry{StationId{1}, true, true}};
    engine.EnqueueCommand(buy_t1);

    engine.StepTick();
    REQUIRE(engine.Trains().size() == 2u);
    REQUIRE(engine.Trains()[0].stopped);

    // Signal guarding EdgeId{4} must show Red while Train 0 occupies EdgeId{6}/EdgeId{7}
    RenderSnapshot snap;
    engine.BuildRenderSnapshot(snap, 0.0);
    REQUIRE(snap.signals.size() == 1u);
    REQUIRE(snap.signals[0].edge_id == EdgeId{4});
    REQUIRE(snap.signals[0].aspect == SignalAspect::Red);

    // Step until Train 1 reaches the end of EdgeId{2} and is blocked by the Red signal at EdgeId{4}
    bool blocked = false;
    for (int i = 0; i < 300; ++i) {
        engine.StepTick();
        const TrainState& t1 = engine.Trains()[1];
        if (t1.current_edge == EdgeId{2} && t1.braking && t1.cur_speed == 0u) {
            blocked = true;
            break;
        }
    }
    REQUIRE(blocked);

    // Remove Train 0 via SellTrain so the second block becomes free
    SimCommand sell_t0{};
    sell_t0.execute_tick = engine.CurrentTick();
    sell_t0.company = CompanyId{0};
    sell_t0.type = CommandType::SellTrain;
    sell_t0.train_id = TrainId{0};
    engine.EnqueueCommand(sell_t0);

    engine.StepTick();
    REQUIRE_FALSE(engine.Trains()[0].active);

    // Signal aspect must turn Green and Train 1 must resume entering EdgeId{4} -> EdgeId{6}
    engine.BuildRenderSnapshot(snap, 0.0);
    REQUIRE(snap.signals[0].aspect == SignalAspect::Green);

    bool resumed_into_block = false;
    for (int i = 0; i < 200; ++i) {
        engine.StepTick();
        if (engine.Trains()[1].current_edge == EdgeId{4} ||
            engine.Trains()[1].current_edge == EdgeId{6}) {
            resumed_into_block = true;
            break;
        }
    }
    REQUIRE(resumed_into_block);

    // Exercise RemoveSignal and RemoveTrackEdge via CommandQueue
    const size_t edges_before = engine.Track().EdgeCount();
    SimCommand rem_sig{};
    rem_sig.execute_tick = engine.CurrentTick();
    rem_sig.type = CommandType::RemoveSignal;
    rem_sig.edge_id = EdgeId{4};
    engine.EnqueueCommand(rem_sig);

    SimCommand rem_edge{};
    rem_edge.execute_tick = engine.CurrentTick();
    rem_edge.type = CommandType::RemoveTrackEdge;
    rem_edge.edge_id = EdgeId{0};
    rem_edge.flag = true;
    engine.EnqueueCommand(rem_edge);

    engine.StepTick();
    REQUIRE(engine.Track().EdgeCount() == edges_before);
    REQUIRE(engine.Track().GetEdge(EdgeId{4}).signal_kind == SignalKind::None);
    REQUIRE_FALSE(engine.Track().GetEdge(EdgeId{0}).active);
    REQUIRE_FALSE(engine.Track().GetEdge(EdgeId{1}).active);
}

TEST_CASE("SimulationEngine deterministic replay and binary SaveState/LoadState round-trip",
          "[simulation][determinism][replay]") {
    constexpr uint64_t kSeed = 0x123456789ABCDEF0ULL;
    SimulationEngine eng_a(kSeed);
    SimulationEngine eng_b(kSeed);
    SimulationEngine eng_diff_seed(kSeed + 1ULL);

    SetupDeterministicScenario(eng_a);
    SetupDeterministicScenario(eng_b);
    SetupDeterministicScenario(eng_diff_seed);

    // Step 300 ticks, snapshot mid-simulation, then step 300 more ticks (600 total)
    for (int i = 0; i < 300; ++i) {
        eng_a.StepTick();
        eng_b.StepTick();
        eng_diff_seed.StepTick();
    }

    REQUIRE(eng_a.ComputeStateHash() == eng_b.ComputeStateHash());
    REQUIRE(eng_a.ComputeStateHash() != eng_diff_seed.ComputeStateHash());

    std::vector<uint8_t> save_mid;
    eng_a.SaveState(save_mid);

    SimulationEngine eng_loaded(999ULL);
    REQUIRE(eng_loaded.LoadState(save_mid));
    REQUIRE(eng_loaded.ComputeStateHash() == eng_a.ComputeStateHash());
    REQUIRE_FALSE(eng_loaded.Trains().empty());
    for (const TrainState& loaded_train : eng_loaded.Trains()) {
        REQUIRE(loaded_train.occupied_edges.capacity() >= 32u);
        REQUIRE(loaded_train.planned_route.capacity() >= 64u);
    }

    for (int i = 0; i < 300; ++i) {
        eng_a.StepTick();
        eng_b.StepTick();
        eng_loaded.StepTick();
    }

    std::vector<uint8_t> bytes_a;
    std::vector<uint8_t> bytes_b;
    std::vector<uint8_t> bytes_loaded;
    eng_a.SaveState(bytes_a);
    eng_b.SaveState(bytes_b);
    eng_loaded.SaveState(bytes_loaded);

    REQUIRE(bytes_a == bytes_b);
    REQUIRE(bytes_a == bytes_loaded);
    REQUIRE(eng_a.ComputeStateHash() == eng_b.ComputeStateHash());
    REQUIRE(eng_a.ComputeStateHash() == eng_loaded.ComputeStateHash());

    // Malformed LoadState inputs must return false without mutating eng_loaded
    const uint64_t expected_hash = eng_loaded.ComputeStateHash();

    // 1) Empty
    REQUIRE_FALSE(eng_loaded.LoadState({}));
    REQUIRE(eng_loaded.ComputeStateHash() == expected_hash);

    // 2) Bad magic
    std::vector<uint8_t> bad_magic = bytes_a;
    bad_magic[0] ^= 0xFFu;
    REQUIRE_FALSE(eng_loaded.LoadState(bad_magic));
    REQUIRE(eng_loaded.ComputeStateHash() == expected_hash);

    // 3) Bad version
    std::vector<uint8_t> bad_version = bytes_a;
    bad_version[8] = 99u;
    REQUIRE_FALSE(eng_loaded.LoadState(bad_version));
    REQUIRE(eng_loaded.ComputeStateHash() == expected_hash);

    // 4) Truncated
    std::vector<uint8_t> truncated(bytes_a.begin(), bytes_a.begin() + bytes_a.size() / 2);
    REQUIRE_FALSE(eng_loaded.LoadState(truncated));
    REQUIRE(eng_loaded.ComputeStateHash() == expected_hash);

    // 5) Trailing garbage
    std::vector<uint8_t> trailing = bytes_a;
    trailing.push_back(0xAAu);
    REQUIRE_FALSE(eng_loaded.LoadState(trailing));
    REQUIRE(eng_loaded.ComputeStateHash() == expected_hash);
}

TEST_CASE("SimulationRunner fixed-timestep accumulation, alpha, capping, and immutable CaptureSnapshot",
          "[simulation][runner]") {
    SimulationEngine engine(77ULL);
    SetupDeterministicScenario(engine);

    // Step 1: 0.0135s -> 0 ticks, alpha = 0.5
    SimulationRunner runner(engine, 8u);
    REQUIRE(runner.Update(0.0135) == 0u);
    REQUIRE(engine.CurrentTick() == 0);
    REQUIRE(std::abs(runner.Alpha() - 0.5) < 1e-12);

    // CaptureSnapshot must leave engine state completely untouched
    const uint64_t hash_before = engine.ComputeStateHash();
    RenderSnapshot snap{};
    runner.CaptureSnapshot(snap);
    REQUIRE(snap.current_tick == 0);
    REQUIRE(std::abs(snap.alpha - 0.5) < 1e-12);
    REQUIRE(engine.ComputeStateHash() == hash_before);

    // Negative / zero / NaN / Inf deltas are ignored
    REQUIRE(runner.Update(-0.05) == 0u);
    REQUIRE(runner.Update(0.0) == 0u);
    REQUIRE(runner.Update(std::numeric_limits<double>::quiet_NaN()) == 0u);
    REQUIRE(runner.Update(std::numeric_limits<double>::infinity()) == 0u);
    REQUIRE(engine.CurrentTick() == 0);
    REQUIRE(std::abs(runner.Alpha() - 0.5) < 1e-12);

    // Exact 0.027s on a fresh runner -> 1 tick, alpha = 0.0
    SimulationEngine eng_1(77ULL);
    SimulationRunner runner_1(eng_1, 8u);
    REQUIRE(runner_1.Update(0.027) == 1u);
    REQUIRE(eng_1.CurrentTick() == 1);
    REQUIRE(std::abs(runner_1.Alpha() - 0.0) < 1e-12);

    // Exact 0.054s on a fresh runner -> 2 ticks, alpha = 0.0
    SimulationEngine eng_2(77ULL);
    SimulationRunner runner_2(eng_2, 8u);
    REQUIRE(runner_2.Update(0.054) == 2u);
    REQUIRE(eng_2.CurrentTick() == 2);
    REQUIRE(std::abs(runner_2.Alpha() - 0.0) < 1e-12);

    // max_ticks_per_frame capping (cap = 3, delta = 0.27s = 10 ticks worth)
    SimulationEngine eng_cap(77ULL);
    SimulationRunner runner_cap(eng_cap, 3u);
    REQUIRE(runner_cap.Update(0.27) == 3u);
    REQUIRE(eng_cap.CurrentTick() == 3);

    // Calling CaptureSnapshot after stepping also does not mutate simulation state
    const uint64_t hash_after_cap = eng_cap.ComputeStateHash();
    runner_cap.CaptureSnapshot(snap);
    REQUIRE(eng_cap.ComputeStateHash() == hash_after_cap);
}

TEST_CASE("SimulationEngine Red-signal hold stability across multiple ticks",
          "[simulation][signals][regression]") {
    SimulationEngine engine(101ULL);
    const CompanyId comp = engine.AddCompany(100000LL, 100000LL, 500000LL);
    const TownId town = engine.AddTown(TileCoord{0, 0, 0}, 500u);
    (void)town;

    // 0 <-> 1 <-> 2 <-> 3 <-> 4 <-> 5
    // Signals on 2->3 (e4) and 4->5 (e8):
    //   Block 0: {e0, e1, e2, e3}
    //   Block 1: {e4, e5, e6, e7}
    //   Block 2: {e8, e9}
    engine.EnqueueCommand(MakeBuildTrackCmd(0, TileCoord{0, 0, 0}, TileCoord{1, 0, 0}, Direction::E, true));  // e0, e1
    engine.EnqueueCommand(MakeBuildTrackCmd(0, TileCoord{1, 0, 0}, TileCoord{2, 0, 0}, Direction::E, true));  // e2, e3
    engine.EnqueueCommand(MakeBuildTrackCmd(0, TileCoord{2, 0, 0}, TileCoord{3, 0, 0}, Direction::E, true));  // e4, e5
    engine.EnqueueCommand(MakeBuildTrackCmd(0, TileCoord{3, 0, 0}, TileCoord{4, 0, 0}, Direction::E, true));  // e6, e7
    engine.EnqueueCommand(MakeBuildTrackCmd(0, TileCoord{4, 0, 0}, TileCoord{5, 0, 0}, Direction::E, true));  // e8, e9

    engine.EnqueueCommand(MakePlaceSignalCmd(0, EdgeId{4}, SignalKind::TwoWay));
    engine.EnqueueCommand(MakePlaceSignalCmd(0, EdgeId{8}, SignalKind::TwoWay));
    engine.EnqueueCommand(MakeBuildStationCmd(0, comp, town, TileCoord{5, 0, 0}, 2u));

    // Train 0 (t2) spawns on e6 (inside Block 1) and is stopped immediately
    SimCommand buy_t2{};
    buy_t2.execute_tick = 0;
    buy_t2.company = comp;
    buy_t2.type = CommandType::BuyTrain;
    buy_t2.edge_id = EdgeId{6};
    buy_t2.cargo_type = CargoTypeId{1};
    buy_t2.max_speed = 150u;
    buy_t2.vehicle_accel = 60u;
    buy_t2.orders = {OrderEntry{StationId{0}, true, true}};
    engine.EnqueueCommand(buy_t2);

    SimCommand stop_t2{};
    stop_t2.execute_tick = 0;
    stop_t2.company = comp;
    stop_t2.type = CommandType::StartStopTrain;
    stop_t2.train_id = TrainId{0};
    stop_t2.flag = false;
    engine.EnqueueCommand(stop_t2);

    // Train 1 (t1) spawns on e0 heading East toward Station 0
    SimCommand buy_t1{};
    buy_t1.execute_tick = 0;
    buy_t1.company = comp;
    buy_t1.type = CommandType::BuyTrain;
    buy_t1.edge_id = EdgeId{0};
    buy_t1.cargo_type = CargoTypeId{1};
    buy_t1.max_speed = 150u;
    buy_t1.vehicle_accel = 60u;
    buy_t1.orders = {OrderEntry{StationId{0}, true, true}};
    engine.EnqueueCommand(buy_t1);

    bool t1_stopped_at_signal = false;
    for (int i = 0; i < 300; ++i) {
        engine.StepTick();
        const TrainState& t1 = engine.Trains()[1];
        if (t1.current_edge == EdgeId{2} && t1.braking && t1.cur_speed == 0u) {
            t1_stopped_at_signal = true;
            break;
        }
    }
    REQUIRE(t1_stopped_at_signal);

    // Hold t2 stopped for 20 ticks (>= 15): t1 must remain braking == true and cur_speed == 0 on EVERY tick
    for (int i = 0; i < 20; ++i) {
        engine.StepTick();
        const TrainState& t1 = engine.Trains()[1];
        REQUIRE(t1.braking == true);
        REQUIRE(t1.cur_speed == 0u);
        REQUIRE(t1.current_edge == EdgeId{2});
    }

    // Start t2 so it clears Block 1 into Block 2 (e8)
    SimCommand start_t2{};
    start_t2.execute_tick = engine.CurrentTick();
    start_t2.company = comp;
    start_t2.type = CommandType::StartStopTrain;
    start_t2.train_id = TrainId{0};
    start_t2.flag = true;
    engine.EnqueueCommand(start_t2);

    bool t1_resumed = false;
    for (int i = 0; i < 300; ++i) {
        engine.StepTick();
        const TrainState& t1 = engine.Trains()[1];
        if (!t1.braking && t1.cur_speed > 0u &&
            (t1.current_edge == EdgeId{4} || t1.current_edge == EdgeId{6} ||
             t1.current_edge == EdgeId{8})) {
            t1_resumed = true;
            break;
        }
    }
    REQUIRE(t1_resumed);
}

TEST_CASE("SimulationEngine single-station order departure does not loop ProcessStationArrival",
          "[simulation][regression]") {
    SimulationEngine engine(202ULL);
    const CompanyId comp = engine.AddCompany();
    const TownId town = engine.AddTown(TileCoord{0, 0, 0}, 500u);

    engine.EnqueueCommand(MakeBuildTrackCmd(0, TileCoord{0, 0, 0}, TileCoord{1, 0, 0}, Direction::E, true));
    engine.EnqueueCommand(MakeBuildTrackCmd(0, TileCoord{1, 0, 0}, TileCoord{2, 0, 0}, Direction::E, true));
    engine.EnqueueCommand(MakeBuildStationCmd(0, comp, town, TileCoord{0, 0, 0}, 2u));

    SimCommand buy{};
    buy.execute_tick = 0;
    buy.company = comp;
    buy.type = CommandType::BuyTrain;
    buy.edge_id = EdgeId{0};
    buy.cargo_type = CargoTypeId{0};
    buy.max_speed = 200u;
    buy.vehicle_accel = 200u;
    buy.orders = {OrderEntry{StationId{0}, true, true}};
    engine.EnqueueCommand(buy);

    for (int i = 0; i < 50; ++i) {
        engine.StepTick();
    }

    const TrainState& train = engine.Trains()[0];
    REQUIRE(train.wait_ticks_at_station == 0u);
    REQUIRE(train.cur_speed > 0u);
    REQUIRE(train.total_head_distance > 0u);
    REQUIRE((train.edge_progress > 0u || train.current_edge != EdgeId{0}));
}

TEST_CASE("SimulationEngine fast train arrives at short 1-step station edge without skipping",
          "[simulation][regression]") {
    // Sub-case A: e0 (16 steps) -> e1 (1 step, end_tile = s1.tile) -> e2 (16 steps)
    {
        SimulationEngine engine(303ULL);
        const CompanyId comp = engine.AddCompany();
        const TownId town = engine.AddTown(TileCoord{0, 0, 0}, 500u);

        const NodeId n0 = engine.Track().AddNode(TileCoord{0, 0, 0}, SubTileCoord{8, 8, 0});
        const NodeId n1 = engine.Track().AddNode(TileCoord{1, 0, 0}, SubTileCoord{24, 8, 0});
        const NodeId n2 = engine.Track().AddNode(TileCoord{2, 0, 0}, SubTileCoord{25, 8, 0});
        const NodeId n3 = engine.Track().AddNode(TileCoord{3, 0, 0}, SubTileCoord{41, 8, 0});

        const auto [e0, e0_rev] = engine.Track().AddBidirectionalEdgePair(
            n0, n1, Direction::E, SlopeType::Flat, 16u);
        const auto [e1, e1_rev] = engine.Track().AddBidirectionalEdgePair(
            n1, n2, Direction::E, SlopeType::Flat, 1u);
        const auto [e2, e2_rev] = engine.Track().AddBidirectionalEdgePair(
            n2, n3, Direction::E, SlopeType::Flat, 16u);
        (void)e0_rev;
        (void)e1_rev;
        (void)e2;
        (void)e2_rev;

        const StationId s1 = engine.AddStation(comp, town, TileCoord{2, 0, 0}, 2u);
        const StationId s2 = engine.AddStation(comp, town, TileCoord{3, 0, 0}, 2u);
        // Seed cargo at s1 to verify pickup on arrival
        engine.Stations().GetStation(s1).waiting_cargo[1] = 25u;

        (void)engine.AddTrain(
            comp,
            e0,
            CargoTypeId{1},
            1u,
            40u,
            600u,
            200u,
            {OrderEntry{s1, true, true}, OrderEntry{s2, true, true}});

        bool arrived_s1 = false;
        for (int i = 0; i < 100; ++i) {
            engine.StepTick();
            const TrainState& t = engine.Trains()[0];
            if (t.current_order_index == 1u) {
                arrived_s1 = true;
                REQUIRE(t.wait_ticks_at_station > 0u);
                REQUIRE(t.cars[0].cargo_amount == 25u);
                break;
            }
        }
        REQUIRE(arrived_s1);
    }

    // Sub-case B: Long 128-step runway so train skips across 1-step e1 in a single StepTick()
    {
        SimulationEngine engine(304ULL);
        const CompanyId comp = engine.AddCompany();
        const TownId town = engine.AddTown(TileCoord{0, 0, 0}, 500u);

        const NodeId n0 = engine.Track().AddNode(TileCoord{0, 0, 0}, SubTileCoord{8, 8, 0});
        const NodeId n1 = engine.Track().AddNode(TileCoord{8, 0, 0}, SubTileCoord{136, 8, 0});
        const NodeId n2 = engine.Track().AddNode(TileCoord{9, 0, 0}, SubTileCoord{137, 8, 0});
        const NodeId n3 = engine.Track().AddNode(TileCoord{10, 0, 0}, SubTileCoord{153, 8, 0});

        const auto [e0, e0_rev] = engine.Track().AddBidirectionalEdgePair(
            n0, n1, Direction::E, SlopeType::Flat, 128u);
        const auto [e1, e1_rev] = engine.Track().AddBidirectionalEdgePair(
            n1, n2, Direction::E, SlopeType::Flat, 1u);
        const auto [e2, e2_rev] = engine.Track().AddBidirectionalEdgePair(
            n2, n3, Direction::E, SlopeType::Flat, 16u);
        (void)e0_rev;
        (void)e1_rev;
        (void)e2_rev;

        const StationId s1 = engine.AddStation(comp, town, TileCoord{9, 0, 0}, 2u);
        const StationId s2 = engine.AddStation(comp, town, TileCoord{10, 0, 0}, 2u);
        engine.Stations().GetStation(s1).waiting_cargo[1] = 30u;

        (void)engine.AddTrain(
            comp,
            e0,
            CargoTypeId{1},
            1u,
            40u,
            600u,
            200u,
            {OrderEntry{s1, true, true}, OrderEntry{s2, true, true}});

        bool arrived_fast_s1 = false;
        for (int i = 0; i < 250; ++i) {
            engine.StepTick();
            const TrainState& t = engine.Trains()[0];
            if (t.current_order_index == 1u) {
                REQUIRE(t.wait_ticks_at_station > 0u);
                REQUIRE(t.cars[0].cargo_amount == 30u);
                arrived_fast_s1 = true;
                break;
            }
        }
        REQUIRE(arrived_fast_s1);
        (void)e1;
        (void)e2;
    }
}
