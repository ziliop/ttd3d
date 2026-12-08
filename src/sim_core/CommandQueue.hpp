#pragma once

#include "sim_core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ttd3d::sim {

enum class CommandType : uint16_t {
    BuildTrackEdge = 0,
    RemoveTrackEdge = 1,
    PlaceSignal = 2,
    RemoveSignal = 3,
    BuildStation = 4,
    BuyTrain = 5,
    SellTrain = 6,
    SetTrainOrders = 7,
    StartStopTrain = 8,
    BorrowRepayLoan = 9,
    RaiseLand = 10,
    LowerLand = 11,
    LevelLand = 12,
    PlantTree = 13,
    BuildDepot = 14,
    AttachWagon = 15,
    ReverseTrain = 16,
    SendTrainToDepot = 17,
    BuildHQ = 18,
    BuildRoad = 19,
    RemoveRoad = 20,
    BuildRoadDepot = 21,
    BuyRoadVehicle = 22,
    ToggleRoadVehicleStop = 23,
    AddRoadVehicleOrder = 24,
    ClearRoadVehicleOrders = 25,
    SellRoadVehicle = 26,
    ClearTrainOrders = 27,
};

struct OrderEntry {
    StationId station{};
    bool load_any = true;
    bool unload_any = true;

    constexpr bool operator==(const OrderEntry&) const noexcept = default;
};

struct SimCommand {
    int64_t execute_tick = 0;
    uint32_t sequence_id = 0;
    CompanyId company{0};
    CommandType type = CommandType::BuildTrackEdge;

    TileCoord tile_a{};
    TileCoord tile_b{};
    NodeId node_a{};
    NodeId node_b{};
    EdgeId edge_id{};
    TrainId train_id{};
    StationId station_id{};
    TownId town_id{};

    Direction direction = Direction::N;
    uint8_t slope = 0;
    uint8_t signal_kind = 0;
    CargoTypeId cargo_type{0};
    uint8_t num_cars = 1;
    uint16_t car_capacity = 40;
    uint16_t max_speed = 100;
    uint16_t vehicle_accel = 20;
    uint16_t param1 = 0;
    uint16_t param2 = 0;
    int64_t amount = 0;
    bool flag = false;
    std::vector<OrderEntry> orders{};

    bool operator==(const SimCommand&) const = default;
};

class CommandQueue {
public:
    uint32_t Enqueue(SimCommand cmd);

    void DrainForTick(int64_t tick, std::vector<SimCommand>& out_commands);

    [[nodiscard]] size_t PendingCount() const noexcept { return pending_.size(); }
    [[nodiscard]] uint32_t NextSequenceId() const noexcept { return next_sequence_id_; }

    void Clear() noexcept {
        pending_.clear();
        next_sequence_id_ = 0;
    }

    void Serialize(BinaryWriter& w) const;
    bool Deserialize(BinaryReader& r);

private:
    std::vector<SimCommand> pending_{};
    uint32_t next_sequence_id_ = 0;
};

}  // namespace ttd3d::sim
