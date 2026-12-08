#include "sim_core/SimulationEngine.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace ttd3d::sim {

namespace {

constexpr std::array<uint8_t, 8> kSaveMagic = {'T', 'T', 'D', '3', 'D', '_', 'V', '1'};
constexpr uint32_t kSaveVersion = 1u;
constexpr uint16_t kStationWaitTicks = 20u;
constexpr uint32_t kTicksPerYear = static_cast<uint32_t>(DAYS_IN_YEAR * DAY_TICKS);

constexpr size_t kMinCompanyBytes = 156u;
constexpr size_t kMinIndustryBytes = 17u;
constexpr size_t kMinTownBytes = 18u;
constexpr size_t kMinDepotBytes = 16u;
constexpr size_t kMinRoadTileBytes = 10u;
constexpr size_t kMinRoadDepotBytes = 16u;
constexpr size_t kMinRoadVehicleBytes = 40u;
constexpr size_t kMaxMoneyEvents = 32u;

[[nodiscard]] SubTileCoord TileCenterSubTile(TileCoord tile) noexcept {
    return SubTileCoord{
        tile.x * TILE_SIZE + TILE_SIZE / 2,
        tile.y * TILE_SIZE + TILE_SIZE / 2,
        static_cast<int32_t>(tile.z) * TILE_HEIGHT,
    };
}

[[nodiscard]] bool IsActiveEdge(const TrackNetwork& network, EdgeId edge_id) noexcept {
    return edge_id.IsValid() &&
           edge_id.value < network.EdgeCount() &&
           network.GetEdge(edge_id).active;
}

[[nodiscard]] uint32_t StepDistanceForHeading(Direction heading) noexcept {
    return IsDiagonalDirection(heading) ? TILE_AXIAL_DISTANCE : TILE_CORNER_DISTANCE;
}

[[nodiscard]] EdgeId PeekNextEdge(const TrainState& train, const TrackNetwork& network) noexcept {
    if (!IsActiveEdge(network, train.current_edge)) {
        return EdgeId::Invalid();
    }
    const DirectedEdge& current = network.GetEdge(train.current_edge);
    const NodeId junction = current.to;
    if (!junction.IsValid() || junction.value >= network.NodeCount() ||
        !network.GetNode(junction).active) {
        return EdgeId::Invalid();
    }

    if (train.planned_route_index < train.planned_route.size()) {
        const EdgeId planned = train.planned_route[train.planned_route_index];
        if (IsActiveEdge(network, planned) && network.GetEdge(planned).from == junction) {
            return planned;
        }
    }

    const EdgeId reverse_edge = network.FindReverseEdge(train.current_edge);
    EdgeId fallback_reverse = EdgeId::Invalid();

    for (EdgeId cand_id : network.GetNode(junction).outgoing_edges) {
        if (!IsActiveEdge(network, cand_id)) {
            continue;
        }
        const DirectedEdge& cand = network.GetEdge(cand_id);
        if (cand.from != junction) {
            continue;
        }
        if (cand_id == reverse_edge || cand.to == current.from) {
            if (!fallback_reverse.IsValid()) {
                fallback_reverse = cand_id;
            }
        } else {
            return cand_id;
        }
    }

    return fallback_reverse;
}

void WriteTileCoord(BinaryWriter& w, TileCoord t) {
    w.WriteI32(t.x);
    w.WriteI32(t.y);
    w.WriteU8(t.z);
}

bool ReadTileCoord(BinaryReader& r, TileCoord& out) noexcept {
    return r.ReadI32(out.x) && r.ReadI32(out.y) && r.ReadU8(out.z);
}

}  // namespace

SimulationEngine::SimulationEngine(uint64_t seed)
    : rng_(seed) {
    scratch_commands_.reserve(128u);
    scratch_station_candidates_.reserve(64u);
    scratch_occupancy_.reserve(128u);
    pathfinder_scratch_.EnsureCapacity(256u, 512u);
    cached_topology_version_ = track_network_.TopologyVersion();
}

CompanyId SimulationEngine::AddCompany(int64_t initial_cash,
                                       int64_t initial_loan,
                                       int64_t max_loan) {
    if (companies_.size() >= static_cast<size_t>(CompanyId::kInvalid)) {
        return CompanyId::Invalid();
    }
    const CompanyId id{static_cast<uint8_t>(companies_.size())};
    CompanyState company{};
    company.id = id;
    company.cash = initial_cash;
    company.loan = initial_loan;
    company.max_loan = max_loan;
    company.active = true;
    companies_.push_back(company);
    return id;
}

TownId SimulationEngine::AddTown(TileCoord tile, uint32_t population) {
    const TownId id{static_cast<uint32_t>(towns_.size())};
    TownState town{};
    town.id = id;
    town.tile = tile;
    town.population = population;
    town.active = true;
    towns_.push_back(town);
    return id;
}

IndustryId SimulationEngine::AddIndustry(TileCoord tile,
                                         CargoTypeId output_cargo,
                                         uint16_t production_per_cycle) {
    const IndustryId id{static_cast<uint32_t>(industries_.size())};
    IndustryState industry{};
    industry.id = id;
    industry.tile = tile;
    industry.output_cargo = output_cargo;
    industry.production_per_cycle = production_per_cycle;
    industry.active = true;
    industries_.push_back(industry);
    return id;
}

StationId SimulationEngine::AddStation(CompanyId owner,
                                       TownId town,
                                       TileCoord tile,
                                       uint8_t catchment_radius) {
    return station_manager_.AddStation(owner, town, tile, catchment_radius);
}

uint32_t SimulationEngine::AddDepot(CompanyId owner,
                                    TileCoord tile,
                                    Direction facing) {
    const uint32_t id = static_cast<uint32_t>(depots_.size());
    DepotState depot{};
    depot.id = id;
    depot.owner = owner;
    depot.tile = tile;
    depot.facing = facing;
    depot.active = true;
    depots_.push_back(depot);
    return id;
}

bool SimulationEngine::AddRoadTile(TileCoord tile) {
    if (world_map_.Width() > 0 && world_map_.Height() > 0) {
        if (!world_map_.IsBuildable(tile)) {
            return false;
        }
        tile.z = world_map_.GetHeight(tile);
    }
    for (const RoadTile& r : road_tiles_) {
        if (r.active && r.tile.x == tile.x && r.tile.y == tile.y) {
            return false;
        }
    }
    road_tiles_.push_back(RoadTile{tile, true});
    ++road_version_;
    return true;
}

bool SimulationEngine::RemoveRoadTile(TileCoord tile) {
    for (RoadTile& r : road_tiles_) {
        if (r.active && r.tile.x == tile.x && r.tile.y == tile.y) {
            r.active = false;
            ++road_version_;
            return true;
        }
    }
    return false;
}

uint32_t SimulationEngine::AddRoadDepot(CompanyId owner, TileCoord tile, Direction facing) {
    const uint32_t id = static_cast<uint32_t>(road_depots_.size());
    RoadDepotState d{};
    d.id = id;
    d.owner = owner;
    d.tile = tile;
    d.facing = facing;
    d.active = true;
    road_depots_.push_back(d);
    return id;
}

uint32_t SimulationEngine::AddRoadVehicle(CompanyId owner,
                                          RoadVehicleKind kind,
                                          CargoTypeId cargo_type,
                                          std::vector<TileCoord> route_tiles,
                                          uint16_t speed) {
    if (route_tiles.empty()) {
        return UINT32_MAX;
    }
    const uint32_t id = static_cast<uint32_t>(road_vehicles_.size());
    RoadVehicleState rv{};
    rv.id = id;
    rv.owner = owner;
    rv.kind = kind;
    rv.cargo_type = cargo_type;
    rv.cargo_capacity = (kind == RoadVehicleKind::Bus) ? 32u : 24u;
    rv.cargo_amount = rv.cargo_capacity;
    rv.origin_tile = route_tiles.front();
    rv.current_tile = route_tiles.front();
    rv.target_tile = (route_tiles.size() > 1u) ? route_tiles[1] : route_tiles.front();
    rv.heading = Direction::E;
    rv.speed = std::max<uint16_t>(4u, speed);
    rv.route_tiles = std::move(route_tiles);
    rv.route_index = 0u;
    rv.reverse_dir = false;
    rv.active = true;
    road_vehicles_.push_back(std::move(rv));
    return id;
}

void SimulationEngine::RecordMoneyEvent(TileCoord tile, int64_t amount) {
    if (amount == 0) {
        return;
    }
    if (money_events_.size() >= kMaxMoneyEvents) {
        money_events_.erase(money_events_.begin());
    }
    money_events_.push_back(MoneyEvent{current_tick_, tile, amount});
}

