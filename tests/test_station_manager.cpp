#include <catch2/catch_test_macros.hpp>

#include "sim_core/DeterministicRng.hpp"
#include "sim_core/Economy/StationManager.hpp"
#include "sim_core/TtdConstants.hpp"
#include "sim_core/Types.hpp"

#include <cstdint>
#include <limits>
#include <vector>

using namespace ttd3d::sim;

namespace {

RatingInputs NeutralInputs() noexcept {
    // Speed < 85 (+0), waittime > 21 (+0), waiting 601..1000 (+0), no statue (+0), age >= 3 (+0)
    return RatingInputs{0u, 22u, 601u, false, 3u, false};
}

}  // namespace

TEST_CASE("ComputeUncappedTargetRating exact components and boundaries", "[station]") {
    REQUIRE(StationManager::ComputeUncappedTargetRating(NeutralInputs()) == 0);

    // Speed bonus: (last_speed - 85) >> 2 for last_speed >= 85
    {
        RatingInputs in = NeutralInputs();
        in.last_speed = 84u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 0);
        in.last_speed = 85u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 0);
        in.last_speed = 88u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 0);
        in.last_speed = 89u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 1);
        in.last_speed = 85u + 40u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 10);
    }

    // Pickup recency: <=3 -> +130, 4..6 -> +95, 7..12 -> +50, 13..21 -> +25, >21 -> 0
    {
        RatingInputs in = NeutralInputs();
        in.time_since_pickup = 0u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 130);
        in.time_since_pickup = 3u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 130);
        in.time_since_pickup = 4u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 95);
        in.time_since_pickup = 6u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 95);
        in.time_since_pickup = 7u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 50);
        in.time_since_pickup = 12u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 50);
        in.time_since_pickup = 13u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 25);
        in.time_since_pickup = 21u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 25);
        in.time_since_pickup = 22u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 0);

        // Ship uses time_since_pickup >> 2
        in.is_ship = true;
        in.time_since_pickup = 15u;  // 15 >> 2 == 3 -> +130
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 130);
        in.time_since_pickup = 16u;  // 16 >> 2 == 4 -> +95
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 95);
        in.time_since_pickup = 28u;  // 28 >> 2 == 7 -> +50
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 50);
        in.time_since_pickup = 52u;  // 52 >> 2 == 13 -> +25
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 25);
        in.time_since_pickup = 88u;  // 88 >> 2 == 22 -> 0
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 0);
    }

    // Waiting cargo: <=100 -> +40, 101..300 -> +30, 301..600 -> +10,
    //                601..1000 -> 0, 1001..1500 -> -35, >1500 -> -90
    {
        RatingInputs in = NeutralInputs();
        in.waiting_cargo = 0u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 40);
        in.waiting_cargo = 100u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 40);
        in.waiting_cargo = 101u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 30);
        in.waiting_cargo = 300u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 30);
        in.waiting_cargo = 301u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 10);
        in.waiting_cargo = 600u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 10);
        in.waiting_cargo = 601u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 0);
        in.waiting_cargo = 1000u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 0);
        in.waiting_cargo = 1001u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == -35);
        in.waiting_cargo = 1500u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == -35);
        in.waiting_cargo = 1501u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == -90);
    }

    // Town statue: +26
    {
        RatingInputs in = NeutralInputs();
        in.has_statue = true;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 26);
    }

    // Vehicle age: <1 -> +33, 1 -> +20, 2 -> +10, >=3 -> 0
    {
        RatingInputs in = NeutralInputs();
        in.last_age_years = 0u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 33);
        in.last_age_years = 1u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 20);
        in.last_age_years = 2u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 10);
        in.last_age_years = 3u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 0);
        in.last_age_years = 10u;
        REQUIRE(StationManager::ComputeUncappedTargetRating(in) == 0);
    }

    // Combined calculation
    {
        const RatingInputs combined{
            125u,  // (125 - 85) >> 2 = +10
            2u,    // <= 3 -> +130
            50u,   // <= 100 -> +40
            true,  // +26
            0u,    // < 1 -> +33
            false};
        REQUIRE(StationManager::ComputeUncappedTargetRating(combined) == 239);
    }
}

