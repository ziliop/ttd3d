#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeTerrainAppearance.hpp"

#include <cmath>

using ttd3d::presentation::NativeTerrainColorVariation;
using ttd3d::presentation::IsNativeEligibleSeaWater;
using ttd3d::presentation::NativeSeaShoreInfluence;
using ttd3d::presentation::NativeWaterCornerTopology;

TEST_CASE("Native terrain color variation is deterministic and bounded", "[presentation_3d][terrain][appearance]") {
    for (int y = 0; y < 96; y += 7) {
        for (int x = 0; x < 96; x += 7) {
            const float value = NativeTerrainColorVariation(x, y);
            CHECK(value == NativeTerrainColorVariation(x, y));
            CHECK(std::isfinite(value));
            CHECK(value >= -0.006f);
            CHECK(value <= 0.038f);
        }
    }
}

TEST_CASE("Native terrain variation has coherent non-grid spatial structure", "[presentation_3d][terrain][appearance]") {
    float minimum = 1.0f;
    float maximum = -1.0f;
    float largest_neighbor_step = 0.0f;
    for (int y = 0; y < 128; ++y) {
        for (int x = 0; x < 128; ++x) {
            const float value = NativeTerrainColorVariation(x, y);
            minimum = std::min(minimum, value);
            maximum = std::max(maximum, value);
            if (x > 0) largest_neighbor_step = std::max(largest_neighbor_step, std::abs(value - NativeTerrainColorVariation(x - 1, y)));
            if (y > 0) largest_neighbor_step = std::max(largest_neighbor_step, std::abs(value - NativeTerrainColorVariation(x, y - 1)));
        }
    }

    CHECK(maximum - minimum > 0.012f);
    CHECK(largest_neighbor_step < 0.014f);
    CHECK(NativeTerrainColorVariation(12, 8) != NativeTerrainColorVariation(16, 8));
    CHECK(NativeTerrainColorVariation(12, 8) != NativeTerrainColorVariation(20, 8));
}

TEST_CASE("Native sea shore influence uses only known nearby land topology", "[presentation_3d][water][appearance]") {
    NativeWaterCornerTopology topology{};
    for (auto& sample : topology) sample = {true, 6, 0}; // Known sea everywhere.
    const float OpenSea = NativeSeaShoreInfluence(topology);
    CHECK(OpenSea == 0.0f);

    // Row-major [-3..2] neighborhood: center tile (offset 0,0) touches corner.
    topology[3 * 6 + 3] = {true, 0, 0};
    const float AdjacentLand = NativeSeaShoreInfluence(topology);
    CHECK(AdjacentLand == 1.0f);
    CHECK(AdjacentLand > OpenSea);

    topology[3 * 6 + 3] = {true, 6, 0};
    topology[3 * 6 + 5] = {true, 0, 0}; // Two tiles away from the corner.
    const float DistantLand = NativeSeaShoreInfluence(topology);
    CHECK(DistantLand > 0.0f);
    CHECK(DistantLand < AdjacentLand);

    topology[3 * 6 + 5] = {true, 7, 0}; // Void is not land.
    CHECK(NativeSeaShoreInfluence(topology) == 0.0f);
    topology[3 * 6 + 5] = {false, 0, 0}; // Missing sample is not land either.
    CHECK(NativeSeaShoreInfluence(topology) == 0.0f);

    topology[3 * 6 + 5] = {true, 6, 1u << 3u}; // River water is not land.
    CHECK(NativeSeaShoreInfluence(topology) == 0.0f);
}

TEST_CASE("Only ordinary sea tiles receive the shoreline treatment", "[presentation_3d][water][appearance]") {
    CHECK(IsNativeEligibleSeaWater(6, 0));
    CHECK(IsNativeEligibleSeaWater(6, 1));
    CHECK(IsNativeEligibleSeaWater(6, 4));
    CHECK(IsNativeEligibleSeaWater(6, 5));
    CHECK_FALSE(IsNativeEligibleSeaWater(6, 2)); // Lock
    CHECK_FALSE(IsNativeEligibleSeaWater(6, 3)); // Depot
    CHECK_FALSE(IsNativeEligibleSeaWater(6, 1u << 3u)); // Canal
    CHECK_FALSE(IsNativeEligibleSeaWater(6, 2u << 3u)); // River
    CHECK_FALSE(IsNativeEligibleSeaWater(5, 0));
}