TrainId SimulationEngine::AddTrain(CompanyId owner,
                                   EdgeId start_edge,
                                   CargoTypeId cargo_type,
                                   uint8_t num_cars,
                                   uint16_t car_capacity,
                                   uint16_t max_speed,
                                   uint16_t vehicle_accel,
                                   std::vector<OrderEntry> orders) {
    if (!IsActiveEdge(track_network_, start_edge)) {
        return TrainId::Invalid();
    }

    const DirectedEdge& edge = track_network_.GetEdge(start_edge);
    if (!edge.from.IsValid() || edge.from.value >= track_network_.NodeCount() ||
        !track_network_.GetNode(edge.from).active) {
        return TrainId::Invalid();
    }

    const TrainId id{static_cast<uint32_t>(trains_.size())};
    TrainState train{};
    train.id = id;
    train.owner = owner;
    train.active = true;
    train.stopped = false;
    train.braking = false;

    train.cur_speed = 0;
    train.max_speed = max_speed;
    train.tempmax = max_speed;
    train.subspeed = 0;
    train.vehicle_accel = vehicle_accel;
    train.progress = 0;

    train.current_edge = start_edge;
    train.edge_progress = 0;
    train.total_head_distance = 0;
    train.sub_tile = track_network_.GetNode(edge.from).sub_tile;
    train.heading = edge.heading;

    train.occupied_edges.reserve(32u);
    train.occupied_edges.push_back(start_edge);
    train.planned_route.reserve(64u);
    train.planned_route_index = 0;

    const uint8_t effective_cars = (num_cars == 0u) ? uint8_t{1} : num_cars;
    const uint16_t effective_cap = std::max<uint16_t>(1u, car_capacity);
    train.cars.resize(effective_cars);
    for (TrainCar& car : train.cars) {
        car.length_progress = 8u * TILE_AXIAL_DISTANCE;
        car.cargo_type = cargo_type;
        car.cargo_capacity = effective_cap;
        car.cargo_amount = 0;
        car.cargo_transit_ticks = 0;
        car.cargo_origin_tile = TileCoord{};
    }

    train.orders = std::move(orders);
    train.current_order_index = 0;
    train.wait_ticks_at_station = 0;
    train.ticks_alive = 0;

    trains_.push_back(std::move(train));
    return id;
}

uint32_t SimulationEngine::EnqueueCommand(SimCommand cmd) {
    return command_queue_.Enqueue(std::move(cmd));
}

bool SimulationEngine::TryChargeCompany(CompanyId company, int64_t cost) noexcept {
    if (!economy_costs_enabled_) {
        return true;
    }
    if (!company.IsValid() || company.value >= companies_.size() || !companies_[company.value].active) {
        return true;
    }
    CompanyState& c = companies_[company.value];
    if (c.cash < cost) {
        return false;
    }
    c.cash -= cost;
    c.current_month_expenses += cost;
    return true;
}