TEST_CASE("StepRating rate clamp +-2 and [0, 255] range clamp", "[station]") {
    REQUIRE(StationManager::StepRating(175u, 250) == 177u);
    REQUIRE(StationManager::StepRating(175u, 50) == 173u);
    REQUIRE(StationManager::StepRating(175u, 176) == 176u);
    REQUIRE(StationManager::StepRating(175u, 174) == 174u);
    REQUIRE(StationManager::StepRating(175u, 175) == 175u);

    // Range clamp at 0 and 255
    REQUIRE(StationManager::StepRating(0u, -90) == 0u);
    REQUIRE(StationManager::StepRating(1u, -90) == 0u);
    REQUIRE(StationManager::StepRating(255u, 300) == 255u);
    REQUIRE(StationManager::StepRating(254u, 300) == 255u);
}

TEST_CASE("UpdateRatingsAndDecay time_since_pickup, rating step, and low-rating decay",
          "[station]") {
    StationManager mgr;
    const StationId s0 = mgr.AddStation(CompanyId{0}, TownId{1}, TileCoord{10, 10, 0}, 4);
    const StationId s_inactive = mgr.AddStation(CompanyId{0}, TownId{1}, TileCoord{30, 30, 0}, 4);
    mgr.GetStation(s_inactive).active = false;
    mgr.GetStation(s_inactive).ever_served[0] = true;
    mgr.GetStation(s_inactive).waiting_cargo[0] = 200u;

    Pcg32 rng(12345ULL, 67890ULL);

    // Cargo slot 0 is served; cargo slot 1 is never served and has 0 waiting
    Station& st = mgr.GetStation(s0);
    st.ever_served[0] = true;
    st.waiting_cargo[0] = 50u;
    st.last_vehicle_speed[0] = 125u;      // +10
    st.last_vehicle_age_years[0] = 0u;    // +33
    st.has_statue_in_town = true;         // +26
    st.time_since_pickup[0] = 1u;         // becomes 2 -> +130
    // Target = 10 + 130 + 40 + 26 + 33 = 239 (> 175) -> rating steps 175 -> 177
    st.ratings[0] = INITIAL_STATION_RATING;

    // Also verify saturation at UINT16_MAX on slot 2
    st.ever_served[2] = true;
    st.time_since_pickup[2] = (std::numeric_limits<uint16_t>::max)();

    mgr.UpdateRatingsAndDecay(rng);

    REQUIRE(mgr.GetStation(s0).time_since_pickup[0] == 2u);
    REQUIRE(mgr.GetStation(s0).ratings[0] == 177u);
    REQUIRE(mgr.GetStation(s0).waiting_cargo[0] == 50u);  // rating > 127, no decay
    REQUIRE(mgr.GetStation(s0).time_since_pickup[1] == 0u);
    REQUIRE(mgr.GetStation(s0).ratings[1] == INITIAL_STATION_RATING);
    REQUIRE(mgr.GetStation(s0).time_since_pickup[2] == (std::numeric_limits<uint16_t>::max)());
    REQUIRE(mgr.GetStation(s_inactive).waiting_cargo[0] == 200u);  // inactive untouched

    // Deterministic low-rating decay at rating <= 64 with waiting >= 100: removes max(1, waiting / 32)
    StationManager decay_mgr;
    const StationId sd = decay_mgr.AddStation(CompanyId{0}, TownId{1}, TileCoord{0, 0, 0}, 4);
    Station& ds = decay_mgr.GetStation(sd);
    ds.ever_served[0] = true;
    ds.ratings[0] = 66u;           // drops by 2 to 64 on update
    ds.time_since_pickup[0] = 50u;
    ds.last_vehicle_age_years[0] = 5u;
    ds.waiting_cargo[0] = 320u;    // 320 / 32 == 10 units removed -> 310

    // Slot 1: rating <= 64 with waiting < 100 only uses probabilistic 1/8 chance (not guaranteed)
    // Slot 3: rating <= 127 (> 64) uses probabilistic 1/8 chance removing max(1, waiting / 64)
    ds.ever_served[3] = true;
    ds.ratings[3] = 120u;
    ds.time_since_pickup[3] = 50u;
    ds.last_vehicle_age_years[3] = 5u;
    ds.waiting_cargo[3] = 640u;    // when triggered, removes 640 / 64 = 10 -> 630

    Pcg32 decay_rng(777ULL, 888ULL);
    decay_mgr.UpdateRatingsAndDecay(decay_rng);
    REQUIRE(decay_mgr.GetStation(sd).ratings[0] == 64u);
    REQUIRE(decay_mgr.GetStation(sd).waiting_cargo[0] == 310u);

    // Run additional cycles until probabilistic decay triggers on slot 3 (within 100 cycles)
    uint32_t initial_slot3 = decay_mgr.GetStation(sd).waiting_cargo[3];
    bool observed_prob_decay = (initial_slot3 < 640u);
    for (int step = 0; step < 100 && !observed_prob_decay; ++step) {
        const uint32_t before = decay_mgr.GetStation(sd).waiting_cargo[3];
        decay_mgr.UpdateRatingsAndDecay(decay_rng);
        if (decay_mgr.GetStation(sd).waiting_cargo[3] < before) {
            REQUIRE(decay_mgr.GetStation(sd).waiting_cargo[3] ==
                    before - std::max<uint32_t>(1u, before / 64u));
            observed_prob_decay = true;
        }
    }
    REQUIRE(observed_prob_decay);
}

