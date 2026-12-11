#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeIndustryVisual.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

using ttd3d::presentation::NativeIndustryVisual;
using ttd3d::presentation::PlaceNativeForestTrees;
using ttd3d::presentation::SelectNativeIndustryVisual;

TEST_CASE("Native industry tiles select the stock industry rather than a cargo proxy",
          "[presentation_3d][native_industry]") {
    // Use the copied OpenTTD enum's numeric values, independently of the production selectors.
    constexpr std::array<std::pair<uint8_t, NativeIndustryVisual>, 9> expected = {{
        {0, NativeIndustryVisual::CoalMine},
        {1, NativeIndustryVisual::PowerStation},
        {2, NativeIndustryVisual::Sawmill},
        {3, NativeIndustryVisual::Forest},
        {5, NativeIndustryVisual::OilRig},
        {6, NativeIndustryVisual::Factory},
        {8, NativeIndustryVisual::SteelMill},
        {9, NativeIndustryVisual::Farm},
        {18, NativeIndustryVisual::IronMine},
    }};
    for (const auto& [type, visual] : expected) {
        CHECK(SelectNativeIndustryVisual(type) == visual);
    }
    CHECK(SelectNativeIndustryVisual(4) == NativeIndustryVisual::Factory);
    CHECK(SelectNativeIndustryVisual(255) == NativeIndustryVisual::Factory);
}

TEST_CASE("Forest industry trunks stay on their own tile and are stable across rebuilds",
          "[presentation_3d][native_industry]") {
    const auto trees = PlaceNativeForestTrees(7, 10, 14);
    const auto repeat = PlaceNativeForestTrees(7, 10, 14);
    const auto next_tile = PlaceNativeForestTrees(7, 11, 14);
    const auto next_industry = PlaceNativeForestTrees(8, 10, 14);

    for (std::size_t i = 0; i < trees.size(); ++i) {
        const auto& tree = trees[i];
        CHECK(tree.tile_u == repeat[i].tile_u);
        CHECK(tree.tile_v == repeat[i].tile_v);
        CHECK(tree.yaw_degrees == repeat[i].yaw_degrees);
        CHECK(tree.scale == repeat[i].scale);
        CHECK(tree.tile_u >= 0.2f);
        CHECK(tree.tile_u <= 0.8f);
        CHECK(tree.tile_v >= 0.2f);
        CHECK(tree.tile_v <= 0.8f);
        CHECK(tree.yaw_degrees >= 0.0f);
        CHECK(tree.yaw_degrees < 360.0f);
        CHECK(tree.scale >= 0.75f);
        CHECK(tree.scale <= 0.95f);
    }
    CHECK(trees[1].tile_u - trees[0].tile_u > 0.3f);
    CHECK(trees[0].tile_u != next_tile[0].tile_u);
    CHECK(trees[0].tile_u != next_industry[0].tile_u);
}