void SimulationEngine::ExecuteCommand(const SimCommand& cmd) {
    switch (cmd.type) {
        case CommandType::BuildTrackEdge: {
            if (world_map_.Width() > 0 && world_map_.Height() > 0) {
                if (!cmd.node_a.IsValid() && !world_map_.IsBuildable(cmd.tile_a)) {
                    break;
                }
                if (!cmd.node_b.IsValid() && !world_map_.IsBuildable(cmd.tile_b)) {
                    break;
                }
            }
            const int64_t cost = cmd.flag ? (kCostTrackEdge * 2) : kCostTrackEdge;
            if (!TryChargeCompany(cmd.company, cost)) {
                break;
            }
            if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                companies_[cmd.company.value].current_year_ledger.construction += cost;
            }
            RecordMoneyEvent(cmd.tile_a, -cost);
            NodeId node_a = cmd.node_a;
            if (!node_a.IsValid()) {
                TileCoord ta = cmd.tile_a;
                if (world_map_.Width() > 0 && world_map_.Height() > 0) {
                    ta.z = world_map_.GetHeight(ta);
                }
                node_a = track_network_.FindOrAddNode(ta, TileCenterSubTile(ta));
            }
            NodeId node_b = cmd.node_b;
            if (!node_b.IsValid()) {
                TileCoord tb = cmd.tile_b;
                if (world_map_.Width() > 0 && world_map_.Height() > 0) {
                    tb.z = world_map_.GetHeight(tb);
                }
                node_b = track_network_.FindOrAddNode(tb, TileCenterSubTile(tb));
            }

            SlopeType slope =
                (cmd.slope <= static_cast<uint8_t>(SlopeType::Down))
                    ? static_cast<SlopeType>(cmd.slope)
                    : SlopeType::Flat;
            if (world_map_.Width() > 0 && world_map_.Height() > 0 && !cmd.node_a.IsValid() && !cmd.node_b.IsValid()) {
                slope = world_map_.ComputeSlope(cmd.tile_a, cmd.tile_b);
            }
            const uint16_t steps =
                (cmd.param1 == 0u) ? static_cast<uint16_t>(TILE_SIZE) : cmd.param1;

            if (cmd.flag) {
                (void)track_network_.AddBidirectionalEdgePair(
                    node_a, node_b, cmd.direction, slope, steps);
            } else {
                (void)track_network_.AddDirectedEdge(
                    node_a, node_b, cmd.direction, slope, steps);
            }
            break;
        }

        case CommandType::RemoveTrackEdge: {
            const EdgeId reverse_edge = cmd.flag
                ? track_network_.FindReverseEdge(cmd.edge_id)
                : EdgeId::Invalid();
            (void)track_network_.RemoveEdge(cmd.edge_id);
            if (reverse_edge.IsValid()) {
                (void)track_network_.RemoveEdge(reverse_edge);
            }
            break;
        }

        case CommandType::PlaceSignal: {
            if (cmd.signal_kind <= static_cast<uint8_t>(SignalKind::TwoWay)) {
                if (TryChargeCompany(cmd.company, kCostSignal)) {
                    (void)track_network_.SetSignal(
                        cmd.edge_id, static_cast<SignalKind>(cmd.signal_kind));
                    if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                        companies_[cmd.company.value].current_year_ledger.construction += kCostSignal;
                    }
                    RecordMoneyEvent(cmd.tile_a, -kCostSignal);
                }
            }
            break;
        }

        case CommandType::RemoveSignal: {
            (void)track_network_.SetSignal(cmd.edge_id, SignalKind::None);
            break;
        }

        case CommandType::BuildStation: {
            if (world_map_.Width() > 0 && world_map_.Height() > 0 && !world_map_.IsBuildable(cmd.tile_a)) {
                break;
            }
            if (!TryChargeCompany(cmd.company, kCostStation)) {
                break;
            }
            if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                companies_[cmd.company.value].current_year_ledger.construction += kCostStation;
            }
            RecordMoneyEvent(cmd.tile_a, -kCostStation);
            const uint8_t radius = (cmd.param1 == 0u)
                ? uint8_t{4}
                : static_cast<uint8_t>(std::min<uint16_t>(cmd.param1, 255u));
            TileCoord st_tile = cmd.tile_a;
            if (world_map_.Width() > 0 && world_map_.Height() > 0) {
                st_tile.z = world_map_.GetHeight(st_tile);
            }
            const StationId sid =
                station_manager_.AddStation(cmd.company, cmd.town_id, st_tile, radius);
            Station& station = station_manager_.GetStation(sid);
            station.has_statue_in_town = cmd.flag;
            if (cmd.amount != 0) {
                const uint64_t mask = static_cast<uint64_t>(cmd.amount);
                for (size_t c = 0; c < NUM_CLASSIC_CARGO_TYPES; ++c) {
                    station.accepts_cargo[c] = ((mask >> c) & 1ULL) != 0ULL;
                }
            }
            break;
        }

        case CommandType::BuyTrain: {
            uint8_t num_cars = (cmd.param1 > 0u)
                ? static_cast<uint8_t>(std::min<uint16_t>(cmd.param1, 255u))
                : cmd.num_cars;
            if (num_cars == 0u) {
                num_cars = 1u;
            }
            const int64_t train_cost = kCostTrainBase + static_cast<int64_t>(num_cars) * kCostTrainPerCar;
            if (!IsActiveEdge(track_network_, cmd.edge_id) || !TryChargeCompany(cmd.company, train_cost)) {
                break;
            }
            if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                companies_[cmd.company.value].current_year_ledger.new_vehicles += train_cost;
            }
            RecordMoneyEvent(track_network_.GetEdge(cmd.edge_id).start_tile, -train_cost);
            const uint16_t cap = std::max<uint16_t>(1u, cmd.car_capacity);
            const TrainId tid = AddTrain(
                cmd.company,
                cmd.edge_id,
                cmd.cargo_type,
                num_cars,
                cap,
                cmd.max_speed,
                cmd.vehicle_accel,
                cmd.orders);
            if (tid.IsValid() && tid.value < trains_.size() && trains_[tid.value].orders.empty()) {
                trains_[tid.value].stopped = true;
            }
            break;
        }

        case CommandType::SellTrain: {
            if (cmd.train_id.IsValid() && cmd.train_id.value < trains_.size()) {
                TrainState& train = trains_[cmd.train_id.value];
                if (train.active && train.owner == cmd.company) {
                    train.active = false;
                    train.stopped = true;
                    train.cur_speed = 0;
                    train.progress = 0;
                    train.occupied_edges.clear();
                }
            }
            break;
        }

        case CommandType::SetTrainOrders: {
            if (cmd.train_id.IsValid() && cmd.train_id.value < trains_.size()) {
                TrainState& train = trains_[cmd.train_id.value];
                if (train.active && train.owner == cmd.company) {
                    train.orders = cmd.orders;
                    train.current_order_index = 0;
                    train.planned_route.clear();
                    train.planned_route_index = 0;
                }
            }
            break;
        }

        case CommandType::StartStopTrain: {
            if (cmd.train_id.IsValid() && cmd.train_id.value < trains_.size()) {
                TrainState& train = trains_[cmd.train_id.value];
                if (train.active && train.owner == cmd.company) {
                    train.stopped = !cmd.flag;
                    if (cmd.flag) {
                        train.braking = false;
                    }
                }
            }
            break;
        }

        case CommandType::BorrowRepayLoan: {
            if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                CompanyState& company = companies_[cmd.company.value];
                if (company.active) {
                    if (cmd.amount > 0) {
                        const int64_t avail = std::max<int64_t>(0, company.max_loan - company.loan);
                        const int64_t raw = std::min<int64_t>(cmd.amount, avail);
                        const int64_t delta = (raw / LOAN_INTERVAL) * LOAN_INTERVAL;
                        company.loan += delta;
                        company.cash += delta;
                    } else if (cmd.amount < 0) {
                        const int64_t req = (cmd.amount == (std::numeric_limits<int64_t>::min)())
                            ? (std::numeric_limits<int64_t>::max)()
                            : -cmd.amount;
                        const int64_t max_repay = std::min<int64_t>(
                            company.loan, std::max<int64_t>(0, company.cash));
                        const int64_t raw = std::min<int64_t>(req, max_repay);
                        const int64_t delta = (raw / LOAN_INTERVAL) * LOAN_INTERVAL;
                        company.loan -= delta;
                        company.cash -= delta;
                    }
                }
            }
            break;
        }

        case CommandType::RaiseLand: {
            if (world_map_.IsInBounds(cmd.tile_a) && TryChargeCompany(cmd.company, kCostTerraform)) {
                if (world_map_.RaiseTile(cmd.tile_a)) {
                    if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                        companies_[cmd.company.value].current_year_ledger.construction += kCostTerraform;
                    }
                    RecordMoneyEvent(cmd.tile_a, -kCostTerraform);
                } else if (economy_costs_enabled_ && cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                    companies_[cmd.company.value].cash += kCostTerraform;
                    companies_[cmd.company.value].current_month_expenses -= kCostTerraform;
                }
            }
            break;
        }

        case CommandType::LowerLand: {
            if (world_map_.IsInBounds(cmd.tile_a) && TryChargeCompany(cmd.company, kCostTerraform)) {
                if (world_map_.LowerTile(cmd.tile_a)) {
                    if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                        companies_[cmd.company.value].current_year_ledger.construction += kCostTerraform;
                    }
                    RecordMoneyEvent(cmd.tile_a, -kCostTerraform);
                } else if (economy_costs_enabled_ && cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                    companies_[cmd.company.value].cash += kCostTerraform;
                    companies_[cmd.company.value].current_month_expenses -= kCostTerraform;
                }
            }
            break;
        }

        case CommandType::LevelLand: {
            const int32_t modified = world_map_.LevelArea(cmd.tile_a, cmd.tile_b);
            if (modified > 0) {
                const int64_t cost = static_cast<int64_t>(modified) * kCostLevelTile;
                (void)TryChargeCompany(cmd.company, cost);
                if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                    companies_[cmd.company.value].current_year_ledger.construction += cost;
                }
                RecordMoneyEvent(cmd.tile_a, -cost);
            }
            break;
        }

        case CommandType::PlantTree: {
            if (world_map_.IsBuildable(cmd.tile_a) && TryChargeCompany(cmd.company, kCostPlantTree)) {
                if (world_map_.PlantTree(cmd.tile_a)) {
                    if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                        companies_[cmd.company.value].current_year_ledger.construction += kCostPlantTree;
                    }
                    RecordMoneyEvent(cmd.tile_a, -kCostPlantTree);
                } else if (economy_costs_enabled_ && cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                    companies_[cmd.company.value].cash += kCostPlantTree;
                    companies_[cmd.company.value].current_month_expenses -= kCostPlantTree;
                }
            }
            break;
        }

        case CommandType::BuildDepot: {
            if (world_map_.Width() > 0 && world_map_.Height() > 0 && !world_map_.IsBuildable(cmd.tile_a)) {
                break;
            }
            if (!TryChargeCompany(cmd.company, kCostDepot)) {
                break;
            }
            TileCoord dt = cmd.tile_a;
            if (world_map_.Width() > 0 && world_map_.Height() > 0) {
                dt.z = world_map_.GetHeight(dt);
            }
            (void)AddDepot(cmd.company, dt, cmd.direction);
            if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                companies_[cmd.company.value].current_year_ledger.construction += kCostDepot;
            }
            RecordMoneyEvent(dt, -kCostDepot);
            break;
        }

        case CommandType::AttachWagon: {
            if (cmd.train_id.IsValid() && cmd.train_id.value < trains_.size()) {
                TrainState& train = trains_[cmd.train_id.value];
                if (train.active && train.owner == cmd.company && TryChargeCompany(cmd.company, kCostTrainPerCar)) {
                    TrainCar car{};
                    car.length_progress = 8u * TILE_AXIAL_DISTANCE;
                    car.cargo_type = cmd.cargo_type;
                    car.cargo_capacity = std::max<uint16_t>(1u, cmd.car_capacity);
                    train.cars.push_back(car);
                    if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                        companies_[cmd.company.value].current_year_ledger.new_vehicles += kCostTrainPerCar;
                    }
                    RecordMoneyEvent(TileCoord{train.sub_tile.x / TILE_SIZE, train.sub_tile.y / TILE_SIZE, 0}, -kCostTrainPerCar);
                }
            }
            break;
        }

        case CommandType::ReverseTrain: {
            if (cmd.train_id.IsValid() && cmd.train_id.value < trains_.size()) {
                TrainState& train = trains_[cmd.train_id.value];
                if (train.active && train.owner == cmd.company) {
                    const EdgeId rev = track_network_.FindReverseEdge(train.current_edge);
                    if (rev.IsValid()) {
                        const DirectedEdge& rev_edge = track_network_.GetEdge(rev);
                        train.current_edge = rev;
                        train.heading = rev_edge.heading;
                        train.edge_progress = (rev_edge.length_progress > train.edge_progress)
                            ? (rev_edge.length_progress - train.edge_progress)
                            : 0u;
                        train.occupied_edges.clear();
                        train.occupied_edges.push_back(rev);
                        train.planned_route.clear();
                        train.planned_route_index = 0;
                    }
                }
            }
            break;
        }

        case CommandType::SendTrainToDepot: {
            if (cmd.train_id.IsValid() && cmd.train_id.value < trains_.size()) {
                TrainState& train = trains_[cmd.train_id.value];
                if (train.active && train.owner == cmd.company) {
                    train.stopped = true;
                    train.cur_speed = 0;
                }
            }
            break;
        }

        case CommandType::BuildHQ: {
            if (world_map_.Width() > 0 && world_map_.Height() > 0 && !world_map_.IsBuildable(cmd.tile_a)) {
                break;
            }
            if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                CompanyState& comp = companies_[cmd.company.value];
                if (comp.active && TryChargeCompany(cmd.company, kCostHQ)) {
                    TileCoord hq = cmd.tile_a;
                    if (world_map_.Width() > 0 && world_map_.Height() > 0) {
                        hq.z = world_map_.GetHeight(hq);
                    }
                    comp.has_hq = true;
                    comp.hq_tile = hq;
                    comp.current_year_ledger.construction += kCostHQ;
                    RecordMoneyEvent(hq, -kCostHQ);
                }
            }
            break;
        }

        case CommandType::BuildRoad: {
            if (AddRoadTile(cmd.tile_a)) {
                if (TryChargeCompany(cmd.company, kCostRoadTile)) {
                    if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                        companies_[cmd.company.value].current_year_ledger.construction += kCostRoadTile;
                    }
                    RecordMoneyEvent(cmd.tile_a, -kCostRoadTile);
                } else {
                    (void)RemoveRoadTile(cmd.tile_a);
                }
            }
            break;
        }

        case CommandType::RemoveRoad: {
            (void)RemoveRoadTile(cmd.tile_a);
            break;
        }

        case CommandType::BuildRoadDepot: {
            if (world_map_.Width() > 0 && world_map_.Height() > 0 && !world_map_.IsBuildable(cmd.tile_a)) {
                break;
            }
            if (TryChargeCompany(cmd.company, kCostRoadDepot)) {
                TileCoord dt = cmd.tile_a;
                if (world_map_.Width() > 0 && world_map_.Height() > 0) {
                    dt.z = world_map_.GetHeight(dt);
                }
                (void)AddRoadDepot(cmd.company, dt, cmd.direction);
                if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                    companies_[cmd.company.value].current_year_ledger.construction += kCostRoadDepot;
                }
                RecordMoneyEvent(dt, -kCostRoadDepot);
            }
            break;
        }

        case CommandType::BuyRoadVehicle: {
            const RoadVehicleKind kind = (cmd.param1 == 1u) ? RoadVehicleKind::Truck : RoadVehicleKind::Bus;
            const int64_t cost = (kind == RoadVehicleKind::Bus) ? kCostBus : kCostTruck;
            if (!TryChargeCompany(cmd.company, cost)) {
                break;
            }
            // Build a route from contiguous road tiles connected to cmd.tile_a (or adjacent road if bought from an off-road depot).
            std::vector<TileCoord> route;
            TileCoord cur = cmd.tile_a;
            if (world_map_.Width() > 0 && world_map_.Height() > 0) {
                cur.z = world_map_.GetHeight(cur);
            }
            auto has_road_at = [&](int32_t rx, int32_t ry) -> bool {
                for (const RoadTile& rt : road_tiles_) {
                    if (rt.active && rt.tile.x == rx && rt.tile.y == ry) return true;
                }
                return false;
            };
            if (!has_road_at(cur.x, cur.y)) {
                static constexpr int32_t kAdjDx[4] = {1, -1, 0, 0};
                static constexpr int32_t kAdjDy[4] = {0, 0, 1, -1};
                for (int d = 0; d < 4; ++d) {
                    if (has_road_at(cur.x + kAdjDx[d], cur.y + kAdjDy[d])) {
                        cur.x += kAdjDx[d];
                        cur.y += kAdjDy[d];
                        if (world_map_.Width() > 0 && world_map_.Height() > 0) {
                            cur.z = world_map_.GetHeight(cur);
                        }
                        break;
                    }
                }
            }
            route.push_back(cur);
            for (int step = 0; step < 64; ++step) {
                TileCoord next_found{};
                bool found = false;
                static constexpr int32_t kDx[4] = {1, -1, 0, 0};
                static constexpr int32_t kDy[4] = {0, 0, 1, -1};
                for (int d = 0; d < 4; ++d) {
                    const TileCoord cand{cur.x + kDx[d], cur.y + kDy[d], 0};
                    bool already = false;
                    for (const TileCoord& r : route) {
                        if (r.x == cand.x && r.y == cand.y) { already = true; break; }
                    }
                    if (already) continue;
                    for (const RoadTile& rt : road_tiles_) {
                        if (rt.active && rt.tile.x == cand.x && rt.tile.y == cand.y) {
                            next_found = rt.tile;
                            found = true;
                            break;
                        }
                    }
                    if (found) break;
                }
                if (!found) break;
                route.push_back(next_found);
                cur = next_found;
            }
            const uint32_t rv_id = AddRoadVehicle(cmd.company, kind, cmd.cargo_type, std::move(route), 18u);
            if (rv_id < road_vehicles_.size()) {
                road_vehicles_[rv_id].stopped = true;
            }
            if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                companies_[cmd.company.value].current_year_ledger.new_vehicles += cost;
            }
            RecordMoneyEvent(cmd.tile_a, -cost);
            break;
        }

        case CommandType::ToggleRoadVehicleStop: {
            if (cmd.param1 < road_vehicles_.size()) {
                RoadVehicleState& rv = road_vehicles_[cmd.param1];
                if (rv.active && rv.owner == cmd.company) {
                    rv.stopped = !rv.stopped;
                    if (!rv.stopped && rv.orders.size() >= 2u) {
                        if (rv.current_order_index >= rv.orders.size()) rv.current_order_index = 0u;
                        auto has_road = [&](int32_t rx, int32_t ry) {
                            for (const RoadTile& rt : road_tiles_) {
                                if (rt.active && rt.tile.x == rx && rt.tile.y == ry) return true;
                            }
                            return false;
                        };
                        auto snap_road = [&](TileCoord t) -> TileCoord {
                            if (has_road(t.x, t.y)) return t;
                            static constexpr int32_t kDx[4] = {1, -1, 0, 0};
                            static constexpr int32_t kDy[4] = {0, 0, 1, -1};
                            for (int d = 0; d < 4; ++d) {
                                if (has_road(t.x + kDx[d], t.y + kDy[d])) return TileCoord{t.x + kDx[d], t.y + kDy[d], t.z};
                            }
                            return t;
                        };
                        const TileCoord start_t = snap_road(rv.current_tile);
                        const TileCoord goal_t = snap_road(rv.orders[rv.current_order_index]);
                        std::vector<TileCoord> q{start_t};
                        std::vector<int32_t> parent{-1};
                        int32_t found_idx = -1;
                        for (size_t qi = 0; qi < q.size() && qi < 512u; ++qi) {
                            if (q[qi].x == goal_t.x && q[qi].y == goal_t.y) { found_idx = static_cast<int32_t>(qi); break; }
                            static constexpr int32_t kDx[4] = {1, -1, 0, 0};
                            static constexpr int32_t kDy[4] = {0, 0, 1, -1};
                            for (int d = 0; d < 4; ++d) {
                                const int32_t nx = q[qi].x + kDx[d];
                                const int32_t ny = q[qi].y + kDy[d];
                                if (!has_road(nx, ny)) continue;
                                bool seen = false;
                                for (const TileCoord& qt : q) { if (qt.x == nx && qt.y == ny) { seen = true; break; } }
                                if (!seen) {
                                    q.push_back(TileCoord{nx, ny, (world_map_.Width() > 0) ? world_map_.GetHeight({nx, ny, 0}) : uint8_t{1}});
                                    parent.push_back(static_cast<int32_t>(qi));
                                }
                            }
                        }
                        if (found_idx >= 0) {
                            std::vector<TileCoord> path;
                            for (int32_t p = found_idx; p >= 0; p = parent[p]) path.push_back(q[p]);
                            std::reverse(path.begin(), path.end());
                            if (path.size() >= 2u) {
                                rv.route_tiles = std::move(path);
                                rv.route_index = 1u;
                                rv.reverse_dir = false;
                                rv.current_tile = rv.route_tiles[0];
                                rv.target_tile = rv.route_tiles[1];
                            }
                        }
                    }
                }
            }
            break;
        }

        case CommandType::AddRoadVehicleOrder: {
            if (cmd.param1 < road_vehicles_.size()) {
                RoadVehicleState& rv = road_vehicles_[cmd.param1];
                if (rv.active && rv.owner == cmd.company) {
                    rv.orders.push_back(cmd.tile_a);
                }
            }
            break;
        }

        case CommandType::ClearRoadVehicleOrders: {
            if (cmd.param1 < road_vehicles_.size()) {
                RoadVehicleState& rv = road_vehicles_[cmd.param1];
                if (rv.active && rv.owner == cmd.company) {
                    rv.orders.clear();
                    rv.current_order_index = 0u;
                    rv.stopped = true;
                }
            }
            break;
        }

        case CommandType::SellRoadVehicle: {
            if (cmd.param1 < road_vehicles_.size()) {
                RoadVehicleState& rv = road_vehicles_[cmd.param1];
                if (rv.active && rv.owner == cmd.company) {
                    rv.active = false;
                    const int64_t refund = ((rv.kind == RoadVehicleKind::Bus) ? kCostBus : kCostTruck) / 2;
                    if (cmd.company.IsValid() && cmd.company.value < companies_.size()) {
                        companies_[cmd.company.value].cash += refund;
                    }
                }
            }
            break;
        }

        case CommandType::ClearTrainOrders: {
            if (cmd.train_id.IsValid() && cmd.train_id.value < trains_.size()) {
                TrainState& train = trains_[cmd.train_id.value];
                if (train.active && train.owner == cmd.company) {
                    train.orders.clear();
                    train.current_order_index = 0u;
                    train.planned_route.clear();
                    train.planned_route_index = 0u;
                }
            }
            break;
        }
    }
}

