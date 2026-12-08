#include "sim_core/Economy/StationManager.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace ttd3d::sim {

StationId StationManager::AddStation(CompanyId owner,
                                     TownId town,
                                     TileCoord tile,
                                     uint8_t catchment_radius) {
    const StationId id{static_cast<uint32_t>(stations_.size())};
    Station station{};
    station.id = id;
    station.owner = owner;
    station.town = town;
    station.tile = tile;
    station.catchment_radius = catchment_radius;
    station.active = true;
    station.ratings.fill(INITIAL_STATION_RATING);
    station.accepts_cargo.fill(true);
    stations_.push_back(station);
    return id;
}

int32_t StationManager::ComputeUncappedTargetRating(const RatingInputs& in) noexcept {
    int32_t rating = 0;

    const int32_t b = static_cast<int32_t>(in.last_speed) - 85;
    if (b >= 0) {
        rating += (b >> 2);
    }

    const uint16_t waittime =
        in.is_ship ? static_cast<uint16_t>(in.time_since_pickup >> 2u) : in.time_since_pickup;
    if (waittime <= 21u) {
        rating += 25;
    }
    if (waittime <= 12u) {
        rating += 25;
    }
    if (waittime <= 6u) {
        rating += 45;
    }
    if (waittime <= 3u) {
        rating += 35;
    }

    rating -= 90;
    if (in.waiting_cargo <= 1500u) {
        rating += 55;
    }
    if (in.waiting_cargo <= 1000u) {
        rating += 35;
    }
    if (in.waiting_cargo <= 600u) {
        rating += 10;
    }
    if (in.waiting_cargo <= 300u) {
        rating += 20;
    }
    if (in.waiting_cargo <= 100u) {
        rating += 10;
    }

    if (in.has_statue) {
        rating += 26;
    }

    if (in.last_age_years < 3u) {
        rating += 10;
    }
    if (in.last_age_years < 2u) {
        rating += 10;
    }
    if (in.last_age_years < 1u) {
        rating += 13;
    }

    return rating;
}

uint8_t StationManager::StepRating(uint8_t old_rating, int32_t target_rating) noexcept {
    const int32_t old_val = static_cast<int32_t>(old_rating);
    const int32_t delta = ClampValue<int32_t>(target_rating - old_val, -2, 2);
    return static_cast<uint8_t>(ClampValue<int32_t>(old_val + delta, 0, 255));
}

void StationManager::UpdateRatingsAndDecay(Pcg32& rng) {
    constexpr uint16_t kMaxWait = (std::numeric_limits<uint16_t>::max)();

    for (Station& station : stations_) {
        if (!station.active) {
            continue;
        }
        for (size_t c = 0; c < NUM_CLASSIC_CARGO_TYPES; ++c) {
            if (!station.ever_served[c] && station.waiting_cargo[c] == 0u) {
                continue;
            }

            if (station.time_since_pickup[c] < kMaxWait) {
                ++station.time_since_pickup[c];
            }

            const RatingInputs inputs{
                station.last_vehicle_speed[c],
                station.time_since_pickup[c],
                station.waiting_cargo[c],
                station.has_statue_in_town,
                station.last_vehicle_age_years[c],
                false
            };
            const int32_t target = ComputeUncappedTargetRating(inputs);
            station.ratings[c] = StepRating(station.ratings[c], target);

            const uint32_t waiting = station.waiting_cargo[c];
            if (waiting > 0u) {
                const uint8_t rating = station.ratings[c];
                if (rating <= 64u && waiting >= 100u) {
                    const uint32_t decay = std::max<uint32_t>(1u, waiting / 32u);
                    station.waiting_cargo[c] = (waiting > decay) ? (waiting - decay) : 0u;
                } else if (rating <= 127u && rng.NextChance(1u, 8u)) {
                    const uint32_t decay = std::max<uint32_t>(1u, waiting / 64u);
                    station.waiting_cargo[c] = (waiting > decay) ? (waiting - decay) : 0u;
                }
            }
        }
    }
}

uint32_t StationManager::DistributeCargo(TileCoord source,
                                         CargoTypeId cargo,
                                         uint32_t amount,
                                         Pcg32& rng,
                                         std::vector<StationId>& scratch_candidates) {
    (void)rng;
    scratch_candidates.clear();

    if (cargo.value >= NUM_CLASSIC_CARGO_TYPES || amount == 0u) {
        return 0u;
    }

    const size_t c = static_cast<size_t>(cargo.value);
    for (const Station& station : stations_) {
        if (!station.active || station.ratings[c] == 0u) {
            continue;
        }
        if (ChebyshevDistance(source, station.tile) <=
            static_cast<uint32_t>(station.catchment_radius)) {
            scratch_candidates.push_back(station.id);
        }
    }

    if (scratch_candidates.empty()) {
        return 0u;
    }

    std::sort(scratch_candidates.begin(),
              scratch_candidates.end(),
              [this, c](StationId a, StationId b) noexcept {
                  const uint8_t ra = stations_[a.value].ratings[c];
                  const uint8_t rb = stations_[b.value].ratings[c];
                  if (ra != rb) {
                      return ra > rb;
                  }
                  return a.value < b.value;
              });

    uint64_t total_weight = 0ULL;
    for (StationId sid : scratch_candidates) {
        total_weight += static_cast<uint64_t>(stations_[sid.value].ratings[c]);
    }
    if (total_weight == 0ULL) {
        return 0u;
    }

    const uint64_t total_amount = static_cast<uint64_t>(amount);
    uint64_t base_sum = 0ULL;
    for (StationId sid : scratch_candidates) {
        const uint64_t rating = static_cast<uint64_t>(stations_[sid.value].ratings[c]);
        base_sum += (total_amount * rating) / total_weight;
    }
    const uint64_t remainder = total_amount - base_sum;

    uint32_t total_added = 0u;
    for (size_t i = 0; i < scratch_candidates.size(); ++i) {
        Station& station = stations_[scratch_candidates[i].value];
        const uint64_t rating = static_cast<uint64_t>(station.ratings[c]);
        uint64_t share = (total_amount * rating) / total_weight;
        if (static_cast<uint64_t>(i) < remainder) {
            share += 1ULL;
        }

        const uint32_t current = station.waiting_cargo[c];
        const uint32_t capacity_left =
            (current < station.max_waiting_capacity) ? (station.max_waiting_capacity - current) : 0u;
        const uint32_t added = static_cast<uint32_t>(
            std::min<uint64_t>(share, static_cast<uint64_t>(capacity_left)));
        if (added > 0u) {
            station.waiting_cargo[c] = current + added;
            station.ever_served[c] = true;
            total_added += added;
        }
    }

    return total_added;
}

