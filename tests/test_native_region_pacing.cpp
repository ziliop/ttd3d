#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeRegionPacing.hpp"

using ttd3d::presentation::NativeRegionPacing;

TEST_CASE("Native region burst interval requires an active world and complete overview before the first fleet",
          "[presentation][native_region_pacing]") {
    NativeRegionPacing pacing;
    for (bool active : {false, true}) {
        for (bool overview : {false, true}) {
            for (bool fleet_ready : {false, true}) {
                const float expected = active && overview && !fleet_ready ? 0.10f : 1.0f;
                CHECK(pacing.IntervalSeconds(active, overview, fleet_ready) == expected);
            }
        }
    }

    pacing.FleetSubmitted();
    for (bool active : {false, true}) {
        for (bool overview : {false, true}) {
            for (bool fleet_ready : {false, true}) {
                CHECK(pacing.IntervalSeconds(active, overview, fleet_ready) == 1.0f);
            }
        }
    }
}

TEST_CASE("Native region burst makes the first fleet due after nine submissions and stays bounded during panning",
          "[presentation][native_region_pacing]") {
    NativeRegionPacing pacing;
    CHECK_FALSE(pacing.FleetDue());
    for (int i = 0; i < 8; ++i) {
        pacing.RegionSubmitted();
        CHECK_FALSE(pacing.FleetDue());
        CHECK(pacing.IntervalSeconds(true, true, false) == 0.10f);
    }
    pacing.RegionSubmitted();
    CHECK(pacing.FleetDue());
    // Repeated submissions, such as a rapidly moving focus, cannot wrap the count.
    for (int i = 0; i < 1000; ++i) {
        pacing.RegionSubmitted();
        REQUIRE(pacing.FleetDue());
    }
    pacing.FleetSubmitted();
    CHECK_FALSE(pacing.FleetDue());
    CHECK(pacing.IntervalSeconds(true, true, false) == 1.0f);
    for (int i = 0; i < 20; ++i) {
        pacing.RegionSubmitted();
        CHECK_FALSE(pacing.FleetDue());
    }

    pacing.Reset();
    CHECK_FALSE(pacing.FleetDue());
    CHECK(pacing.IntervalSeconds(true, true, false) == 0.10f);
    for (int i = 0; i < 8; ++i) pacing.RegionSubmitted();
    CHECK_FALSE(pacing.FleetDue());
    pacing.RegionSubmitted();
    CHECK(pacing.FleetDue());
}

TEST_CASE("An early fleet submission ends the burst after four regions",
          "[presentation][native_region_pacing]") {
    NativeRegionPacing pacing;
    for (int i = 0; i < 4; ++i) pacing.RegionSubmitted();
    CHECK_FALSE(pacing.FleetDue());
    pacing.FleetSubmitted();
    CHECK(pacing.IntervalSeconds(true, true, false) == 1.0f);
    for (int i = 0; i < 20; ++i) {
        pacing.RegionSubmitted();
        CHECK_FALSE(pacing.FleetDue());
    }
}