void SimulationEngine::RebuildOccupancyScratch() {
    scratch_occupancy_.clear();
    for (const TrainState& train : trains_) {
        if (!train.active) {
            continue;
        }
        scratch_occupancy_.push_back(TrainOccupancySpan{
            train.id,
            train.current_edge,
            std::span<const EdgeId>(train.occupied_edges.data(), train.occupied_edges.size()),
        });
    }
}

bool SimulationEngine::PlanRouteToStation(TrainState& train, StationId station_id) {
    if (!IsActiveEdge(track_network_, train.current_edge) ||
        !station_id.IsValid() ||
        station_id.value >= station_manager_.StationCount()) {
        train.planned_route.clear();
        train.planned_route_index = 0;
        return false;
    }

    const Station& station = station_manager_.GetStation(station_id);
    if (!station.active) {
        train.planned_route.clear();
        train.planned_route_index = 0;
        return false;
    }

    const NodeId start_node = track_network_.GetEdge(train.current_edge).to;
    if (!start_node.IsValid() || start_node.value >= track_network_.NodeCount() ||
        !track_network_.GetNode(start_node).active) {
        train.planned_route.clear();
        train.planned_route_index = 0;
        return false;
    }

    if (track_network_.GetNode(start_node).tile == station.tile) {
        train.planned_route.clear();
        train.planned_route_index = 0;
        return true;
    }

    for (const TrackNode& node : track_network_.Nodes()) {
        if (!node.active || node.tile != station.tile) {
            continue;
        }
        if (signal_pathfinder_.FindPath(
                track_network_,
                start_node,
                node.id,
                train.id,
                pathfinder_scratch_,
                train.planned_route)) {
            train.planned_route_index = 0;
            return true;
        }
    }

    train.planned_route.clear();
    train.planned_route_index = 0;
    return false;
}

void SimulationEngine::ProcessStationArrival(
    TrainState& train,
    const OrderEntry& order,
    Station& station) {
    const uint16_t arrival_speed = train.max_speed;
    train.cur_speed = 0;
    train.progress = 0;
    train.braking = false;
    train.wait_ticks_at_station = kStationWaitTicks;

    if (order.unload_any) {
        for (TrainCar& car : train.cars) {
            if (car.cargo_amount == 0u) {
                continue;
            }
            if (car.cargo_type.value < NUM_CLASSIC_CARGO_TYPES &&
                !station.accepts_cargo[car.cargo_type.value]) {
                continue;
            }

            const uint32_t dist = ManhattanDistance(car.cargo_origin_tile, station.tile);
            const uint32_t raw_periods =
                car.cargo_transit_ticks / static_cast<uint32_t>(CARGO_AGING_TICKS);
            const uint16_t transit_periods = static_cast<uint16_t>(
                std::min<uint32_t>(raw_periods, (std::numeric_limits<uint16_t>::max)()));
            const int64_t current_payment = economy_.GetCurrentPayment(car.cargo_type);
            const int64_t payout = economy_.CalculateCargoPayout(
                car.cargo_type,
                car.cargo_amount,
                dist,
                transit_periods,
                current_payment);

            if (train.owner.IsValid() &&
                train.owner.value < companies_.size() &&
                companies_[train.owner.value].active) {
                companies_[train.owner.value].cash += payout;
                companies_[train.owner.value].current_month_income += payout;
                companies_[train.owner.value].current_year_ledger.train_income += payout;
                companies_[train.owner.value].total_delivered_units += car.cargo_amount;
            }
            RecordMoneyEvent(station.tile, payout);

            car.cargo_amount = 0;
            car.cargo_transit_ticks = 0;
        }
    }

    if (order.load_any) {
        for (TrainCar& car : train.cars) {
            if (car.cargo_amount >= car.cargo_capacity) {
                continue;
            }
            const uint32_t space = static_cast<uint32_t>(car.cargo_capacity - car.cargo_amount);
            const uint32_t picked = station_manager_.PickupCargo(
                station.id,
                car.cargo_type,
                space,
                arrival_speed,
                train.age_years);
            if (picked > 0u) {
                car.cargo_amount = static_cast<uint16_t>(car.cargo_amount + picked);
                car.cargo_origin_tile = station.tile;
                car.cargo_transit_ticks = 0;
            }
        }
    }

    if (!train.orders.empty()) {
        train.current_order_index = static_cast<uint16_t>(
            (static_cast<size_t>(train.current_order_index) + 1u) % train.orders.size());
        (void)PlanRouteToStation(train, train.orders[train.current_order_index].station);
    }
}

