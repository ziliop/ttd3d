#pragma once

#include "sim_core/DeterministicRng.hpp"
#include "sim_core/TtdConstants.hpp"
#include "sim_core/Types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ttd3d::sim {

namespace detail {

[[nodiscard]] constexpr std::array<uint8_t, NUM_CLASSIC_CARGO_TYPES>
DefaultStationRatings() noexcept {
    std::array<uint8_t, NUM_CLASSIC_CARGO_TYPES> ratings{};
    ratings.fill(INITIAL_STATION_RATING);
    return ratings;
}

[[nodiscard]] constexpr std::array<bool, NUM_CLASSIC_CARGO_TYPES>
DefaultStationAcceptance() noexcept {
    std::array<bool, NUM_CLASSIC_CARGO_TYPES> accepts{};
    accepts.fill(true);
    return accepts;
}

}  // namespace detail

struct Station {
    StationId id{};
    CompanyId owner{0};
    TownId town{};
    TileCoord tile{};
    uint8_t catchment_radius = 4;
    bool has_statue_in_town = false;
    bool active = true;
    uint32_t max_waiting_capacity = 4096;
    std::array<uint32_t, NUM_CLASSIC_CARGO_TYPES> waiting_cargo{};
    std::array<uint8_t, NUM_CLASSIC_CARGO_TYPES> ratings = detail::DefaultStationRatings();
    std::array<uint16_t, NUM_CLASSIC_CARGO_TYPES> time_since_pickup{};
    std::array<uint16_t, NUM_CLASSIC_CARGO_TYPES> last_vehicle_speed{};
    std::array<uint8_t, NUM_CLASSIC_CARGO_TYPES> last_vehicle_age_years{};
    std::array<bool, NUM_CLASSIC_CARGO_TYPES> ever_served{};
    std::array<bool, NUM_CLASSIC_CARGO_TYPES> accepts_cargo = detail::DefaultStationAcceptance();
};

struct RatingInputs {
    uint16_t last_speed = 0;
    uint16_t time_since_pickup = 0;
    uint32_t waiting_cargo = 0;
    bool has_statue = false;
    uint8_t last_age_years = 0;
    bool is_ship = false;
};

class StationManager {
public:
    StationId AddStation(CompanyId owner,
                         TownId town,
                         TileCoord tile,
                         uint8_t catchment_radius = 4);

    [[nodiscard]] static int32_t ComputeUncappedTargetRating(
        const RatingInputs& in) noexcept;

    [[nodiscard]] static uint8_t StepRating(
        uint8_t old_rating,
        int32_t target_rating) noexcept;

    void UpdateRatingsAndDecay(Pcg32& rng);

    uint32_t DistributeCargo(TileCoord source,
                             CargoTypeId cargo,
                             uint32_t amount,
                             Pcg32& rng,
                             std::vector<StationId>& scratch_candidates);

    uint32_t PickupCargo(StationId id,
                         CargoTypeId cargo,
                         uint32_t max_amount,
                         uint16_t vehicle_speed,
                         uint8_t vehicle_age_years);

    [[nodiscard]] const Station& GetStation(StationId id) const;
    [[nodiscard]] Station& GetStation(StationId id);
    [[nodiscard]] const std::vector<Station>& Stations() const noexcept;
    [[nodiscard]] size_t StationCount() const noexcept;

    void Serialize(BinaryWriter& w) const;
    bool Deserialize(BinaryReader& r);

private:
    std::vector<Station> stations_;
};

}  // namespace ttd3d::sim
