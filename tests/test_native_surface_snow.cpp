#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include "ttd3d_bridge_protocol.h"

TEST_CASE("native structure snow coverage matches OpenTTD strict tile maximum snowline rule",
          "[bridge][climate][snow]") {
    // OpenTTD 16.0-RC2 GetTileMaxZ(tile) returns the maximum of the tile's N,
    // W, E and S TileHeight corners (src/tile_map.cpp). The bridge exposes the
    // same four vertices as north, east, south and west. The order is immaterial
    // to the max; the native HasSnow rule for House/Station/Industry/Object is
    // GetTileMaxZ(tile) > GetSnowLine() (src/newgrf_commons.cpp).
    // OpenTTD defines MAX_TILE_HEIGHT=255 and MAX_SNOWLINE_HEIGHT=253 in
    // src/tile_type.h. GetSnowLine() returns uint8 and NewGRF snowline tables
    // may preserve 0xFF as the no-snow sentinel (src/newgrf_act0_globalvar.cpp),
    // so cover the complete 0..255 runtime domain. Exercise every possible max
    // height and snowline at each corner; max is order-independent, so these
    // cases cover every observable outcome without enumerating 256^4 tuples.
    constexpr uint16_t kMaxTileHeight = 255u;
    constexpr uint16_t kMaxRuntimeSnowlineHeight = 255u;
    for (uint16_t max_height = 0; max_height <= kMaxTileHeight; ++max_height) {
        for (int32_t snow_line = 0; snow_line <= kMaxRuntimeSnowlineHeight; ++snow_line) {
            const auto IsAboveWithCorner = [max_height, snow_line](std::size_t elevated_corner) {
                uint8_t corners[4] = {0u, 0u, 0u, 0u};
                corners[elevated_corner] = static_cast<uint8_t>(max_height);
                const uint8_t get_tile_max_z = std::max({corners[0], corners[1], corners[2], corners[3]});
                return Ttd3dBridge::IsTileAboveSnowLine(
                           corners[0], corners[1], corners[2], corners[3], snow_line) ==
                       (static_cast<int32_t>(get_tile_max_z) > snow_line);
            };
            for (std::size_t corner = 0; corner < 4u; ++corner) CHECK(IsAboveWithCorner(corner));
        }
    }

    // The equality boundary is deliberate: HasSnow is false at exactly the
    // snowline and becomes true only when the leveled maximum rises above it.
    CHECK_FALSE(Ttd3dBridge::IsTileAboveSnowLine(4u, 7u, 3u, 6u, 7u));
    CHECK(Ttd3dBridge::IsTileAboveSnowLine(4u, 8u, 3u, 6u, 7u));
    CHECK_FALSE(Ttd3dBridge::IsTileAboveSnowLine(4u, 6u, 3u, 5u, 7u));
}