void SimulationEngine::StepTick() {
    // Phase 1: Drain CommandQueue and execute commands in deterministic order.
    command_queue_.DrainForTick(current_tick_, scratch_commands_);
    for (const SimCommand& cmd : scratch_commands_) {
        ExecuteCommand(cmd);
    }

    // Phase 2: Rebuild signal blocks if track topology changed, then reevaluate signals.
    if (track_network_.TopologyVersion() != cached_topology_version_) {
        pathfinder_scratch_.EnsureCapacity(track_network_.NodeCount(), track_network_.EdgeCount());
        signal_pathfinder_.RebuildBlocks(track_network_, pathfinder_scratch_);
        cached_topology_version_ = track_network_.TopologyVersion();
    }
    RebuildOccupancyScratch();
    signal_pathfinder_.ReevaluateSignals(track_network_, scratch_occupancy_);

    // Phase 3: Advance calendar and apply monthly inflation.
    ++tick_in_day_;
    if (tick_in_day_ >= DAY_TICKS) {
        tick_in_day_ = 0;
        ++day_;
        const uint8_t days_in_month = kDaysInMonth[month_];
        if (day_ >= days_in_month) {
            day_ = 0;
            ++month_;
            bool year_rolled = false;
            if (month_ >= MONTHS_IN_YEAR) {
                month_ = 0;
                ++year_;
                year_rolled = true;
            }
            if (year_ >= ORIGINAL_BASE_YEAR && year_ < ORIGINAL_MAX_YEAR) {
                economy_.ApplyMonthlyInflation(4u, 4u);
            }
            for (CompanyState& company : companies_) {
                if (!company.active) {
                    continue;
                }
                int64_t monthly_ops = 0;
                if (economy_costs_enabled_) {
                    int64_t running_cost = 0;
                    for (const TrainState& t : trains_) {
                        if (t.active && t.owner == company.id) {
                            running_cost += kMonthlyTrainRunningCost;
                        }
                    }
                    const int64_t interest = (company.loan * kAnnualLoanInterestPct) / (100 * 12);
                    monthly_ops = running_cost + interest;
                    company.cash -= monthly_ops;
                    company.current_month_expenses += monthly_ops;
                    company.current_year_ledger.train_running += running_cost;
                    company.current_year_ledger.loan_interest += interest;
                }
                company.last_month_income = company.current_month_income;
                company.last_month_expenses = company.current_month_expenses;
                company.current_month_income = 0;
                company.current_month_expenses = 0;
                if (year_rolled) {
                    company.last_year_ledger = company.current_year_ledger;
                    company.current_year_ledger = CompanyLedger{};
                }
            }
        }
    }

    // Phase 4: Industry production & catchment distribution.
    if (current_tick_ > 0 && (current_tick_ % INDUSTRY_PRODUCE_TICKS) == 0) {
        for (const IndustryState& industry : industries_) {
            if (!industry.active || industry.production_per_cycle == 0u) {
                continue;
            }
            (void)station_manager_.DistributeCargo(
                industry.tile,
                industry.output_cargo,
                industry.production_per_cycle,
                rng_,
                scratch_station_candidates_);
        }
    }

    // Phase 5: Station rating updates & cargo decay.
    if (current_tick_ > 0 && (current_tick_ % STATION_RATING_TICKS) == 0) {
        station_manager_.UpdateRatingsAndDecay(rng_);
    }

    // Phase 6: Cargo transit aging on loaded train cars.
    if (current_tick_ > 0 && (current_tick_ % CARGO_AGING_TICKS) == 0) {
        for (TrainState& train : trains_) {
            if (!train.active) {
                continue;
            }
            for (TrainCar& car : train.cars) {
                if (car.cargo_amount > 0u) {
                    car.cargo_transit_ticks += static_cast<uint32_t>(CARGO_AGING_TICKS);
                }
            }
        }
    }

    // Phase 7: Update active trains in ascending TrainId order.
    RebuildOccupancyScratch();
    size_t occ_index = 0u;
    for (TrainState& train : trains_) {
        if (!train.active) {
            continue;
        }
        const size_t my_occ_idx = occ_index++;

        ++train.ticks_alive;
        if (kTicksPerYear > 0u && (train.ticks_alive % kTicksPerYear) == 0u &&
            train.age_years < (std::numeric_limits<uint8_t>::max)()) {
            ++train.age_years;
        }

        if (train.wait_ticks_at_station > 0u) {
            --train.wait_ticks_at_station;
            continue;
        }

        if (!train.orders.empty()) {
            if (train.current_order_index >= train.orders.size()) {
                train.current_order_index = 0;
            }
            const bool stale_planned =
                train.planned_route_index < train.planned_route.size() &&
                !IsActiveEdge(track_network_, train.planned_route[train.planned_route_index]);
            if (train.planned_route.empty() ||
                train.planned_route_index >= train.planned_route.size() ||
                stale_planned) {
                (void)PlanRouteToStation(train, train.orders[train.current_order_index].station);
            }
        }

        if (train.braking && !train.stopped && IsActiveEdge(track_network_, train.current_edge)) {
            const DirectedEdge& cur_edge = track_network_.GetEdge(train.current_edge);
            const uint32_t step_dist = StepDistanceForHeading(train.heading);
            if (train.edge_progress + step_dist <= cur_edge.length_progress) {
                train.braking = false;
            } else {
                const EdgeId next_edge = PeekNextEdge(train, track_network_);
                if (next_edge.IsValid() &&
                    signal_pathfinder_.CanEnterEdge(
                        track_network_, train.current_edge, next_edge, train.id, scratch_occupancy_)) {
                    train.braking = false;
                }
            }
        }

        const EdgeId prev_edge = train.current_edge;
        const uint32_t prev_edge_progress = train.edge_progress;

        kinematics_.UpdateTrainSpeed(train, track_network_);
        (void)kinematics_.AdvanceTrainPosition(
            train, track_network_, &signal_pathfinder_, scratch_occupancy_);

        if (my_occ_idx < scratch_occupancy_.size()) {
            scratch_occupancy_[my_occ_idx].current_edge = train.current_edge;
            scratch_occupancy_[my_occ_idx].occupied_edges = std::span<const EdgeId>(
                train.occupied_edges.data(), train.occupied_edges.size());
        }
        signal_pathfinder_.ReevaluateSignals(track_network_, scratch_occupancy_);

        if (!train.orders.empty() && IsActiveEdge(track_network_, train.current_edge)) {
            const OrderEntry& order = train.orders[train.current_order_index];
            if (order.station.IsValid() && order.station.value < station_manager_.StationCount()) {
                Station& station = station_manager_.GetStation(order.station);
                if (station.active) {
                    bool arrived = false;
                    if (train.current_edge == prev_edge) {
                        const DirectedEdge& cur_edge = track_network_.GetEdge(train.current_edge);
                        const bool reached_end =
                            cur_edge.end_tile == station.tile &&
                            train.edge_progress >= cur_edge.length_progress &&
                            prev_edge_progress < cur_edge.length_progress;
                        const bool entered_start =
                            cur_edge.start_tile == station.tile &&
                            train.ticks_alive == 1u &&
                            train.total_head_distance == 0u;
                        arrived = reached_end || entered_start;
                    } else {
                        if (IsActiveEdge(track_network_, prev_edge)) {
                            const DirectedEdge& prev = track_network_.GetEdge(prev_edge);
                            if (prev.end_tile == station.tile &&
                                prev_edge_progress < prev.length_progress) {
                                arrived = true;
                            }
                        }
                        if (!arrived) {
                            size_t start_idx = 0u;
                            for (size_t i = 0u; i < train.occupied_edges.size(); ++i) {
                                if (train.occupied_edges[i] == prev_edge) {
                                    start_idx = i + 1u;
                                    break;
                                }
                            }
                            for (size_t i = start_idx; i < train.occupied_edges.size(); ++i) {
                                const EdgeId e_id = train.occupied_edges[i];
                                if (!IsActiveEdge(track_network_, e_id)) {
                                    continue;
                                }
                                const DirectedEdge& e = track_network_.GetEdge(e_id);
                                const bool is_cur =
                                    (e_id == train.current_edge &&
                                     i + 1u == train.occupied_edges.size());
                                if (e.start_tile == station.tile ||
                                    (e_id != train.current_edge && e.end_tile == station.tile) ||
                                    (is_cur && e.end_tile == station.tile &&
                                     train.edge_progress >= e.length_progress)) {
                                    arrived = true;
                                    break;
                                }
                            }
                        }
                    }

                    if (arrived) {
                        ProcessStationArrival(train, order, station);
                    }
                }
            }
        }
    }

    // Phase 7b: Update active road vehicles (buses & trucks).
    for (RoadVehicleState& rv : road_vehicles_) {
        if (!rv.active || rv.stopped || rv.route_tiles.size() < 2u) {
            continue;
        }
        ++rv.transit_ticks;
        rv.sub_progress = static_cast<uint16_t>(rv.sub_progress + rv.speed);
        constexpr uint16_t kRoadTileProgress = static_cast<uint16_t>(TILE_SIZE * 16);
        if (rv.sub_progress >= kRoadTileProgress) {
            rv.sub_progress = static_cast<uint16_t>(rv.sub_progress - kRoadTileProgress);
            rv.current_tile = rv.target_tile;

            const bool at_end = (!rv.reverse_dir && rv.route_index + 1u >= rv.route_tiles.size()) ||
                                (rv.reverse_dir && rv.route_index == 0u);
            if (at_end) {
                // Deliver cargo at endpoint & pick up return load
                if (rv.cargo_amount > 0u) {
                    const uint32_t dist = ManhattanDistance(rv.origin_tile, rv.current_tile);
                    const uint16_t periods = static_cast<uint16_t>(
                        rv.transit_ticks / static_cast<uint32_t>(CARGO_AGING_TICKS));
                    const int64_t payout = economy_.CalculateCargoPayout(
                        rv.cargo_type,
                        rv.cargo_amount,
                        dist,
                        periods,
                        economy_.GetCurrentPayment(rv.cargo_type));
                    if (rv.owner.IsValid() && rv.owner.value < companies_.size() &&
                        companies_[rv.owner.value].active) {
                        companies_[rv.owner.value].cash += payout;
                        companies_[rv.owner.value].current_month_income += payout;
                        companies_[rv.owner.value].current_year_ledger.train_income += payout;
                        companies_[rv.owner.value].total_delivered_units += rv.cargo_amount;
                    }
                    RecordMoneyEvent(rv.current_tile, payout);
                }
                rv.origin_tile = rv.current_tile;
                rv.transit_ticks = 0u;
                rv.cargo_amount = rv.cargo_capacity;
                if (rv.orders.size() >= 2u) {
                    rv.current_order_index = (rv.current_order_index + 1u) % static_cast<uint32_t>(rv.orders.size());
                    auto has_road = [&](int32_t rx, int32_t ry) {
                        for (const RoadTile& rt : road_tiles_) {
                            if (rt.active && rt.tile.x == rx && rt.tile.y == ry) return true;
                        }
                        return false;
                    };
                    auto snap_road = [&](TileCoord t) -> TileCoord {
                        if (has_road(t.x, t.y)) return t;
                        static constexpr int32_t kDx[4] = {1, -1, 0, 0};
                        static constexpr int32_t kDy[4] = {0, 0, 1, -1};
                        for (int d = 0; d < 4; ++d) {
                            if (has_road(t.x + kDx[d], t.y + kDy[d])) return TileCoord{t.x + kDx[d], t.y + kDy[d], t.z};
                        }
                        return t;
                    };
                    const TileCoord start_t = snap_road(rv.current_tile);
                    const TileCoord goal_t = snap_road(rv.orders[rv.current_order_index]);
                    std::vector<TileCoord> q{start_t};
                    std::vector<int32_t> parent{-1};
                    int32_t found_idx = -1;
                    for (size_t qi = 0; qi < q.size() && qi < 512u; ++qi) {
                        if (q[qi].x == goal_t.x && q[qi].y == goal_t.y) { found_idx = static_cast<int32_t>(qi); break; }
                        static constexpr int32_t kDx[4] = {1, -1, 0, 0};
                        static constexpr int32_t kDy[4] = {0, 0, 1, -1};
                        for (int d = 0; d < 4; ++d) {
                            const int32_t nx = q[qi].x + kDx[d];
                            const int32_t ny = q[qi].y + kDy[d];
                            if (!has_road(nx, ny)) continue;
                            bool seen = false;
                            for (const TileCoord& qt : q) { if (qt.x == nx && qt.y == ny) { seen = true; break; } }
                            if (!seen) {
                                q.push_back(TileCoord{nx, ny, (world_map_.Width() > 0) ? world_map_.GetHeight({nx, ny, 0}) : uint8_t{1}});
                                parent.push_back(static_cast<int32_t>(qi));
                            }
                        }
                    }
                    bool routed = false;
                    if (found_idx >= 0) {
                        std::vector<TileCoord> path;
                        for (int32_t p = found_idx; p >= 0; p = parent[p]) path.push_back(q[p]);
                        std::reverse(path.begin(), path.end());
                        if (path.size() >= 2u) {
                            rv.route_tiles = std::move(path);
                            rv.route_index = 0u;
                            rv.reverse_dir = false;
                            routed = true;
                        }
                    }
                    if (!routed) {
                        rv.reverse_dir = !rv.reverse_dir;
                    }
                } else {
                    rv.reverse_dir = !rv.reverse_dir;
                }
            }

            if (!rv.reverse_dir) {
                if (rv.route_index + 1u < rv.route_tiles.size()) {
                    ++rv.route_index;
                }
            } else {
                if (rv.route_index > 0u) {
                    --rv.route_index;
                }
            }
            rv.target_tile = rv.route_tiles[rv.route_index];

            const int32_t dx = rv.target_tile.x - rv.current_tile.x;
            const int32_t dy = rv.target_tile.y - rv.current_tile.y;
            if (dx > 0) rv.heading = Direction::E;
            else if (dx < 0) rv.heading = Direction::W;
            else if (dy > 0) rv.heading = Direction::S;
            else if (dy < 0) rv.heading = Direction::N;
        }
    }

    // Phase 8: Advance simulation tick counter.
    ++current_tick_;
}

