#include "sim_core/CommandQueue.hpp"

#include <algorithm>
#include <utility>

namespace ttd3d::sim {

namespace {

constexpr size_t kMinOrderEntryBytes = 6u;
constexpr size_t kMinCommandBytes = 85u;

[[nodiscard]] bool CommandOrderLess(const SimCommand& a, const SimCommand& b) noexcept {
    if (a.execute_tick != b.execute_tick) {
        return a.execute_tick < b.execute_tick;
    }
    return a.sequence_id < b.sequence_id;
}

void WriteTileCoord(BinaryWriter& w, TileCoord t) {
    w.WriteI32(t.x);
    w.WriteI32(t.y);
    w.WriteU8(t.z);
}

bool ReadTileCoord(BinaryReader& r, TileCoord& out) noexcept {
    return r.ReadI32(out.x) && r.ReadI32(out.y) && r.ReadU8(out.z);
}

void WriteCommand(BinaryWriter& w, const SimCommand& cmd) {
    w.WriteI64(cmd.execute_tick);
    w.WriteU32(cmd.sequence_id);
    w.WriteU8(cmd.company.value);
    w.WriteU16(static_cast<uint16_t>(cmd.type));
    WriteTileCoord(w, cmd.tile_a);
    WriteTileCoord(w, cmd.tile_b);
    w.WriteU32(cmd.node_a.value);
    w.WriteU32(cmd.node_b.value);
    w.WriteU32(cmd.edge_id.value);
    w.WriteU32(cmd.train_id.value);
    w.WriteU32(cmd.station_id.value);
    w.WriteU32(cmd.town_id.value);
    w.WriteU8(static_cast<uint8_t>(cmd.direction));
    w.WriteU8(cmd.slope);
    w.WriteU8(cmd.signal_kind);
    w.WriteU8(cmd.cargo_type.value);
    w.WriteU8(cmd.num_cars);
    w.WriteU16(cmd.car_capacity);
    w.WriteU16(cmd.max_speed);
    w.WriteU16(cmd.vehicle_accel);
    w.WriteU16(cmd.param1);
    w.WriteU16(cmd.param2);
    w.WriteI64(cmd.amount);
    w.WriteBool(cmd.flag);

    const uint32_t order_count = static_cast<uint32_t>(cmd.orders.size());
    w.WriteU32(order_count);
    for (const OrderEntry& order : cmd.orders) {
        w.WriteU32(order.station.value);
        w.WriteBool(order.load_any);
        w.WriteBool(order.unload_any);
    }
}

bool ReadCommand(BinaryReader& r, SimCommand& out) {
    if (!r.ReadI64(out.execute_tick) || !r.ReadU32(out.sequence_id) ||
        !r.ReadU8(out.company.value)) {
        return false;
    }

    uint16_t type_raw = 0;
    if (!r.ReadU16(type_raw) ||
        type_raw > static_cast<uint16_t>(CommandType::BorrowRepayLoan)) {
        return false;
    }
    out.type = static_cast<CommandType>(type_raw);

    if (!ReadTileCoord(r, out.tile_a) || !ReadTileCoord(r, out.tile_b)) {
        return false;
    }
    if (!r.ReadU32(out.node_a.value) || !r.ReadU32(out.node_b.value) ||
        !r.ReadU32(out.edge_id.value) || !r.ReadU32(out.train_id.value) ||
        !r.ReadU32(out.station_id.value) || !r.ReadU32(out.town_id.value)) {
        return false;
    }

    uint8_t dir_raw = 0;
    if (!r.ReadU8(dir_raw) || dir_raw >= static_cast<uint8_t>(Direction::Count)) {
        return false;
    }
    out.direction = static_cast<Direction>(dir_raw);

    if (!r.ReadU8(out.slope) || !r.ReadU8(out.signal_kind) ||
        !r.ReadU8(out.cargo_type.value) || !r.ReadU8(out.num_cars) ||
        !r.ReadU16(out.car_capacity) || !r.ReadU16(out.max_speed) ||
        !r.ReadU16(out.vehicle_accel) || !r.ReadU16(out.param1) ||
        !r.ReadU16(out.param2) || !r.ReadI64(out.amount) ||
        !r.ReadBool(out.flag)) {
        return false;
    }

    uint32_t order_count = 0;
    if (!r.ReadU32(order_count)) {
        return false;
    }
    if (static_cast<size_t>(order_count) > r.Remaining() / kMinOrderEntryBytes) {
        return false;
    }

    out.orders.clear();
    out.orders.reserve(order_count);
    for (uint32_t i = 0; i < order_count; ++i) {
        OrderEntry entry{};
        if (!r.ReadU32(entry.station.value) || !r.ReadBool(entry.load_any) ||
            !r.ReadBool(entry.unload_any)) {
            return false;
        }
        out.orders.push_back(entry);
    }

    return r.Ok();
}

}  // namespace

uint32_t CommandQueue::Enqueue(SimCommand cmd) {
    const uint32_t seq = next_sequence_id_++;
    cmd.sequence_id = seq;
    pending_.push_back(std::move(cmd));
    return seq;
}

void CommandQueue::DrainForTick(int64_t tick, std::vector<SimCommand>& out_commands) {
    out_commands.clear();
    if (pending_.empty()) {
        return;
    }

    std::sort(pending_.begin(), pending_.end(), CommandOrderLess);

    const auto split_it = std::upper_bound(
        pending_.begin(), pending_.end(), tick,
        [](int64_t t, const SimCommand& cmd) { return t < cmd.execute_tick; });

    for (auto it = pending_.begin(); it != split_it; ++it) {
        out_commands.push_back(std::move(*it));
    }

    pending_.erase(pending_.begin(), split_it);
}

void CommandQueue::Serialize(BinaryWriter& w) const {
    w.WriteU32(next_sequence_id_);
    w.WriteU32(static_cast<uint32_t>(pending_.size()));

    if (pending_.empty()) {
        return;
    }

    std::vector<size_t> order_indices(pending_.size());
    for (size_t i = 0; i < pending_.size(); ++i) {
        order_indices[i] = i;
    }
    std::sort(order_indices.begin(), order_indices.end(), [this](size_t ia, size_t ib) {
        return CommandOrderLess(pending_[ia], pending_[ib]);
    });

    for (size_t idx : order_indices) {
        WriteCommand(w, pending_[idx]);
    }
}

bool CommandQueue::Deserialize(BinaryReader& r) {
    uint32_t next_seq = 0;
    uint32_t count = 0;
    if (!r.ReadU32(next_seq) || !r.ReadU32(count)) {
        return false;
    }
    if (static_cast<size_t>(count) > r.Remaining() / kMinCommandBytes) {
        return false;
    }

    std::vector<SimCommand> parsed;
    parsed.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        SimCommand cmd{};
        if (!ReadCommand(r, cmd)) {
            return false;
        }
        parsed.push_back(std::move(cmd));
    }

    if (!r.Ok()) {
        return false;
    }

    next_sequence_id_ = next_seq;
    pending_ = std::move(parsed);
    return true;
}

}  // namespace ttd3d::sim
