#pragma once

#include "sim_core/CommandQueue.hpp"
#include "sim_core/DeterministicRng.hpp"
#include "sim_core/Economy/CargoEconomy.hpp"
#include "sim_core/Economy/StationManager.hpp"
#include "sim_core/Physics/SignalPathfinder.hpp"
#include "sim_core/Physics/TrainKinematics.hpp"
#include "sim_core/TrackNetwork.hpp"
#include "sim_core/TtdConstants.hpp"
#include "sim_core/Types.hpp"
#include "sim_core/WorldMap.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace ttd3d::sim {

inline constexpr int64_t kCostTrackEdge = 600;
inline constexpr int64_t kCostSignal = 250;
inline constexpr int64_t kCostStation = 3500;
inline constexpr int64_t kCostDepot = 2500;
inline constexpr int64_t kCostHQ = 5000;
inline constexpr int64_t kCostRoadTile = 300;
inline constexpr int64_t kCostRoadDepot = 1800;
inline constexpr int64_t kCostBus = 7500;
inline constexpr int64_t kCostTruck = 8500;
inline constexpr int64_t kCostTerraform = 200;
inline constexpr int64_t kCostLevelTile = 150;
inline constexpr int64_t kCostPlantTree = 50;
inline constexpr int64_t kCostTrainBase = 12000;
inline constexpr int64_t kCostTrainPerCar = 2500;
inline constexpr int64_t kMonthlyTrainRunningCost = 400;
inline constexpr int64_t kAnnualLoanInterestPct = 4;

struct LocomotiveSpec {
    uint8_t id = 0;
    const char* name = "";
    uint16_t max_speed = 100;
    uint16_t accel = 20;
    uint16_t power_hp = 600;
    int64_t cost = 12000;
    int64_t monthly_running_cost = 400;
};

inline constexpr std::array<LocomotiveSpec, 4> kLocomotiveCatalog{{
    {0, "Iron Horse 0-6-0",   72,  18,  450, 12000, 320},
    {1, "Pacific 4-6-2",     112,  24, 1200, 24000, 480},
    {2, "Centennial Diesel", 128,  30, 1800, 34000, 620},
    {3, "Horizon Electric",  160,  36, 2600, 48000, 780},
}};

struct CompanyLedger {
    int64_t construction = 0;
    int64_t new_vehicles = 0;
    int64_t train_running = 0;
    int64_t train_income = 0;
    int64_t loan_interest = 0;

    constexpr bool operator==(const CompanyLedger&) const noexcept = default;
};

struct DepotState {
    uint32_t id = 0;
    CompanyId owner{0};
    TileCoord tile{};
    Direction facing = Direction::E;
    bool active = true;

    constexpr bool operator==(const DepotState&) const noexcept = default;
};

struct MoneyEvent {
    int64_t tick = 0;
    TileCoord tile{};
    int64_t amount = 0;

    constexpr bool operator==(const MoneyEvent&) const noexcept = default;
};

struct CompanyState {
    CompanyId id{};
    int64_t cash = 100000;
    int64_t loan = 100000;
    int64_t max_loan = 500000;
    int64_t current_month_income = 0;
    int64_t current_month_expenses = 0;
    int64_t last_month_income = 0;
    int64_t last_month_expenses = 0;
    uint64_t total_delivered_units = 0;
    CompanyLedger current_year_ledger{};
    CompanyLedger last_year_ledger{};
    bool has_hq = false;
    TileCoord hq_tile{};
    bool active = true;

    constexpr bool operator==(const CompanyState&) const noexcept = default;
};

struct RoadTile {
    TileCoord tile{};
    bool active = true;

    constexpr bool operator==(const RoadTile&) const noexcept = default;
};

struct RoadDepotState {
    uint32_t id = 0;
    CompanyId owner{0};
    TileCoord tile{};
    Direction facing = Direction::E;
    bool active = true;

