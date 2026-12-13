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

TEST_CASE("Native region pacing schedules the first fleet after nine regions and later fleets after two",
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

    for (int cycle = 0; cycle < 3; ++cycle) {
        pacing.FleetSubmitted();
        CHECK_FALSE(pacing.FleetDue());
        CHECK(pacing.IntervalSeconds(true, true, false) == 1.0f);
        pacing.RegionSubmitted();
        CHECK_FALSE(pacing.FleetDue());
        pacing.RegionSubmitted();
        CHECK(pacing.FleetDue());
        pacing.RegionSubmitted();
        CHECK(pacing.FleetDue());
    }

    pacing.Reset();
    CHECK_FALSE(pacing.FleetDue());
    CHECK(pacing.IntervalSeconds(true, true, false) == 0.10f);
    for (int i = 0; i < 8; ++i) {
        pacing.RegionSubmitted();
        CHECK_FALSE(pacing.FleetDue());
    }
    pacing.RegionSubmitted();
    CHECK(pacing.FleetDue());
}

TEST_CASE("An early fleet submission clears the burst and starts two-region cycles",
          "[presentation][native_region_pacing]") {
    NativeRegionPacing pacing;
    for (int i = 0; i < 4; ++i) pacing.RegionSubmitted();
    CHECK_FALSE(pacing.FleetDue());
    pacing.FleetSubmitted();
    CHECK_FALSE(pacing.FleetDue());
    CHECK(pacing.IntervalSeconds(true, true, false) == 1.0f);
    pacing.RegionSubmitted();
    CHECK_FALSE(pacing.FleetDue());
    pacing.FleetSubmitted();
    CHECK_FALSE(pacing.FleetDue());
    pacing.RegionSubmitted();
    CHECK_FALSE(pacing.FleetDue());
    pacing.RegionSubmitted();
    CHECK(pacing.FleetDue());
}

TEST_CASE("Camera jumps take precedence over missing neighbors without starving fleet updates",
          "[presentation][native_region_pacing]") {
    NativeRegionPacing pacing;
    // Traverse a 4096 x 2048 world, crossing a chunk boundary every poll.
    for (int i = 0; i < 129; ++i) {
        const int x = i % 32;
        const int y = (i / 32) % 16;
        const auto next = pacing.Next(x, y, 32, 16, [](int, int) { return false; });
        const bool expected_fleet = i >= 9 && (i - 9) % 3 == 0;
        REQUIRE(next.fleet == expected_fleet);
        if (next.fleet) {
            pacing.FleetSubmitted();
        } else {
            CHECK(next.x == x);
            CHECK(next.y == y);
            pacing.RegionSubmitted();
        }
    }
}

TEST_CASE("Stationary views fill the clipped neighborhood once then alternate focus and fleet",
          "[presentation][native_region_pacing]") {
    for (int columns : {1, 2, 8}) {
        for (int rows : {1, 2, 4}) {
            for (int x = 0; x < columns; ++x) {
                for (int y = 0; y < rows; ++y) {
                    NativeRegionPacing pacing;
                    bool loaded[8][4]{};
                    const auto cached = [&](int col, int row) { return loaded[col][row]; };
                    const int count = (1 + (x > 0) + (x + 1 < columns)) *
                                      (1 + (y > 0) + (y + 1 < rows));
                    for (int i = 0; i < count; ++i) {
                        const auto next = pacing.Next(x, y, columns, rows, cached);
                        REQUIRE_FALSE(next.fleet);
                        REQUIRE((next.x >= 0 && next.x < columns && next.y >= 0 && next.y < rows));
                        REQUIRE((next.x >= x - 1 && next.x <= x + 1 && next.y >= y - 1 && next.y <= y + 1));
                        REQUIRE_FALSE(cached(next.x, next.y));
                        loaded[next.x][next.y] = true;
                        pacing.RegionSubmitted();
                    }
                    REQUIRE(pacing.Next(x, y, columns, rows, cached).fleet);
                    pacing.FleetSubmitted();
                    const auto refresh = pacing.Next(x, y, columns, rows, cached);
                    REQUIRE((!refresh.fleet && refresh.x == x && refresh.y == y));
                    pacing.RegionSubmitted();
                    CHECK(pacing.Next(x, y, columns, rows, cached).fleet);
                }
            }
        }
    }
}
