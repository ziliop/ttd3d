#pragma once

#include "sim_core/CommandQueue.hpp"
#include "sim_core/TrackNetwork.hpp"
#include "sim_core/TtdConstants.hpp"
#include "sim_core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ttd3d::sim {

struct TrainCar {
    static constexpr size_t kMinSerializedBytes = 22u;

    uint32_t length_progress = 8u * TILE_AXIAL_DISTANCE;
    CargoTypeId cargo_type{0};
    uint16_t cargo_capacity = 40;
    uint16_t cargo_amount = 0;
    uint32_t cargo_transit_ticks = 0;
    TileCoord cargo_origin_tile{};

    constexpr bool operator==(const TrainCar&) const noexcept = default;

    void Serialize(BinaryWriter& w) const;
    bool Deserialize(BinaryReader& r);
};

struct TrainState {
    static constexpr size_t kMinSerializedBytes = 72u;

    TrainId id{};
    CompanyId owner{0};
    bool active = true;
    bool stopped = false;
    bool braking = false;

    uint16_t cur_speed = 0;
    uint16_t max_speed = 100;
    uint16_t tempmax = 100;
    uint8_t subspeed = 0;
    uint16_t vehicle_accel = 20;
    uint16_t progress = 0;

    EdgeId current_edge{};
    uint32_t edge_progress = 0;
    uint32_t total_head_distance = 0;
    SubTileCoord sub_tile{};
    Direction heading = Direction::N;

    uint8_t age_years = 0;
    uint8_t reliability = 100;

    std::vector<EdgeId> occupied_edges{};
    std::vector<EdgeId> planned_route{};
    uint32_t planned_route_index = 0;

    std::vector<TrainCar> cars{};
    std::vector<OrderEntry> orders{};
    uint16_t current_order_index = 0;
    uint16_t wait_ticks_at_station = 0;
    uint32_t ticks_alive = 0;

    bool operator==(const TrainState&) const = default;

    [[nodiscard]] uint32_t TotalLengthProgress() const noexcept;

    void Serialize(BinaryWriter& w) const;
    bool Deserialize(BinaryReader& r);
};

enum class AdvanceStatus : uint8_t {
    Moving = 0,
    BlockedBySignal = 1,
    ReachedDeadEnd = 2,
};

struct CarSample {
    SubTileCoord sub_tile{};
    Direction heading = Direction::N;
    uint32_t distance_along_track = 0;

    constexpr bool operator==(const CarSample&) const noexcept = default;
};

class IKinematicsModel {
public:
    virtual ~IKinematicsModel() = default;

    virtual void UpdateTrainSpeed(TrainState& train, const TrackNetwork& network) const = 0;

    virtual AdvanceStatus AdvanceTrainPosition(
        TrainState& train,
        const TrackNetwork& network,
        const ISignalQuery* signals,
        std::span<const TrainOccupancySpan> occupancy) const = 0;

    virtual void SampleCars(
        const TrainState& train,
        const TrackNetwork& network,
        double alpha,
        std::vector<CarSample>& out_cars) const = 0;
};

class ClassicV1Kinematics final : public IKinematicsModel {
public:
    void UpdateTrainSpeed(TrainState& train, const TrackNetwork& network) const override;

    AdvanceStatus AdvanceTrainPosition(
        TrainState& train,
        const TrackNetwork& network,
        const ISignalQuery* signals,
        std::span<const TrainOccupancySpan> occupancy) const override;

    void SampleCars(
        const TrainState& train,
        const TrackNetwork& network,
        double alpha,
        std::vector<CarSample>& out_cars) const override;
};

}  // namespace ttd3d::sim
