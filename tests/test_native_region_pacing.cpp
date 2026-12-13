#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeRegionPacing.hpp"
#include "presentation_3d/NativeTerrainRefresh.hpp"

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

TEST_CASE("Post-fleet overview refill requests only missing regions and respects fleet pacing",
          "[presentation][native_region_pacing]") {
    for (int x : {0, 3, 7}) {
        for (int y : {0, 2, 3}) {
            NativeRegionPacing pacing;
            pacing.FleetSubmitted();
            bool loaded[8][4]{};
            const auto cached = [&](int col, int row) { return loaded[col][row]; };
            const int count = (1 + (x > 0) + (x + 1 < 8)) *
                              (1 + (y > 0) + (y + 1 < 4));
            int regions = 0;
            int since_fleet = 0;
            while (regions < count) {
                const auto next = pacing.Next(x, y, 8, 4, cached);
                REQUIRE(next.refill);
                if (next.fleet) {
                    REQUIRE(since_fleet == 2);
                    pacing.FleetSubmitted();
                    since_fleet = 0;
                } else {
                    REQUIRE(since_fleet < 2);
                    REQUIRE((next.x >= 0 && next.x < 8 && next.y >= 0 && next.y < 4));
                    REQUIRE((next.x >= x - 1 && next.x <= x + 1 &&
                             next.y >= y - 1 && next.y <= y + 1));
                    REQUIRE_FALSE(cached(next.x, next.y));
                    if (regions == 0) {
                        CHECK(next.x == x);
                        CHECK(next.y == y);
                    }
                    loaded[next.x][next.y] = true;
                    pacing.RegionSubmitted();
                    ++regions;
                    ++since_fleet;
                }
            }
            auto next = pacing.Next(x, y, 8, 4, cached);
            CHECK_FALSE(next.refill);
            REQUIRE(next.fleet);
            CHECK_FALSE(next.refill);
            pacing.FleetSubmitted();
            next = pacing.Next(x, y, 8, 4, cached);
            REQUIRE_FALSE(next.fleet);
            CHECK_FALSE(next.refill);
            CHECK(next.x == x);
            CHECK(next.y == y);
            pacing.RegionSubmitted();
            next = pacing.Next(x, y, 8, 4, cached);
            CHECK(next.fleet);
            CHECK_FALSE(next.refill);
        }
    }
}

TEST_CASE("A late camera jump reports refill even when a fleet is due",
          "[presentation][native_region_pacing]") {
    NativeRegionPacing pacing;
    pacing.FleetSubmitted();
    bool loaded[8][4]{};
    const auto cached = [&](int col, int row) { return loaded[col][row]; };
    for (int i = 0; i < 2; ++i) {
        const auto next = pacing.Next(1, 1, 8, 4, cached);
        REQUIRE_FALSE(next.fleet);
        loaded[next.x][next.y] = true;
        pacing.RegionSubmitted();
    }
    const auto due = pacing.Next(6, 2, 8, 4, cached);
    REQUIRE(due.fleet);
    CHECK(due.refill);
    pacing.FleetSubmitted();
    const auto focus = pacing.Next(6, 2, 8, 4, cached);
    REQUIRE_FALSE(focus.fleet);
    CHECK(focus.refill);
    CHECK(focus.x == 6);
    CHECK(focus.y == 2);
}

TEST_CASE("Refill interval remains fast after fleet submission only for an active complete overview",
          "[presentation][native_region_pacing]") {
    NativeRegionPacing pacing;
    for (bool submitted : {false, true}) {
        if (submitted) pacing.FleetSubmitted();
        for (bool active : {false, true}) {
            for (bool overview : {false, true}) {
                for (bool fleet_ready : {false, true}) {
                    for (bool refill : {false, true}) {
                        const bool fast = active && overview &&
                                          (refill || (!fleet_ready && !submitted));
                        CHECK(pacing.IntervalSeconds(active, overview, fleet_ready, refill) ==
                              (fast ? 0.10f : 1.0f));
                    }
                }
            }
        }
    }
}

TEST_CASE("Successful terrain changes refresh cached neighbors while quotes and failures leave them alone",
          "[presentation][native_region_pacing]") {
    using Kind = Ttd3dBridge::RequestKind;
    using ttd3d::presentation::NeedsTerrainRefresh;
    for (Kind kind : {Kind::BuildRailLine, Kind::BuildBridge, Kind::TerraformLand,
                      Kind::ClearArea, Kind::BuildRoadStop, Kind::PlantTreeArea, Kind::RemoveSignal}) {
        CHECK(NeedsTerrainRefresh(kind, true, false));
        CHECK_FALSE(NeedsTerrainRefresh(kind, false, false));
        CHECK_FALSE(NeedsTerrainRefresh(kind, true, true));
    }
    for (Kind kind : {Kind::SetPaused, Kind::IncreaseLoan, Kind::QueryBridgeSpec, Kind::BuyTrain}) {
        CHECK_FALSE(NeedsTerrainRefresh(kind, true, false));
    }
}
