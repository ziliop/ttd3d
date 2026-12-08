#include "sim_core/Physics/TrainKinematics.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ttd3d::sim {

namespace {

constexpr size_t kMinOrderEntryBytes = 6u;

[[nodiscard]] uint32_t StepDistanceForHeading(Direction heading) noexcept {
    return IsDiagonalDirection(heading) ? TILE_AXIAL_DISTANCE : TILE_CORNER_DISTANCE;
}

void WriteEdgeVector(BinaryWriter& w, const std::vector<EdgeId>& edges) {
    w.WriteU32(static_cast<uint32_t>(edges.size()));
    for (EdgeId id : edges) {
        w.WriteU32(id.value);
    }
}

bool ReadEdgeVector(BinaryReader& r, std::vector<EdgeId>& out) {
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

void TrimOccupiedTailEdges(TrainState& train, const TrackNetwork& network) {
    if (train.occupied_edges.size() <= 1u) {
        return;
    }

    const uint32_t total_train_length = train.TotalLengthProgress();
    if (total_train_length == 0u) {
        const EdgeId head_edge = train.occupied_edges.back();
        train.occupied_edges.clear();
        train.occupied_edges.push_back(head_edge);
        return;
    }

    uint32_t dist_from_head = train.edge_progress;
    const size_t count = train.occupied_edges.size();
    for (size_t idx = count - 1u; idx > 0u; --idx) {
        const size_t older_idx = idx - 1u;
        if (dist_from_head > total_train_length) {
            train.occupied_edges.erase(
                train.occupied_edges.begin(),
                train.occupied_edges.begin() + static_cast<std::ptrdiff_t>(older_idx + 1u));
            return;
        }
        const EdgeId older_edge_id = train.occupied_edges[older_idx];
        if (older_edge_id.IsValid() && older_edge_id.value < network.EdgeCount()) {
            dist_from_head += network.GetEdge(older_edge_id).length_progress;
        }
    }
}

[[nodiscard]] bool IsActiveEdge(const TrackNetwork& network, EdgeId edge_id) noexcept {
    return edge_id.IsValid() &&
           edge_id.value < network.EdgeCount() &&
           network.GetEdge(edge_id).active;
}

[[nodiscard]] EdgeId SelectNextEdge(
    const TrainState& train,
    const TrackNetwork& network,
    bool& out_used_planned_route) noexcept {
    out_used_planned_route = false;

    const DirectedEdge& current = network.GetEdge(train.current_edge);
    const NodeId junction = current.to;
    if (!junction.IsValid() || junction.value >= network.NodeCount() ||
        !network.GetNode(junction).active) {
        return EdgeId::Invalid();
    }

    if (train.planned_route_index < train.planned_route.size()) {
        const EdgeId planned = train.planned_route[train.planned_route_index];
        if (IsActiveEdge(network, planned) && network.GetEdge(planned).from == junction) {
            out_used_planned_route = true;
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

[[nodiscard]] SubTileCoord InterpolateEdgeSubTile(
    const TrackNetwork& network,
    EdgeId edge_id,
    double local_dist) noexcept {
    const DirectedEdge& edge = network.GetEdge(edge_id);
    if (!edge.from.IsValid() || edge.from.value >= network.NodeCount() ||
        !edge.to.IsValid() || edge.to.value >= network.NodeCount()) {
        return SubTileCoord{};
    }

    const SubTileCoord from_sub = network.GetNode(edge.from).sub_tile;
    const SubTileCoord to_sub = network.GetNode(edge.to).sub_tile;
    if (edge.length_progress == 0u) {
        return from_sub;
    }

    double frac = local_dist / static_cast<double>(edge.length_progress);
    if (frac < 0.0) {
        frac = 0.0;
    } else if (frac > 1.0) {
        frac = 1.0;
    }

    const auto interp = [frac](int32_t a, int32_t b) noexcept -> int32_t {
        const double v = static_cast<double>(a) + static_cast<double>(b - a) * frac;
        return static_cast<int32_t>(std::llround(v));
    };

    return SubTileCoord{
        interp(from_sub.x, to_sub.x),
        interp(from_sub.y, to_sub.y),
        interp(from_sub.z, to_sub.z),
    };
}

}  // namespace

void TrainCar::Serialize(BinaryWriter& w) const {
    w.WriteU32(length_progress);
    w.WriteU8(cargo_type.value);
    w.WriteU16(cargo_capacity);
    w.WriteU16(cargo_amount);
    w.WriteU32(cargo_transit_ticks);
    w.WriteI32(cargo_origin_tile.x);
    w.WriteI32(cargo_origin_tile.y);
    w.WriteU8(cargo_origin_tile.z);
}

bool TrainCar::Deserialize(BinaryReader& r) {
    TrainCar parsed{};
    if (!r.ReadU32(parsed.length_progress) ||
        !r.ReadU8(parsed.cargo_type.value) ||
        !r.ReadU16(parsed.cargo_capacity) ||
        !r.ReadU16(parsed.cargo_amount) ||
        !r.ReadU32(parsed.cargo_transit_ticks) ||
        !r.ReadI32(parsed.cargo_origin_tile.x) ||
        !r.ReadI32(parsed.cargo_origin_tile.y) ||
        !r.ReadU8(parsed.cargo_origin_tile.z)) {
        return false;
    }
    if (!r.Ok()) {
        return false;
    }
    *this = parsed;
    return true;
}

uint32_t TrainState::TotalLengthProgress() const noexcept {
    uint32_t total = 0;
    for (const TrainCar& car : cars) {
        total += car.length_progress;
    }
    return total;
}

void TrainState::Serialize(BinaryWriter& w) const {
    w.WriteU32(id.value);
    w.WriteU8(owner.value);
    w.WriteBool(active);
    w.WriteBool(stopped);
    w.WriteBool(braking);

    w.WriteU16(cur_speed);
    w.WriteU16(max_speed);
    w.WriteU16(tempmax);
    w.WriteU8(subspeed);
    w.WriteU16(vehicle_accel);
    w.WriteU16(progress);

    w.WriteU32(current_edge.value);
    w.WriteU32(edge_progress);
    w.WriteU32(total_head_distance);
    w.WriteI32(sub_tile.x);
    w.WriteI32(sub_tile.y);
    w.WriteI32(sub_tile.z);
    w.WriteU8(static_cast<uint8_t>(heading));

    w.WriteU8(age_years);
    w.WriteU8(reliability);

    WriteEdgeVector(w, occupied_edges);
    WriteEdgeVector(w, planned_route);
    w.WriteU32(planned_route_index);

    w.WriteU32(static_cast<uint32_t>(cars.size()));
    for (const TrainCar& car : cars) {
        car.Serialize(w);
    }

    w.WriteU32(static_cast<uint32_t>(orders.size()));
    for (const OrderEntry& order : orders) {
        w.WriteU32(order.station.value);
        w.WriteBool(order.load_any);
        w.WriteBool(order.unload_any);
    }

    w.WriteU16(current_order_index);
    w.WriteU16(wait_ticks_at_station);
    w.WriteU32(ticks_alive);
}

bool TrainState::Deserialize(BinaryReader& r) {
    TrainState parsed{};
    uint8_t heading_raw = 0;

    if (!r.ReadU32(parsed.id.value) ||
        !r.ReadU8(parsed.owner.value) ||
        !r.ReadBool(parsed.active) ||
        !r.ReadBool(parsed.stopped) ||
        !r.ReadBool(parsed.braking) ||
        !r.ReadU16(parsed.cur_speed) ||
        !r.ReadU16(parsed.max_speed) ||
        !r.ReadU16(parsed.tempmax) ||
        !r.ReadU8(parsed.subspeed) ||
        !r.ReadU16(parsed.vehicle_accel) ||
        !r.ReadU16(parsed.progress) ||
        !r.ReadU32(parsed.current_edge.value) ||
        !r.ReadU32(parsed.edge_progress) ||
        !r.ReadU32(parsed.total_head_distance) ||
        !r.ReadI32(parsed.sub_tile.x) ||
        !r.ReadI32(parsed.sub_tile.y) ||
        !r.ReadI32(parsed.sub_tile.z) ||
        !r.ReadU8(heading_raw) ||
        !r.ReadU8(parsed.age_years) ||
        !r.ReadU8(parsed.reliability)) {
        return false;
    }

    if (heading_raw >= static_cast<uint8_t>(Direction::Count)) {
        return false;
    }
    parsed.heading = static_cast<Direction>(heading_raw);

    if (!ReadEdgeVector(r, parsed.occupied_edges) ||
        !ReadEdgeVector(r, parsed.planned_route) ||
        !r.ReadU32(parsed.planned_route_index)) {
        return false;
    }
    if (parsed.occupied_edges.capacity() < 32u) {
        parsed.occupied_edges.reserve(32u);
    }
    if (parsed.planned_route.capacity() < 64u) {
        parsed.planned_route.reserve(64u);
    }

    uint32_t car_count = 0;
    if (!r.ReadU32(car_count)) {
        return false;
    }
    if (static_cast<size_t>(car_count) > r.Remaining() / TrainCar::kMinSerializedBytes) {
        return false;
    }
    parsed.cars.reserve(car_count);
    for (uint32_t i = 0; i < car_count; ++i) {
        TrainCar car{};
        if (!car.Deserialize(r)) {
            return false;
        }
        parsed.cars.push_back(car);
    }

    uint32_t order_count = 0;
    if (!r.ReadU32(order_count)) {
        return false;
    }
    if (static_cast<size_t>(order_count) > r.Remaining() / kMinOrderEntryBytes) {
        return false;
    }
    parsed.orders.reserve(order_count);
    for (uint32_t i = 0; i < order_count; ++i) {
        OrderEntry order{};
        if (!r.ReadU32(order.station.value) ||
            !r.ReadBool(order.load_any) ||
            !r.ReadBool(order.unload_any)) {
            return false;
        }
        parsed.orders.push_back(order);
    }

    if (!r.ReadU16(parsed.current_order_index) ||
        !r.ReadU16(parsed.wait_ticks_at_station) ||
        !r.ReadU32(parsed.ticks_alive)) {
        return false;
    }

    if (!r.Ok()) {
        return false;
    }

    *this = std::move(parsed);
    return true;
}

void ClassicV1Kinematics::UpdateTrainSpeed(TrainState& train, const TrackNetwork& network) const {
    if (train.stopped) {
        train.cur_speed = 0;
        train.subspeed = 0;
        train.progress = 0;
        return;
    }

    int32_t accel = static_cast<int32_t>(train.vehicle_accel) * (train.braking ? -4 : 2);
    if (!train.braking && IsActiveEdge(network, train.current_edge)) {
        const SlopeType slope = network.GetEdge(train.current_edge).slope;
        if (slope == SlopeType::Up) {
            accel -= static_cast<int32_t>(train.vehicle_accel);
        } else if (slope == SlopeType::Down) {
            accel += static_cast<int32_t>(train.vehicle_accel);
        }
    }

    if (train.cur_speed > train.max_speed) {
        const int32_t decayed =
            static_cast<int32_t>(train.cur_speed) -
            static_cast<int32_t>(train.cur_speed / 10u) - 1;
        train.tempmax = static_cast<uint16_t>(
            std::max<int32_t>(decayed, static_cast<int32_t>(train.max_speed)));
    } else {
        train.tempmax = train.max_speed;
    }

    const int32_t spd = static_cast<int32_t>(train.subspeed) + accel;
    train.subspeed = static_cast<uint8_t>(spd & 0xFF);
    const int32_t next_spd = ClampValue<int32_t>(
        static_cast<int32_t>(train.cur_speed) + (spd >> 8),
        0,
        static_cast<int32_t>(train.tempmax));
    train.cur_speed = static_cast<uint16_t>(next_spd);
}

AdvanceStatus ClassicV1Kinematics::AdvanceTrainPosition(
    TrainState& train,
    const TrackNetwork& network,
    const ISignalQuery* signals,
    std::span<const TrainOccupancySpan> occupancy) const {
    if (train.stopped) {
        return AdvanceStatus::Moving;
    }
    if (!IsActiveEdge(network, train.current_edge)) {
        train.cur_speed = 0;
        train.progress = 0;
        return AdvanceStatus::ReachedDeadEnd;
    }

    if (train.occupied_edges.empty() || train.occupied_edges.back() != train.current_edge) {
        train.occupied_edges.push_back(train.current_edge);
        TrimOccupiedTailEdges(train, network);
    }

    const uint32_t advance_speed = (static_cast<uint32_t>(train.cur_speed) * 3u) / 4u;
    train.progress = static_cast<uint16_t>(static_cast<uint32_t>(train.progress) + advance_speed);

    uint32_t step_dist = StepDistanceForHeading(train.heading);
    size_t zero_length_transitions = 0u;
    const size_t max_transitions = network.EdgeCount() + 1u;

    while (train.progress >= step_dist) {
        const DirectedEdge& cur_edge = network.GetEdge(train.current_edge);
        if (train.edge_progress + step_dist > cur_edge.length_progress) {
            bool used_planned_route = false;
            const EdgeId next_edge = SelectNextEdge(train, network, used_planned_route);
            if (!next_edge.IsValid()) {
                train.cur_speed = 0;
                train.progress = 0;
                return AdvanceStatus::ReachedDeadEnd;
            }

            if (signals != nullptr &&
                !signals->CanEnterEdge(network, train.current_edge, next_edge, train.id, occupancy)) {
                train.cur_speed = 0;
                train.progress = 0;
                train.braking = true;
                return AdvanceStatus::BlockedBySignal;
            }

            if (used_planned_route) {
                ++train.planned_route_index;
            }

            const DirectedEdge& next = network.GetEdge(next_edge);
            train.current_edge = next_edge;
            train.edge_progress = 0;
            train.heading = next.heading;
            if (next.from.IsValid() && next.from.value < network.NodeCount()) {
                train.sub_tile = network.GetNode(next.from).sub_tile;
            }

            train.occupied_edges.push_back(next_edge);
            TrimOccupiedTailEdges(train, network);

            step_dist = StepDistanceForHeading(train.heading);
            if (next.length_progress < step_dist) {
                ++zero_length_transitions;
                if (zero_length_transitions > max_transitions) {
                    train.cur_speed = 0;
                    train.progress = 0;
                    return AdvanceStatus::ReachedDeadEnd;
                }
            }
            if (train.progress < step_dist) {
                break;
            }
            continue;
        }

        train.progress = static_cast<uint16_t>(train.progress - step_dist);
        train.edge_progress += step_dist;
        train.total_head_distance += step_dist;
        train.sub_tile += DirectionDelta(train.heading);
        TrimOccupiedTailEdges(train, network);
    }

    return AdvanceStatus::Moving;
}

void ClassicV1Kinematics::SampleCars(
    const TrainState& train,
    const TrackNetwork& network,
    double alpha,
    std::vector<CarSample>& out_cars) const {
    out_cars.clear();
    if (train.cars.empty()) {
        return;
    }
    out_cars.reserve(train.cars.size());

    double clamped_alpha = 0.0;
    if (std::isfinite(alpha)) {
        clamped_alpha = std::clamp(alpha, 0.0, 1.0);
    }

    const uint32_t advance_speed = (static_cast<uint32_t>(train.cur_speed) * 3u) / 4u;
    const double alpha_step =
        (!train.stopped && !train.braking)
            ? (clamped_alpha * static_cast<double>(advance_speed))
            : 0.0;

    const double head_distance =
        static_cast<double>(train.total_head_distance + train.progress) + alpha_step;

    const bool has_occupied = !train.occupied_edges.empty();
    const bool has_valid_head = has_occupied
        ? IsActiveEdge(network, train.occupied_edges.back())
        : IsActiveEdge(network, train.current_edge);

    if (!has_valid_head) {
        double car_offset = 0.0;
        for (const TrainCar& car : train.cars) {
            const double raw_dist = std::max(0.0, head_distance - car_offset);
            out_cars.push_back(CarSample{
                train.sub_tile,
                train.heading,
                static_cast<uint32_t>(raw_dist),
            });
            car_offset += static_cast<double>(car.length_progress);
        }
        return;
    }

    const EdgeId fallback_edges[1] = {train.current_edge};
    const std::span<const EdgeId> edges_span = has_occupied
        ? std::span<const EdgeId>(train.occupied_edges.data(), train.occupied_edges.size())
        : std::span<const EdgeId>(fallback_edges, 1u);

    size_t edge_idx = edges_span.size() - 1u;
    double pos_in_edge = static_cast<double>(train.edge_progress + train.progress) + alpha_step;
    double car_offset = 0.0;
    double prev_offset = 0.0;

    for (const TrainCar& car : train.cars) {
        double step_back = car_offset - prev_offset;
        prev_offset = car_offset;

        while (step_back > pos_in_edge && edge_idx > 0u) {
            step_back -= pos_in_edge;
            --edge_idx;
            const EdgeId prev_id = edges_span[edge_idx];
            pos_in_edge = IsActiveEdge(network, prev_id)
                ? static_cast<double>(network.GetEdge(prev_id).length_progress)
                : 0.0;
        }
        pos_in_edge = std::max(0.0, pos_in_edge - step_back);

        const EdgeId sample_edge_id = edges_span[edge_idx];
        SubTileCoord sampled_sub_tile = train.sub_tile;
        Direction sampled_heading = train.heading;
        if (IsActiveEdge(network, sample_edge_id)) {
            const DirectedEdge& sample_edge = network.GetEdge(sample_edge_id);
            sampled_sub_tile = InterpolateEdgeSubTile(network, sample_edge_id, pos_in_edge);
            sampled_heading = sample_edge.heading;
        }

        const double raw_dist = std::max(0.0, head_distance - car_offset);
        out_cars.push_back(CarSample{
            sampled_sub_tile,
            sampled_heading,
            static_cast<uint32_t>(raw_dist),
        });

        car_offset += static_cast<double>(car.length_progress);
    }
}

}  // namespace ttd3d::sim