uint32_t StationManager::PickupCargo(StationId id,
                                     CargoTypeId cargo,
                                     uint32_t max_amount,
                                     uint16_t vehicle_speed,
                                     uint8_t vehicle_age_years) {
    if (!id.IsValid() ||
        id.value >= stations_.size() ||
        cargo.value >= NUM_CLASSIC_CARGO_TYPES ||
        max_amount == 0u) {
        return 0u;
    }

    Station& station = stations_[id.value];
    if (!station.active) {
        return 0u;
    }

    const size_t c = static_cast<size_t>(cargo.value);
    const uint32_t available = station.waiting_cargo[c];
    const uint32_t picked = std::min<uint32_t>(available, max_amount);

    station.waiting_cargo[c] = available - picked;
    station.time_since_pickup[c] = 0u;
    station.last_vehicle_speed[c] = vehicle_speed;
    station.last_vehicle_age_years[c] = vehicle_age_years;
    station.ever_served[c] = true;

    return picked;
}

const Station& StationManager::GetStation(StationId id) const {
    return stations_.at(id.value);
}

Station& StationManager::GetStation(StationId id) {
    return stations_.at(id.value);
}

const std::vector<Station>& StationManager::Stations() const noexcept {
    return stations_;
}

size_t StationManager::StationCount() const noexcept {
    return stations_.size();
}

void StationManager::Serialize(BinaryWriter& w) const {
    w.WriteU32(static_cast<uint32_t>(stations_.size()));
    w.WriteU8(NUM_CLASSIC_CARGO_TYPES);
    for (const Station& s : stations_) {
        w.WriteU32(s.id.value);
        w.WriteU8(s.owner.value);
        w.WriteU32(s.town.value);
        w.WriteI32(s.tile.x);
        w.WriteI32(s.tile.y);
        w.WriteU8(s.tile.z);
        w.WriteU8(s.catchment_radius);
        w.WriteBool(s.has_statue_in_town);
        w.WriteBool(s.active);
        w.WriteU32(s.max_waiting_capacity);
        for (size_t c = 0; c < NUM_CLASSIC_CARGO_TYPES; ++c) {
            w.WriteU32(s.waiting_cargo[c]);
            w.WriteU8(s.ratings[c]);
            w.WriteU16(s.time_since_pickup[c]);
            w.WriteU16(s.last_vehicle_speed[c]);
            w.WriteU8(s.last_vehicle_age_years[c]);
            w.WriteBool(s.ever_served[c]);
            w.WriteBool(s.accepts_cargo[c]);
        }
    }
}

bool StationManager::Deserialize(BinaryReader& r) {
    uint32_t count = 0u;
    uint8_t cargo_slots = 0u;
    if (!r.ReadU32(count) || !r.ReadU8(cargo_slots)) {
        return false;
    }
    if (cargo_slots != NUM_CLASSIC_CARGO_TYPES) {
        return false;
    }

    constexpr size_t kMinBytesPerStation =
        25u + static_cast<size_t>(NUM_CLASSIC_CARGO_TYPES) * 12u;
    if (static_cast<uint64_t>(count) >
        static_cast<uint64_t>(r.Remaining()) / kMinBytesPerStation) {
        return false;
    }

    std::vector<Station> loaded;
    loaded.reserve(count);

    for (uint32_t i = 0u; i < count; ++i) {
        Station s{};
        if (!r.ReadU32(s.id.value) ||
            !r.ReadU8(s.owner.value) ||
            !r.ReadU32(s.town.value) ||
            !r.ReadI32(s.tile.x) ||
            !r.ReadI32(s.tile.y) ||
            !r.ReadU8(s.tile.z) ||
            !r.ReadU8(s.catchment_radius) ||
            !r.ReadBool(s.has_statue_in_town) ||
            !r.ReadBool(s.active) ||
            !r.ReadU32(s.max_waiting_capacity)) {
            return false;
        }
        if (s.id.value != i) {
            return false;
        }
        for (size_t c = 0; c < NUM_CLASSIC_CARGO_TYPES; ++c) {
            if (!r.ReadU32(s.waiting_cargo[c]) ||
                !r.ReadU8(s.ratings[c]) ||
                !r.ReadU16(s.time_since_pickup[c]) ||
                !r.ReadU16(s.last_vehicle_speed[c]) ||
                !r.ReadU8(s.last_vehicle_age_years[c]) ||
                !r.ReadBool(s.ever_served[c]) ||
                !r.ReadBool(s.accepts_cargo[c])) {
                return false;
            }
        }
        loaded.push_back(s);
    }

    if (!r.Ok()) {
        return false;
    }

    stations_ = std::move(loaded);
    return true;
}

}  // namespace ttd3d::sim