TEST_CASE("DistributeCargo catchment, rating weighting, tie-breaking, and capacity clamp",
          "[station]") {
    StationManager mgr;
    const StationId st_a = mgr.AddStation(CompanyId{0}, TownId{0}, TileCoord{10, 10, 0}, 4);
    const StationId st_b = mgr.AddStation(CompanyId{1}, TownId{0}, TileCoord{14, 14, 0}, 4);  // Chebyshev == 4
    const StationId st_far = mgr.AddStation(CompanyId{2}, TownId{0}, TileCoord{15, 10, 0}, 4);  // Chebyshev == 5
    const StationId st_zero = mgr.AddStation(CompanyId{3}, TownId{0}, TileCoord{11, 10, 0}, 4);
    const StationId st_inactive = mgr.AddStation(CompanyId{4}, TownId{0}, TileCoord{10, 11, 0}, 4);

    const CargoTypeId coal{1};
    mgr.GetStation(st_a).ratings[coal.value] = 100u;
    mgr.GetStation(st_b).ratings[coal.value] = 200u;
    mgr.GetStation(st_far).ratings[coal.value] = 250u;
    mgr.GetStation(st_zero).ratings[coal.value] = 0u;
    mgr.GetStation(st_inactive).ratings[coal.value] = 250u;
    mgr.GetStation(st_inactive).active = false;

    Pcg32 rng;
    std::vector<StationId> scratch;
    scratch.reserve(16);

    // Invalid cargo or zero amount returns 0
    REQUIRE(mgr.DistributeCargo(TileCoord{10, 10, 0}, CargoTypeId{NUM_CLASSIC_CARGO_TYPES}, 100u, rng, scratch) == 0u);
    REQUIRE(mgr.DistributeCargo(TileCoord{10, 10, 0}, coal, 0u, rng, scratch) == 0u);

    // Total weight = 100 + 200 = 300; amount = 301 -> st_b (higher rating 200) gets 200 + 1 = 201, st_a gets 100
    const uint32_t added = mgr.DistributeCargo(TileCoord{10, 10, 0}, coal, 301u, rng, scratch);
    REQUIRE(added == 301u);
    REQUIRE(mgr.GetStation(st_b).waiting_cargo[coal.value] == 201u);
    REQUIRE(mgr.GetStation(st_a).waiting_cargo[coal.value] == 100u);
    REQUIRE(mgr.GetStation(st_far).waiting_cargo[coal.value] == 0u);
    REQUIRE(mgr.GetStation(st_zero).waiting_cargo[coal.value] == 0u);
    REQUIRE(mgr.GetStation(st_inactive).waiting_cargo[coal.value] == 0u);
    REQUIRE(mgr.GetStation(st_a).ever_served[coal.value]);
    REQUIRE(mgr.GetStation(st_b).ever_served[coal.value]);
    REQUIRE_FALSE(mgr.GetStation(st_far).ever_served[coal.value]);
    REQUIRE(scratch.capacity() >= 16u);

    // Equal-rating remainder tie-breaking by ascending StationId.value
    StationManager tie_mgr;
    const StationId t0 = tie_mgr.AddStation(CompanyId{0}, TownId{0}, TileCoord{5, 5, 0}, 2);
    const StationId t1 = tie_mgr.AddStation(CompanyId{1}, TownId{0}, TileCoord{5, 6, 0}, 2);
    const StationId t2 = tie_mgr.AddStation(CompanyId{2}, TownId{0}, TileCoord{6, 5, 0}, 2);
    tie_mgr.GetStation(t0).ratings[0] = 150u;
    tie_mgr.GetStation(t1).ratings[0] = 150u;
    tie_mgr.GetStation(t2).ratings[0] = 150u;

    const uint32_t tie_added = tie_mgr.DistributeCargo(TileCoord{5, 5, 0}, CargoTypeId{0}, 5u, rng, scratch);
    REQUIRE(tie_added == 5u);
    REQUIRE(tie_mgr.GetStation(t0).waiting_cargo[0] == 2u);
    REQUIRE(tie_mgr.GetStation(t1).waiting_cargo[0] == 2u);
    REQUIRE(tie_mgr.GetStation(t2).waiting_cargo[0] == 1u);

    // max_waiting_capacity clamping
    tie_mgr.GetStation(t0).max_waiting_capacity = 4u;  // 2 left
    tie_mgr.GetStation(t1).max_waiting_capacity = 2u;  // 0 left
    tie_mgr.GetStation(t2).max_waiting_capacity = 3u;  // 2 left
    const uint32_t clamped_added = tie_mgr.DistributeCargo(TileCoord{5, 5, 0}, CargoTypeId{0}, 15u, rng, scratch);
    REQUIRE(clamped_added == 4u);
    REQUIRE(tie_mgr.GetStation(t0).waiting_cargo[0] == 4u);
    REQUIRE(tie_mgr.GetStation(t1).waiting_cargo[0] == 2u);
    REQUIRE(tie_mgr.GetStation(t2).waiting_cargo[0] == 3u);
}