void SimulationEngine::BuildRenderSnapshot(RenderSnapshot& out, double alpha) const {
    out.current_tick = current_tick_;
    out.alpha = alpha;
    out.year = year_;
    out.month = month_;
    out.day = day_;

    double clamped_alpha = 0.0;
    if (std::isfinite(alpha)) {
        clamped_alpha = std::clamp(alpha, 0.0, 1.0);
    }

    out.trains.clear();
    out.trains.reserve(trains_.size());
    for (const TrainState& train : trains_) {
        if (!train.active) {
            continue;
        }
        TrainRenderInfo info{};
        info.id = train.id;
        info.owner = train.owner;
        info.sub_tile = train.sub_tile;
        info.heading = train.heading;
        info.cur_speed = train.cur_speed;
        info.reliability = train.reliability;

        const uint32_t advance_speed = (static_cast<uint32_t>(train.cur_speed) * 3u) / 4u;
        const double alpha_step = (!train.stopped && !train.braking)
            ? (clamped_alpha * static_cast<double>(advance_speed))
            : 0.0;
        info.interpolated_head_distance =
            static_cast<double>(train.total_head_distance + train.progress) + alpha_step;

        kinematics_.SampleCars(train, track_network_, alpha, info.cars);
        out.trains.push_back(std::move(info));
    }

    out.stations.clear();
    out.stations.reserve(station_manager_.StationCount());
    for (const Station& station : station_manager_.Stations()) {
        if (!station.active) {
            continue;
        }
        StationRenderInfo info{};
        info.id = station.id;
        info.owner = station.owner;
        info.tile = station.tile;
        info.waiting_cargo = station.waiting_cargo;
        info.ratings = station.ratings;
        out.stations.push_back(info);
    }

    out.signals.clear();
    for (const DirectedEdge& edge : track_network_.Edges()) {
        if (!edge.active || edge.signal_kind == SignalKind::None) {
            continue;
        }
        SignalRenderInfo info{};
        info.edge_id = edge.id;
        info.tile = edge.start_tile;
        info.heading = edge.heading;
        info.kind = edge.signal_kind;
        info.aspect = edge.signal_aspect;
        out.signals.push_back(info);
    }

    out.towns.clear();
    out.towns.reserve(towns_.size());
    for (const TownState& town : towns_) {
        if (!town.active) continue;
        out.towns.push_back(TownRenderInfo{town.id, town.tile, town.population});
    }

    out.industries.clear();
    out.industries.reserve(industries_.size());
    for (const IndustryState& ind : industries_) {
        if (!ind.active) continue;
        out.industries.push_back(IndustryRenderInfo{ind.id, ind.tile, ind.output_cargo, ind.production_per_cycle});
    }

    out.companies.clear();
    out.companies.reserve(companies_.size());
    for (const CompanyState& comp : companies_) {
        if (!comp.active) continue;
        out.companies.push_back(CompanyRenderInfo{
            comp.id,
            comp.cash,
            comp.loan,
            comp.max_loan,
            comp.last_month_income,
            comp.last_month_expenses,
            comp.total_delivered_units,
            comp.current_year_ledger,
            comp.last_year_ledger,
            comp.has_hq,
            comp.hq_tile,
        });
    }

    out.depots.clear();
    out.depots.reserve(depots_.size());
    for (const DepotState& d : depots_) {
        if (!d.active) continue;
        out.depots.push_back(DepotRenderInfo{d.id, d.owner, d.tile, d.facing});
    }

    out.roads.clear();
    out.roads.reserve(road_tiles_.size());
    for (const RoadTile& r : road_tiles_) {
        if (!r.active) continue;
        out.roads.push_back(RoadRenderInfo{r.tile});
    }

    out.road_depots.clear();
    out.road_depots.reserve(road_depots_.size());
    for (const RoadDepotState& rd : road_depots_) {
        if (!rd.active) continue;
        out.road_depots.push_back(RoadDepotRenderInfo{rd.id, rd.owner, rd.tile, rd.facing});
    }

    out.road_vehicles.clear();
    out.road_vehicles.reserve(road_vehicles_.size());
    for (const RoadVehicleState& rv : road_vehicles_) {
        if (!rv.active) continue;
        const double frac = std::clamp(
            static_cast<double>(rv.sub_progress) / static_cast<double>(TILE_SIZE * 16),
            0.0, 1.0);
        const double sx0 = static_cast<double>(rv.current_tile.x * TILE_SIZE + TILE_SIZE / 2);
        const double sy0 = static_cast<double>(rv.current_tile.y * TILE_SIZE + TILE_SIZE / 2);
        const double sx1 = static_cast<double>(rv.target_tile.x * TILE_SIZE + TILE_SIZE / 2);
        const double sy1 = static_cast<double>(rv.target_tile.y * TILE_SIZE + TILE_SIZE / 2);
        const SubTileCoord st{
            static_cast<int32_t>(std::llround(sx0 + (sx1 - sx0) * frac)),
            static_cast<int32_t>(std::llround(sy0 + (sy1 - sy0) * frac)),
            static_cast<int32_t>(rv.current_tile.z) * TILE_HEIGHT,
        };
        out.road_vehicles.push_back(RoadVehicleRenderInfo{
            rv.id, rv.owner, rv.kind, st, rv.heading, rv.speed, rv.cargo_amount,
            rv.stopped, static_cast<uint32_t>(rv.orders.size())});
    }

    out.recent_money_events = money_events_;
}

