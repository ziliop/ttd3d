#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <unordered_map>

namespace ttd3d::presentation {

struct NativeOrderInsertDecision {
    bool allowed = false;
    uint8_t order_index = 0;
    uint64_t request_id = 0;
    bool blocked_in_flight = false;
    bool order_list_full = false;
};

/**
 * Request-correlated guard for appending native OpenTTD station orders.
 *
 * Unlike a snapshot-only readback guard, this correlates every submitted insert
 * with its native command acknowledgement/rejection by request_id so:
 *  - Rejected inserts immediately unblock the vehicle for a valid retry.
 *  - Truncated or stale VehicleOrders snapshots cannot permanently stall a vehicle.
 *  - Rapid consecutive clicks after acknowledgement advance safely to the next index.
 *  - World changes (server_epoch / map_generation) reset all pending state cleanly.
 */
class NativeOrderInsertGuard {
public:
    void Reset() noexcept {
        vehicles_.clear();
        epoch_ = 0;
        generation_ = 0;
    }

    void ResetIfWorldChanged(uint32_t epoch, uint32_t generation) noexcept {
        if (epoch != epoch_ || generation != generation_) {
            vehicles_.clear();
            epoch_ = epoch;
            generation_ = generation;
        }
    }

    [[nodiscard]] NativeOrderInsertDecision TryBeginInsert(
        uint32_t epoch,
        uint32_t generation,
        uint32_t vehicle_id,
        uint32_t station_id,
        uint16_t snapshot_order_count,
        uint32_t fleet_serial,
        bool orders_truncated)
    {
        ResetIfWorldChanged(epoch, generation);
        VehicleState& st = vehicles_[vehicle_id];

        if (st.in_flight.has_value()) {
            // If a newer non-truncated fleet snapshot already reflects the in-flight order,
            // treat it as completed even if the command callback was missed.
            const bool observed_in_snapshot =
                fleet_serial != st.in_flight->fleet_serial_at_send &&
                !orders_truncated &&
                snapshot_order_count > st.in_flight->submitted_index;
            if (observed_in_snapshot) {
                st.confirmed_floor = std::max<uint16_t>(st.confirmed_floor, static_cast<uint16_t>(st.in_flight->submitted_index + 1));
                st.confirmed_floor_serial = fleet_serial;
                st.in_flight.reset();
            } else {
                return NativeOrderInsertDecision{false, 0, 0, true, false};
            }
        }

        // Once a fresh, non-truncated fleet snapshot arrives after our last ack,
        // the authoritative snapshot count replaces any optimistic floor.
        if (st.confirmed_floor > 0 && fleet_serial != st.confirmed_floor_serial && !orders_truncated) {
            st.confirmed_floor = 0;
        }

        const uint16_t effective_count = std::max<uint16_t>(snapshot_order_count, st.confirmed_floor);
        if (effective_count >= 255) {
            return NativeOrderInsertDecision{false, 0, 0, false, true};
        }

        const uint64_t req_id = ++next_request_id_;
        st.in_flight = InFlight{req_id, station_id, effective_count, fleet_serial};
        return NativeOrderInsertDecision{true, static_cast<uint8_t>(effective_count), req_id, false, false};
    }

    /**
     * Correlate a native InsertStationOrder command reply with the pending request_id.
     * Returns true if the request_id matched an active in-flight insert.
     */
    bool OnCommandResult(uint64_t request_id, bool succeeded, uint32_t current_fleet_serial) noexcept {
        if (request_id == 0) {
            return false;
        }
        for (auto& [veh_id, st] : vehicles_) {
            if (st.in_flight.has_value() && st.in_flight->request_id == request_id) {
                if (succeeded) {
                    const uint16_t next_floor = static_cast<uint16_t>(st.in_flight->submitted_index + 1);
                    st.confirmed_floor = std::max<uint16_t>(st.confirmed_floor, next_floor);
                    st.confirmed_floor_serial = current_fleet_serial;
                }
                st.in_flight.reset();
                return true;
            }
        }
        return false;
    }

    /** Cancel an unsubmitted request if queuing/dispatch failed synchronously. */
    void CancelRequest(uint64_t request_id) noexcept {
        OnCommandResult(request_id, false, 0);
    }

    [[nodiscard]] bool HasInFlight(uint32_t vehicle_id) const noexcept {
        const auto it = vehicles_.find(vehicle_id);
        return it != vehicles_.end() && it->second.in_flight.has_value();
    }

private:
    struct InFlight {
        uint64_t request_id = 0;
        uint32_t station_id = 0;
        uint16_t submitted_index = 0;
        uint32_t fleet_serial_at_send = 0;
    };

    struct VehicleState {
        std::optional<InFlight> in_flight;
        uint16_t confirmed_floor = 0;
        uint32_t confirmed_floor_serial = 0;
    };

    uint32_t epoch_ = 0;
    uint32_t generation_ = 0;
    uint64_t next_request_id_ = 0;
    std::unordered_map<uint32_t, VehicleState> vehicles_;
};

} // namespace ttd3d::presentation
