#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeTerrainAppearance.hpp"

#include <cmath>

using ttd3d::presentation::NativeTerrainColorVariation;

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