    constexpr bool operator==(const RoadDepotState&) const noexcept = default;
};

enum class RoadVehicleKind : uint8_t {
    Bus = 0,
    Truck = 1,
};

struct RoadVehicleState {
    uint32_t id = 0;
    CompanyId owner{0};
    RoadVehicleKind kind = RoadVehicleKind::Bus;
    CargoTypeId cargo_type{0};
    uint16_t cargo_capacity = 30;
    uint16_t cargo_amount = 0;
    TileCoord origin_tile{};
    uint32_t transit_ticks = 0;
    TileCoord current_tile{};
    TileCoord target_tile{};
    Direction heading = Direction::E;
    uint16_t sub_progress = 0;
    uint16_t speed = 16;
    std::vector<TileCoord> route_tiles{};
    uint32_t route_index = 0;
    bool reverse_dir = false;
    bool stopped = false;
    std::vector<TileCoord> orders{};
    uint32_t current_order_index = 0;
    bool active = true;

    bool operator==(const RoadVehicleState&) const = default;
};

struct IndustryState {
    IndustryId id{};
    TileCoord tile{};
    CargoTypeId output_cargo{0};
    uint16_t production_per_cycle = 16;
    bool active = true;

    constexpr bool operator==(const IndustryState&) const noexcept = default;
};

struct TownState {
    TownId id{};
    TileCoord tile{};
    uint32_t population = 500;
    bool active = true;

    constexpr bool operator==(const TownState&) const noexcept = default;
};

struct TrainRenderInfo {
    TrainId id{};
    CompanyId owner{0};
    SubTileCoord sub_tile{};
    Direction heading = Direction::N;
    uint16_t cur_speed = 0;
    uint8_t reliability = 100;
    double interpolated_head_distance = 0.0;
    std::vector<CarSample> cars{};
};

struct StationRenderInfo {
    StationId id{};
    CompanyId owner{0};
    TileCoord tile{};
    std::array<uint32_t, NUM_CLASSIC_CARGO_TYPES> waiting_cargo{};
    std::array<uint8_t, NUM_CLASSIC_CARGO_TYPES> ratings{};
};

struct SignalRenderInfo {
    EdgeId edge_id{};
    TileCoord tile{};
    Direction heading = Direction::N;
    SignalKind kind = SignalKind::None;
    SignalAspect aspect = SignalAspect::Green;
};

struct TownRenderInfo {
    TownId id{};
    TileCoord tile{};
    uint32_t population = 0;
};

struct IndustryRenderInfo {
    IndustryId id{};
    TileCoord tile{};
    CargoTypeId output_cargo{0};
    uint16_t production_per_cycle = 0;
};

struct CompanyRenderInfo {
    CompanyId id{};
    int64_t cash = 0;
    int64_t loan = 0;
    int64_t max_loan = 0;
    int64_t last_month_income = 0;
    int64_t last_month_expenses = 0;
    uint64_t total_delivered_units = 0;
    CompanyLedger current_year_ledger{};
    CompanyLedger last_year_ledger{};
    bool has_hq = false;
    TileCoord hq_tile{};
};

struct RoadRenderInfo {
    TileCoord tile{};
};

struct RoadDepotRenderInfo {
    uint32_t id = 0;
    CompanyId owner{0};
    TileCoord tile{};
    Direction facing = Direction::E;
};

struct RoadVehicleRenderInfo {
    uint32_t id = 0;
    CompanyId owner{0};
    RoadVehicleKind kind = RoadVehicleKind::Bus;
    SubTileCoord sub_tile{};
    Direction heading = Direction::E;
    uint16_t speed = 0;
    uint16_t cargo_amount = 0;
    bool stopped = false;
    uint32_t order_count = 0;
};

struct DepotRenderInfo {
    uint32_t id = 0;
    CompanyId owner{0};
    TileCoord tile{};
    Direction facing = Direction::E;
};