void SimulationEngine::SaveState(std::vector<uint8_t>& out_bytes) const {
    out_bytes.clear();
    BinaryWriter w(out_bytes);

    w.WriteBytes(std::span<const uint8_t>(kSaveMagic.data(), kSaveMagic.size()));
    w.WriteU32(kSaveVersion);

    w.WriteI64(current_tick_);
    w.WriteU8(tick_in_day_);
    w.WriteU8(day_);
    w.WriteU8(month_);
    w.WriteI32(year_);
    w.WriteU64(cached_topology_version_);
    w.WriteBool(economy_costs_enabled_);

    rng_.Serialize(w);
    command_queue_.Serialize(w);
    economy_.Serialize(w);
    world_map_.Serialize(w);
    track_network_.Serialize(w);
    station_manager_.Serialize(w);
    signal_pathfinder_.Serialize(w);

    w.WriteU32(static_cast<uint32_t>(trains_.size()));
    for (const TrainState& train : trains_) {
        train.Serialize(w);
    }

    w.WriteU32(static_cast<uint32_t>(companies_.size()));
    for (const CompanyState& company : companies_) {
        w.WriteU8(company.id.value);
        w.WriteI64(company.cash);
        w.WriteI64(company.loan);
        w.WriteI64(company.max_loan);
        w.WriteI64(company.current_month_income);
        w.WriteI64(company.current_month_expenses);
        w.WriteI64(company.last_month_income);
        w.WriteI64(company.last_month_expenses);
        w.WriteU64(company.total_delivered_units);
        w.WriteI64(company.current_year_ledger.construction);
        w.WriteI64(company.current_year_ledger.new_vehicles);
        w.WriteI64(company.current_year_ledger.train_running);
        w.WriteI64(company.current_year_ledger.train_income);
        w.WriteI64(company.current_year_ledger.loan_interest);
        w.WriteI64(company.last_year_ledger.construction);
        w.WriteI64(company.last_year_ledger.new_vehicles);
        w.WriteI64(company.last_year_ledger.train_running);
        w.WriteI64(company.last_year_ledger.train_income);
        w.WriteI64(company.last_year_ledger.loan_interest);
        w.WriteBool(company.has_hq);
        WriteTileCoord(w, company.hq_tile);
        w.WriteBool(company.active);
    }

    w.WriteU32(static_cast<uint32_t>(industries_.size()));
    for (const IndustryState& industry : industries_) {
        w.WriteU32(industry.id.value);
        WriteTileCoord(w, industry.tile);
        w.WriteU8(industry.output_cargo.value);
        w.WriteU16(industry.production_per_cycle);
        w.WriteBool(industry.active);
    }

    w.WriteU32(static_cast<uint32_t>(towns_.size()));
    for (const TownState& town : towns_) {
        w.WriteU32(town.id.value);
        WriteTileCoord(w, town.tile);
        w.WriteU32(town.population);
        w.WriteBool(town.active);
    }

    w.WriteU32(static_cast<uint32_t>(depots_.size()));
    for (const DepotState& depot : depots_) {
        w.WriteU32(depot.id);
        w.WriteU8(depot.owner.value);
        WriteTileCoord(w, depot.tile);
        w.WriteU8(static_cast<uint8_t>(depot.facing));
        w.WriteBool(depot.active);
    }

    w.WriteU32(static_cast<uint32_t>(road_tiles_.size()));
    for (const RoadTile& r : road_tiles_) {
        WriteTileCoord(w, r.tile);
        w.WriteBool(r.active);
    }

    w.WriteU32(static_cast<uint32_t>(road_depots_.size()));
    for (const RoadDepotState& rd : road_depots_) {
        w.WriteU32(rd.id);
        w.WriteU8(rd.owner.value);
        WriteTileCoord(w, rd.tile);
        w.WriteU8(static_cast<uint8_t>(rd.facing));
        w.WriteBool(rd.active);
    }

    w.WriteU32(static_cast<uint32_t>(road_vehicles_.size()));
    for (const RoadVehicleState& rv : road_vehicles_) {
        w.WriteU32(rv.id);
        w.WriteU8(rv.owner.value);
        w.WriteU8(static_cast<uint8_t>(rv.kind));
        w.WriteU8(rv.cargo_type.value);
        w.WriteU16(rv.cargo_capacity);
        w.WriteU16(rv.cargo_amount);
        WriteTileCoord(w, rv.origin_tile);
        w.WriteU32(rv.transit_ticks);
        WriteTileCoord(w, rv.current_tile);
        WriteTileCoord(w, rv.target_tile);
        w.WriteU8(static_cast<uint8_t>(rv.heading));
        w.WriteU16(rv.sub_progress);
        w.WriteU16(rv.speed);
        w.WriteU32(static_cast<uint32_t>(rv.route_tiles.size()));
        for (const TileCoord& rt : rv.route_tiles) {
            WriteTileCoord(w, rt);
        }
        w.WriteU32(rv.route_index);
        w.WriteBool(rv.reverse_dir);
        w.WriteBool(rv.stopped);
        w.WriteU32(static_cast<uint32_t>(rv.orders.size()));
        for (const TileCoord& ot : rv.orders) {
            WriteTileCoord(w, ot);
        }
        w.WriteU32(rv.current_order_index);
        w.WriteBool(rv.active);
    }
}