TEST_CASE("PickupCargo updates waiting cargo, recency, speed, age, and ever_served", "[station]") {
    StationManager mgr;
    const StationId sid = mgr.AddStation(CompanyId{0}, TownId{2}, TileCoord{20, 20, 1}, 4);
    const CargoTypeId mail{2};

    mgr.GetStation(sid).waiting_cargo[mail.value] = 120u;
    mgr.GetStation(sid).time_since_pickup[mail.value] = 15u;

    const uint32_t picked1 = mgr.PickupCargo(sid, mail, 50u, 110u, 2u);
    REQUIRE(picked1 == 50u);
    const Station& st = mgr.GetStation(sid);
    REQUIRE(st.waiting_cargo[mail.value] == 70u);
    REQUIRE(st.time_since_pickup[mail.value] == 0u);
    REQUIRE(st.last_vehicle_speed[mail.value] == 110u);
    REQUIRE(st.last_vehicle_age_years[mail.value] == 2u);
    REQUIRE(st.ever_served[mail.value]);

    // Picking up more than available caps at available
    const uint32_t picked2 = mgr.PickupCargo(sid, mail, 200u, 140u, 0u);
    REQUIRE(picked2 == 70u);
    REQUIRE(st.waiting_cargo[mail.value] == 0u);
    REQUIRE(st.last_vehicle_speed[mail.value] == 140u);
    REQUIRE(st.last_vehicle_age_years[mail.value] == 0u);

    // Invalid calls return 0 safely
    REQUIRE(mgr.PickupCargo(StationId::Invalid(), mail, 10u, 100u, 1u) == 0u);
    REQUIRE(mgr.PickupCargo(StationId{99}, mail, 10u, 100u, 1u) == 0u);
    REQUIRE(mgr.PickupCargo(sid, CargoTypeId{NUM_CLASSIC_CARGO_TYPES}, 10u, 100u, 1u) == 0u);
    REQUIRE(mgr.PickupCargo(sid, mail, 0u, 100u, 1u) == 0u);
}