struct RenderSnapshot {
    int64_t current_tick = 0;
    double alpha = 0.0;
    int32_t year = ORIGINAL_BASE_YEAR;
    uint8_t month = 0;
    uint8_t day = 0;
    std::vector<TrainRenderInfo> trains{};
    std::vector<StationRenderInfo> stations{};
    std::vector<SignalRenderInfo> signals{};
    std::vector<TownRenderInfo> towns{};
    std::vector<IndustryRenderInfo> industries{};
    std::vector<CompanyRenderInfo> companies{};
    std::vector<DepotRenderInfo> depots{};
    std::vector<RoadRenderInfo> roads{};
    std::vector<RoadDepotRenderInfo> road_depots{};
    std::vector<RoadVehicleRenderInfo> road_vehicles{};
    std::vector<MoneyEvent> recent_money_events{};
};

class SimulationEngine {
public:
    explicit SimulationEngine(uint64_t seed = Pcg32::kDefaultSeed);

    CompanyId AddCompany(int64_t initial_cash = 100000,
                         int64_t initial_loan = 100000,
                         int64_t max_loan = 500000);

    TownId AddTown(TileCoord tile, uint32_t population = 500);

    IndustryId AddIndustry(TileCoord tile,
                           CargoTypeId output_cargo,
                           uint16_t production_per_cycle = 16);

    StationId AddStation(CompanyId owner,
                         TownId town,
                         TileCoord tile,
                         uint8_t catchment_radius = 4);

    uint32_t AddDepot(CompanyId owner,
                      TileCoord tile,
                      Direction facing = Direction::E);

    bool AddRoadTile(TileCoord tile);
    bool RemoveRoadTile(TileCoord tile);
    uint32_t AddRoadDepot(CompanyId owner, TileCoord tile, Direction facing = Direction::E);
    uint32_t AddRoadVehicle(CompanyId owner,
                            RoadVehicleKind kind,
                            CargoTypeId cargo_type,
                            std::vector<TileCoord> route_tiles,
                            uint16_t speed = 16);

    TrainId AddTrain(CompanyId owner,
                     EdgeId start_edge,
                     CargoTypeId cargo_type,
                     uint8_t num_cars = 1,
                     uint16_t car_capacity = 40,
                     uint16_t max_speed = 100,
                     uint16_t vehicle_accel = 20,
                     std::vector<OrderEntry> orders = {});

    uint32_t EnqueueCommand(SimCommand cmd);

    void StepTick();

    void BuildRenderSnapshot(RenderSnapshot& out, double alpha) const;

    void SaveState(std::vector<uint8_t>& out_bytes) const;
    bool LoadState(std::span<const uint8_t> bytes);
    [[nodiscard]] uint64_t ComputeStateHash() const;

    [[nodiscard]] int64_t CurrentTick() const noexcept { return current_tick_; }
    [[nodiscard]] int32_t Year() const noexcept { return year_; }
    [[nodiscard]] uint8_t Month() const noexcept { return month_; }
    [[nodiscard]] uint8_t Day() const noexcept { return day_; }
    [[nodiscard]] uint8_t TickInDay() const noexcept { return tick_in_day_; }

    void SetEconomyCostsEnabled(bool enabled) noexcept { economy_costs_enabled_ = enabled; }
    [[nodiscard]] bool EconomyCostsEnabled() const noexcept { return economy_costs_enabled_; }

