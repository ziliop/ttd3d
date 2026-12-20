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
    for (auto& sample : topology) sample = {true, 6}; // Known water everywhere.
    const float OpenSea = NativeSeaShoreInfluence(topology);
    CHECK(OpenSea == 0.0f);

    // Row-major [-3..2] neighborhood: center tile (offset 0,0) touches corner.
    topology[3 * 6 + 3] = {true, 0};
    const float AdjacentLand = NativeSeaShoreInfluence(topology);
    CHECK(AdjacentLand == 1.0f);
    CHECK(AdjacentLand > OpenSea);

    topology[3 * 6 + 3] = {true, 6};
    topology[3 * 6 + 5] = {true, 0}; // Two tiles away from the corner.
    const float DistantLand = NativeSeaShoreInfluence(topology);
    CHECK(DistantLand > 0.0f);
    CHECK(DistantLand < AdjacentLand);

    topology[3 * 6 + 5] = {true, 7}; // Void is not land.
    CHECK(NativeSeaShoreInfluence(topology) == 0.0f);
    topology[3 * 6 + 5] = {}; // Missing sample is not land either.
    CHECK(NativeSeaShoreInfluence(topology) == 0.0f);

    topology[3 * 6 + 5] = {true, 6}; // Water class is irrelevant to land detection.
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


TEST_CASE("Only ordinary native river water is eligible", "[presentation_3d][water][river]") {
    using ttd3d::presentation::IsNativeEligibleRiverWater;
    // TileRecord::reserved packs WaterTileType in bits 0..2; non-lock
    // WaterClass in bits 3..4. A lock uses those class bits for its part.
    constexpr std::uint8_t river_class = 2u << 3u;
    for (const std::uint8_t kind : {0u, 1u, 4u, 5u}) {
        CHECK(IsNativeEligibleRiverWater(6, river_class | kind));
        CHECK_FALSE(IsNativeEligibleRiverWater(6, kind)); // sea
        CHECK_FALSE(IsNativeEligibleRiverWater(6, (1u << 3u) | kind)); // canal
        CHECK_FALSE(IsNativeEligibleRiverWater(6, (3u << 3u) | kind)); // invalid class
        CHECK_FALSE(IsNativeEligibleRiverWater(0, river_class | kind)); // land
        CHECK_FALSE(IsNativeEligibleRiverWater(7, river_class | kind)); // void
        CHECK_FALSE(IsNativeEligibleRiverWater(8, river_class | kind)); // structure
    }
    CHECK_FALSE(IsNativeEligibleRiverWater(6, river_class | 2u)); // lock part bits resemble river class
    CHECK_FALSE(IsNativeEligibleRiverWater(6, river_class | 3u)); // water depot
    CHECK_FALSE(IsNativeEligibleRiverWater(6, river_class | 6u));
    CHECK_FALSE(IsNativeEligibleRiverWater(6, river_class | 7u));
}

TEST_CASE("River corner weight uses only eligible touching water", "[presentation_3d][water][river]") {
    using ttd3d::presentation::NativeRiverCornerWeight;
    constexpr std::uint8_t river = 2u << 3u;
    constexpr std::uint8_t canal = 1u << 3u;
    // In the row-major [-3..2] neighborhood the four touching offsets are
    // (-1,-1), (0,-1), (-1,0), (0,0).
    constexpr std::array<std::size_t, 4> touching{2 * 6 + 2, 2 * 6 + 3, 3 * 6 + 2, 3 * 6 + 3};
    NativeWaterCornerTopology topology{};
    CHECK(NativeRiverCornerWeight(topology) == 0.0f);
    for (const auto i : touching) topology[i] = {true, 6, river};
    CHECK(NativeRiverCornerWeight(topology) == 1.0f);
    for (const auto i : touching) topology[i] = {true, 6, 0};
    CHECK(NativeRiverCornerWeight(topology) == 0.0f);

    for (const auto river_position : touching) {
        for (const auto i : touching) topology[i] = {true, 6, 0};
        topology[river_position] = {true, 6, river};
        CHECK(NativeRiverCornerWeight(topology) == 0.25f);
        for (const auto i : touching) topology[i] = {true, 6, river};
        topology[river_position] = {true, 6, 0};
        CHECK(NativeRiverCornerWeight(topology) == 0.75f);
    }
    topology[touching[0]] = {true, 6, river | 1u};
    topology[touching[1]] = {true, 6, river | 4u};
    topology[touching[2]] = {true, 6, 5u};
    topology[touching[3]] = {true, 6, 0};
    CHECK(NativeRiverCornerWeight(topology) == 0.5f);

    topology = {};
    topology[touching[0]] = {true, 6, river};
    topology[touching[1]] = {false, 6, 0}; // missing sea cannot dilute river
    topology[touching[2]] = {true, 7, 0}; // void
    topology[touching[3]] = {true, 6, canal}; // canal
    CHECK(NativeRiverCornerWeight(topology) == 1.0f);
    topology[touching[1]] = {true, 8, 0}; // structure
    topology[touching[2]] = {true, 6, river | 2u}; // lock
    topology[touching[3]] = {true, 6, river | 3u}; // depot
    CHECK(NativeRiverCornerWeight(topology) == 1.0f);
    topology[touching[0]] = {true, 0, river}; // no eligible water remains
    CHECK(NativeRiverCornerWeight(topology) == 0.0f);
    for (std::size_t i = 0; i < topology.size(); ++i) {
        if (std::find(touching.begin(), touching.end(), i) == touching.end()) topology[i] = {true, 6, river};
    }
    CHECK(NativeRiverCornerWeight(topology) == 0.0f); // non-touching river never contributes
}