TEST_CASE("StationManager Serialize/Deserialize round-trip and malformed rejection", "[station]") {
    StationManager mgr;
    const StationId s0 = mgr.AddStation(CompanyId{1}, TownId{3}, TileCoord{12, -4, 2}, 5);
    const StationId s1 = mgr.AddStation(CompanyId{2}, TownId{7}, TileCoord{80, 90, 0}, 3);

    Station& st0 = mgr.GetStation(s0);
    st0.has_statue_in_town = true;
    st0.max_waiting_capacity = 2048u;
    st0.waiting_cargo[1] = 350u;
    st0.ratings[1] = 210u;
    st0.time_since_pickup[1] = 4u;
    st0.last_vehicle_speed[1] = 120u;
    st0.last_vehicle_age_years[1] = 1u;
    st0.ever_served[1] = true;
    st0.accepts_cargo[0] = false;

    Station& st1 = mgr.GetStation(s1);
    st1.active = false;
    st1.waiting_cargo[0] = 12u;

    std::vector<uint8_t> bytes;
    BinaryWriter w(bytes);
    mgr.Serialize(w);

    StationManager restored;
    BinaryReader r(bytes);
    REQUIRE(restored.Deserialize(r));
    REQUIRE(r.Ok());
    REQUIRE(r.Remaining() == 0u);
    REQUIRE(restored.StationCount() == 2u);

    const Station& r0 = restored.GetStation(s0);
    REQUIRE(r0.id == s0);
    REQUIRE(r0.owner == CompanyId{1});
    REQUIRE(r0.town == TownId{3});
    REQUIRE(r0.tile == TileCoord{12, -4, 2});
    REQUIRE(r0.catchment_radius == 5u);
    REQUIRE(r0.has_statue_in_town);
    REQUIRE(r0.active);
    REQUIRE(r0.max_waiting_capacity == 2048u);
    REQUIRE(r0.waiting_cargo[1] == 350u);
    REQUIRE(r0.ratings[1] == 210u);
    REQUIRE(r0.time_since_pickup[1] == 4u);
    REQUIRE(r0.last_vehicle_speed[1] == 120u);
    REQUIRE(r0.last_vehicle_age_years[1] == 1u);
    REQUIRE(r0.ever_served[1]);
    REQUIRE_FALSE(r0.accepts_cargo[0]);

    const Station& r1 = restored.GetStation(s1);
    REQUIRE_FALSE(r1.active);
    REQUIRE(r1.waiting_cargo[0] == 12u);

    // Malformed: truncated
    std::vector<uint8_t> truncated(bytes.begin(), bytes.begin() + bytes.size() / 2);
    BinaryReader r_trunc(truncated);
    REQUIRE_FALSE(restored.Deserialize(r_trunc));
    REQUIRE(restored.StationCount() == 2u);

    // Malformed: wrong cargo_slots
    std::vector<uint8_t> bad_slots = bytes;
    bad_slots[4] = 99u;
    BinaryReader r_slots(bad_slots);
    REQUIRE_FALSE(restored.Deserialize(r_slots));
    REQUIRE(restored.StationCount() == 2u);

    // Malformed: huge station count exceeding remaining bytes
    std::vector<uint8_t> huge_count = bytes;
    huge_count[0] = 0xFFu;
    huge_count[1] = 0xFFu;
    huge_count[2] = 0x00u;
    huge_count[3] = 0x00u;
    BinaryReader r_huge(huge_count);
    REQUIRE_FALSE(restored.Deserialize(r_huge));
    REQUIRE(restored.StationCount() == 2u);

    // Malformed: non-sequential station id
    std::vector<uint8_t> bad_id = bytes;
    bad_id[5] = 42u;  // first station id.value
    BinaryReader r_bad_id(bad_id);
    REQUIRE_FALSE(restored.Deserialize(r_bad_id));
    REQUIRE(restored.StationCount() == 2u);
}