    [[nodiscard]] const TrackNetwork& Track() const noexcept { return track_network_; }
    [[nodiscard]] TrackNetwork& Track() noexcept { return track_network_; }
    [[nodiscard]] const WorldMap& Map() const noexcept { return world_map_; }
    [[nodiscard]] WorldMap& Map() noexcept { return world_map_; }
    [[nodiscard]] const ClassicV1Economy& Economy() const noexcept { return economy_; }
    [[nodiscard]] const StationManager& Stations() const noexcept { return station_manager_; }
    [[nodiscard]] StationManager& Stations() noexcept { return station_manager_; }
    [[nodiscard]] const SignalPathfinder& Signals() const noexcept { return signal_pathfinder_; }
    [[nodiscard]] const std::vector<TrainState>& Trains() const noexcept { return trains_; }
    [[nodiscard]] const std::vector<CompanyState>& Companies() const noexcept { return companies_; }
    [[nodiscard]] const std::vector<IndustryState>& Industries() const noexcept { return industries_; }
    [[nodiscard]] const std::vector<TownState>& Towns() const noexcept { return towns_; }
    [[nodiscard]] const std::vector<DepotState>& Depots() const noexcept { return depots_; }
    [[nodiscard]] const std::vector<RoadTile>& Roads() const noexcept { return road_tiles_; }
    [[nodiscard]] const std::vector<RoadDepotState>& RoadDepots() const noexcept { return road_depots_; }
    [[nodiscard]] const std::vector<RoadVehicleState>& RoadVehicles() const noexcept { return road_vehicles_; }
    [[nodiscard]] uint64_t RoadVersion() const noexcept { return road_version_; }
    [[nodiscard]] const std::vector<MoneyEvent>& RecentMoneyEvents() const noexcept { return money_events_; }
    [[nodiscard]] const Pcg32& Rng() const noexcept { return rng_; }
    [[nodiscard]] const CommandQueue& Queue() const noexcept { return command_queue_; }

private:
    void ExecuteCommand(const SimCommand& cmd);
    bool TryChargeCompany(CompanyId company, int64_t cost) noexcept;
    void RecordMoneyEvent(TileCoord tile, int64_t amount);
    void RebuildOccupancyScratch();
    bool PlanRouteToStation(TrainState& train, StationId station_id);
    void ProcessStationArrival(TrainState& train, const OrderEntry& order, Station& station);

    int64_t current_tick_ = 0;
    uint8_t tick_in_day_ = 0;
    uint8_t day_ = 0;
    uint8_t month_ = 0;
    int32_t year_ = ORIGINAL_BASE_YEAR;
    uint64_t cached_topology_version_ = 0;
    bool economy_costs_enabled_ = false;

    Pcg32 rng_;
    CommandQueue command_queue_{};
    ClassicV1Economy economy_{};
    WorldMap world_map_{};
    TrackNetwork track_network_{};
    StationManager station_manager_{};
    SignalPathfinder signal_pathfinder_{};
    ClassicV1Kinematics kinematics_{};

    std::vector<TrainState> trains_{};
    std::vector<CompanyState> companies_{};
    std::vector<IndustryState> industries_{};
    std::vector<TownState> towns_{};
    std::vector<DepotState> depots_{};
    std::vector<RoadTile> road_tiles_{};
    std::vector<RoadDepotState> road_depots_{};
    std::vector<RoadVehicleState> road_vehicles_{};
    uint64_t road_version_ = 0;
    std::vector<MoneyEvent> money_events_{};

    std::vector<SimCommand> scratch_commands_{};
    std::vector<StationId> scratch_station_candidates_{};
    std::vector<TrainOccupancySpan> scratch_occupancy_{};
    PathfinderScratch pathfinder_scratch_{};
};

class SimulationRunner {
public:
    explicit SimulationRunner(SimulationEngine& engine,
                              uint32_t max_ticks_per_frame = 8) noexcept;

    uint32_t Update(double delta_seconds);

    [[nodiscard]] double Alpha() const noexcept { return alpha_; }
    [[nodiscard]] double Accumulator() const noexcept { return accumulator_; }

    void CaptureSnapshot(RenderSnapshot& out) const;

private:
    SimulationEngine& engine_;
    uint32_t max_ticks_per_frame_ = 8;
    double accumulator_ = 0.0;
    double alpha_ = 0.0;
};

}  // namespace ttd3d::sim