bool SimulationEngine::LoadState(std::span<const uint8_t> bytes) {
    BinaryReader r(bytes);

    std::array<uint8_t, 8> magic{};
    uint32_t version = 0u;
    if (!r.ReadBytes(std::span<uint8_t>(magic.data(), magic.size())) ||
        !r.ReadU32(version)) {
        return false;
    }
    if (magic != kSaveMagic || version != kSaveVersion) {
        return false;
    }

    int64_t loaded_tick = 0;
    uint8_t loaded_tick_in_day = 0;
    uint8_t loaded_day = 0;
    uint8_t loaded_month = 0;
    int32_t loaded_year = ORIGINAL_BASE_YEAR;
    uint64_t loaded_topo_version = 0;
    bool loaded_economy_costs = false;

    if (!r.ReadI64(loaded_tick) ||
        !r.ReadU8(loaded_tick_in_day) ||
        !r.ReadU8(loaded_day) ||
        !r.ReadU8(loaded_month) ||
        !r.ReadI32(loaded_year) ||
        !r.ReadU64(loaded_topo_version) ||
        !r.ReadBool(loaded_economy_costs)) {
        return false;
    }
    if (loaded_tick < 0 ||
        loaded_tick_in_day >= DAY_TICKS ||
        loaded_month >= MONTHS_IN_YEAR ||
        loaded_day >= kDaysInMonth[loaded_month]) {
        return false;
    }

    Pcg32 loaded_rng{};
    CommandQueue loaded_queue{};
    ClassicV1Economy loaded_economy{};
    WorldMap loaded_map{};
    TrackNetwork loaded_track{};
    StationManager loaded_stations{};
    SignalPathfinder loaded_signals{};

    if (!loaded_rng.Deserialize(r) ||
        !loaded_queue.Deserialize(r) ||
        !loaded_economy.Deserialize(r) ||
        !loaded_map.Deserialize(r) ||
        !loaded_track.Deserialize(r) ||
        !loaded_stations.Deserialize(r) ||
        !loaded_signals.Deserialize(r)) {
        return false;
    }

    uint32_t train_count = 0u;
    if (!r.ReadU32(train_count) ||
        static_cast<size_t>(train_count) > r.Remaining() / TrainState::kMinSerializedBytes) {
        return false;
    }
    std::vector<TrainState> loaded_trains;
    loaded_trains.reserve(train_count);
    for (uint32_t i = 0u; i < train_count; ++i) {
        TrainState train{};
        if (!train.Deserialize(r)) {
            return false;
        }
        loaded_trains.push_back(std::move(train));
    }

    uint32_t company_count = 0u;
    if (!r.ReadU32(company_count) ||
        static_cast<size_t>(company_count) > r.Remaining() / kMinCompanyBytes) {
        return false;
    }
    std::vector<CompanyState> loaded_companies;
    loaded_companies.reserve(company_count);
    for (uint32_t i = 0u; i < company_count; ++i) {
        CompanyState company{};
        if (!r.ReadU8(company.id.value) ||
            !r.ReadI64(company.cash) ||
            !r.ReadI64(company.loan) ||
            !r.ReadI64(company.max_loan) ||
            !r.ReadI64(company.current_month_income) ||
            !r.ReadI64(company.current_month_expenses) ||
            !r.ReadI64(company.last_month_income) ||
            !r.ReadI64(company.last_month_expenses) ||
            !r.ReadU64(company.total_delivered_units) ||
            !r.ReadI64(company.current_year_ledger.construction) ||
            !r.ReadI64(company.current_year_ledger.new_vehicles) ||
            !r.ReadI64(company.current_year_ledger.train_running) ||
            !r.ReadI64(company.current_year_ledger.train_income) ||
            !r.ReadI64(company.current_year_ledger.loan_interest) ||
            !r.ReadI64(company.last_year_ledger.construction) ||
            !r.ReadI64(company.last_year_ledger.new_vehicles) ||
            !r.ReadI64(company.last_year_ledger.train_running) ||
            !r.ReadI64(company.last_year_ledger.train_income) ||
            !r.ReadI64(company.last_year_ledger.loan_interest) ||
            !r.ReadBool(company.has_hq) ||
            !ReadTileCoord(r, company.hq_tile) ||
            !r.ReadBool(company.active)) {
            return false;
        }
        loaded_companies.push_back(company);
    }

    uint32_t industry_count = 0u;
    if (!r.ReadU32(industry_count) ||
        static_cast<size_t>(industry_count) > r.Remaining() / kMinIndustryBytes) {
        return false;
    }
    std::vector<IndustryState> loaded_industries;
    loaded_industries.reserve(industry_count);
    for (uint32_t i = 0u; i < industry_count; ++i) {
        IndustryState industry{};
        if (!r.ReadU32(industry.id.value) ||
            !ReadTileCoord(r, industry.tile) ||
            !r.ReadU8(industry.output_cargo.value) ||
            !r.ReadU16(industry.production_per_cycle) ||
            !r.ReadBool(industry.active)) {
            return false;
        }
        loaded_industries.push_back(industry);
    }

    uint32_t town_count = 0u;
    if (!r.ReadU32(town_count) ||
        static_cast<size_t>(town_count) > r.Remaining() / kMinTownBytes) {
        return false;
    }
    std::vector<TownState> loaded_towns;
    loaded_towns.reserve(town_count);
    for (uint32_t i = 0u; i < town_count; ++i) {
        TownState town{};
        if (!r.ReadU32(town.id.value) ||
            !ReadTileCoord(r, town.tile) ||
            !r.ReadU32(town.population) ||
            !r.ReadBool(town.active)) {
            return false;
        }
        loaded_towns.push_back(town);
    }

    uint32_t depot_count = 0u;
    if (!r.ReadU32(depot_count) ||
        static_cast<size_t>(depot_count) > r.Remaining() / kMinDepotBytes) {
        return false;
    }
    std::vector<DepotState> loaded_depots;
    loaded_depots.reserve(depot_count);
    for (uint32_t i = 0u; i < depot_count; ++i) {
        DepotState depot{};
        uint8_t facing_raw = 0u;
        if (!r.ReadU32(depot.id) ||
            !r.ReadU8(depot.owner.value) ||
            !ReadTileCoord(r, depot.tile) ||
            !r.ReadU8(facing_raw) ||
            !r.ReadBool(depot.active)) {
            return false;
        }
        depot.facing = (facing_raw <= 7u) ? static_cast<Direction>(facing_raw) : Direction::E;
        loaded_depots.push_back(depot);
    }

    uint32_t road_count = 0u;
    if (!r.ReadU32(road_count) || static_cast<size_t>(road_count) > r.Remaining() / kMinRoadTileBytes) {
        return false;
    }
    std::vector<RoadTile> loaded_roads;
    loaded_roads.reserve(road_count);
    for (uint32_t i = 0u; i < road_count; ++i) {
        RoadTile rt{};
        if (!ReadTileCoord(r, rt.tile) || !r.ReadBool(rt.active)) {
            return false;
        }
        loaded_roads.push_back(rt);
    }

    uint32_t rd_count = 0u;
    if (!r.ReadU32(rd_count) || static_cast<size_t>(rd_count) > r.Remaining() / kMinRoadDepotBytes) {
        return false;
    }
    std::vector<RoadDepotState> loaded_road_depots;
    loaded_road_depots.reserve(rd_count);
    for (uint32_t i = 0u; i < rd_count; ++i) {
        RoadDepotState rd{};
        uint8_t facing_raw = 0u;
        if (!r.ReadU32(rd.id) || !r.ReadU8(rd.owner.value) || !ReadTileCoord(r, rd.tile) ||
            !r.ReadU8(facing_raw) || !r.ReadBool(rd.active)) {
            return false;
        }
        rd.facing = (facing_raw <= 7u) ? static_cast<Direction>(facing_raw) : Direction::E;
        loaded_road_depots.push_back(rd);
    }

    uint32_t rv_count = 0u;
    if (!r.ReadU32(rv_count) || static_cast<size_t>(rv_count) > r.Remaining() / kMinRoadVehicleBytes) {
        return false;
    }
    std::vector<RoadVehicleState> loaded_rvs;
    loaded_rvs.reserve(rv_count);
    for (uint32_t i = 0u; i < rv_count; ++i) {
        RoadVehicleState rv{};
        uint8_t kind_raw = 0u;
        uint8_t head_raw = 0u;
        uint32_t rt_len = 0u;
        if (!r.ReadU32(rv.id) || !r.ReadU8(rv.owner.value) || !r.ReadU8(kind_raw) ||
            !r.ReadU8(rv.cargo_type.value) || !r.ReadU16(rv.cargo_capacity) || !r.ReadU16(rv.cargo_amount) ||
            !ReadTileCoord(r, rv.origin_tile) || !r.ReadU32(rv.transit_ticks) ||
            !ReadTileCoord(r, rv.current_tile) || !ReadTileCoord(r, rv.target_tile) ||
            !r.ReadU8(head_raw) || !r.ReadU16(rv.sub_progress) || !r.ReadU16(rv.speed) ||
            !r.ReadU32(rt_len) || static_cast<size_t>(rt_len) > r.Remaining() / 9u) {
            return false;
        }
        rv.kind = (kind_raw == 1u) ? RoadVehicleKind::Truck : RoadVehicleKind::Bus;
        rv.heading = (head_raw <= 7u) ? static_cast<Direction>(head_raw) : Direction::E;
        rv.route_tiles.resize(rt_len);
        for (uint32_t j = 0u; j < rt_len; ++j) {
            if (!ReadTileCoord(r, rv.route_tiles[j])) return false;
        }
        uint32_t ord_len = 0u;
        if (!r.ReadU32(rv.route_index) || !r.ReadBool(rv.reverse_dir) || !r.ReadBool(rv.stopped) ||
            !r.ReadU32(ord_len) || static_cast<size_t>(ord_len) > r.Remaining() / 9u) {
            return false;
        }
        rv.orders.resize(ord_len);
        for (uint32_t j = 0u; j < ord_len; ++j) {
            if (!ReadTileCoord(r, rv.orders[j])) return false;
        }
        if (!r.ReadU32(rv.current_order_index) || !r.ReadBool(rv.active)) {
            return false;
        }
        loaded_rvs.push_back(std::move(rv));
    }

    if (!r.Ok() || r.Remaining() != 0u) {
        return false;
    }

    current_tick_ = loaded_tick;
    tick_in_day_ = loaded_tick_in_day;
    day_ = loaded_day;
    month_ = loaded_month;
    year_ = loaded_year;
    cached_topology_version_ = loaded_topo_version;
    economy_costs_enabled_ = loaded_economy_costs;

    rng_ = loaded_rng;
    command_queue_ = std::move(loaded_queue);
    economy_ = loaded_economy;
    world_map_ = std::move(loaded_map);
    track_network_ = std::move(loaded_track);
    station_manager_ = std::move(loaded_stations);
    signal_pathfinder_ = std::move(loaded_signals);

    trains_ = std::move(loaded_trains);
    companies_ = std::move(loaded_companies);
    industries_ = std::move(loaded_industries);
    towns_ = std::move(loaded_towns);
    depots_ = std::move(loaded_depots);
    road_tiles_ = std::move(loaded_roads);
    road_depots_ = std::move(loaded_road_depots);
    road_vehicles_ = std::move(loaded_rvs);
    ++road_version_;

    pathfinder_scratch_.EnsureCapacity(track_network_.NodeCount(), track_network_.EdgeCount());
    if (scratch_occupancy_.capacity() < trains_.size()) {
        scratch_occupancy_.reserve(trains_.size());
    }

    return true;
}

uint64_t SimulationEngine::ComputeStateHash() const {
    std::vector<uint8_t> bytes;
    SaveState(bytes);
    Fnv1a64 hasher;
    hasher.Update(bytes);
    return hasher.Digest();
}

SimulationRunner::SimulationRunner(SimulationEngine& engine,
                                   uint32_t max_ticks_per_frame) noexcept
    : engine_(engine),
      max_ticks_per_frame_(max_ticks_per_frame) {}

uint32_t SimulationRunner::Update(double delta_seconds) {
    if (!std::isfinite(delta_seconds) || delta_seconds <= 0.0) {
        return 0u;
    }

    accumulator_ += delta_seconds;
    uint32_t ticks_executed = 0u;
    while (accumulator_ >= TICK_DURATION_SECONDS && ticks_executed < max_ticks_per_frame_) {
        accumulator_ -= TICK_DURATION_SECONDS;
        engine_.StepTick();
        ++ticks_executed;
    }

    alpha_ = std::clamp(accumulator_ / TICK_DURATION_SECONDS, 0.0, 0.999999999);
    return ticks_executed;
}

void SimulationRunner::CaptureSnapshot(RenderSnapshot& out) const {
    engine_.BuildRenderSnapshot(out, alpha_);
}

}  // namespace ttd3d::sim
