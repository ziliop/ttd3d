#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ttd3d::presentation {

/** One authoritative native tile sample around a world-grid corner. */
struct NativeWaterTopologySample {
    bool present = false;
    std::uint8_t tile_type = 7;
    std::uint8_t reserved = 0;
};

/** Fixed 6x6 neighborhood; callers perform no more than 36 topology probes. */
using NativeWaterCornerTopology = std::array<NativeWaterTopologySample, 36>;

/** OpenTTD encodes WaterTileType in reserved[0:2] and WaterClass in [3:4]. */
[[nodiscard]] inline bool IsNativeEligibleSeaWater(std::uint8_t tile_type, std::uint8_t reserved) noexcept {
    if (tile_type != 6 || ((reserved >> 3u) & 0x03u) != 0u) return false;
    const std::uint8_t water_tile_type = reserved & 0x07u;
    // Clear, coast and rocky sea tiles. Locks and depots keep their own color.
    return water_tile_type == 0u || water_tile_type == 1u || water_tile_type == 4u || water_tile_type == 5u;
}

/** Natural river water excludes canals, locks and depots. */
[[nodiscard]] inline bool IsNativeEligibleRiverWater(std::uint8_t tile_type, std::uint8_t reserved) noexcept {
    if (tile_type != 6 || ((reserved >> 3u) & 0x03u) != 2u) return false;
    const std::uint8_t water_tile_type = reserved & 0x07u;
    return water_tile_type == 0u || water_tile_type == 1u || water_tile_type == 4u || water_tile_type == 5u;
}

/** River fraction among natural water tiles touching this corner. */
[[nodiscard]] inline float NativeRiverCornerWeight(const NativeWaterCornerTopology& topology) noexcept {
    int rivers = 0;
    int natural_water = 0;
    for (const std::size_t index : {std::size_t{14}, std::size_t{15}, std::size_t{20}, std::size_t{21}}) {
        const auto& sample = topology[index];
        if (!sample.present) continue;
        if (IsNativeEligibleRiverWater(sample.tile_type, sample.reserved)) {
            ++rivers;
            ++natural_water;
        } else if (IsNativeEligibleSeaWater(sample.tile_type, sample.reserved)) {
            ++natural_water;
        }
    }
    return natural_water > 0 ? static_cast<float>(rivers) / static_cast<float>(natural_water) : 0.0f;
}

/**
 * Returns a smooth [0,1] shore influence at a tile-grid corner. Missing and
 * void tiles are deliberately ignored: absence of a sample is not evidence of
 * land. Input order is row-major for offsets [-3..2] in Y and X.
 */
[[nodiscard]] inline float NativeSeaShoreInfluence(const NativeWaterCornerTopology& topology) noexcept {
    int nearest_land_distance_squared = 16;
    std::size_t sample_index = 0;
    for (int dy = -3; dy <= 2; ++dy) {
        for (int dx = -3; dx <= 2; ++dx, ++sample_index) {
            const auto& sample = topology[sample_index];
            if (!sample.present || sample.tile_type == 6 || sample.tile_type == 7 || sample.tile_type > 10) continue;
            const bool known_land = sample.tile_type <= 5 || (sample.tile_type >= 8 && sample.tile_type <= 10);
            if (!known_land) continue;
            const int x_distance = dx > 0 ? dx : (dx < -1 ? -dx - 1 : 0);
            const int y_distance = dy > 0 ? dy : (dy < -1 ? -dy - 1 : 0);
            const int distance_squared = x_distance * x_distance + y_distance * y_distance;
            nearest_land_distance_squared = std::min(nearest_land_distance_squared, distance_squared);
            if (nearest_land_distance_squared == 0) return 1.0f;
        }
    }
    const float nearest_land_distance = std::sqrt(static_cast<float>(nearest_land_distance_squared));
    const float falloff = std::clamp(1.0f - nearest_land_distance / 3.0f, 0.0f, 1.0f);
    return falloff * falloff * (3.0f - 2.0f * falloff);
}

namespace detail {

[[nodiscard]] inline float TerrainLatticeValue(std::int32_t x, std::int32_t y) noexcept {
    std::uint32_t value = static_cast<std::uint32_t>(x) * 0x8DA6B343u;
    value ^= static_cast<std::uint32_t>(y) * 0xD8163841u;
    value ^= 0xCB1AB31Fu;
    value ^= value >> 16u;
    value *= 0x7FEB352Du;
    value ^= value >> 15u;
    value *= 0x846CA68Bu;
    value ^= value >> 16u;
    return static_cast<float>(value & 0x00FFFFFFu) * (2.0f / 16777215.0f) - 1.0f;
}

[[nodiscard]] inline float SmoothTerrainNoise(float x, float y) noexcept {
    const auto ix = static_cast<std::int32_t>(std::floor(x));
    const auto iy = static_cast<std::int32_t>(std::floor(y));
    const float fx = x - static_cast<float>(ix);
    const float fy = y - static_cast<float>(iy);
    const float sx = fx * fx * (3.0f - 2.0f * fx);
    const float sy = fy * fy * (3.0f - 2.0f * fy);
    const float north = std::lerp(TerrainLatticeValue(ix, iy), TerrainLatticeValue(ix + 1, iy), sx);
    const float south = std::lerp(TerrainLatticeValue(ix, iy + 1), TerrainLatticeValue(ix + 1, iy + 1), sx);
    return std::lerp(north, south, sy);
}

}  // namespace detail

/**
 * Small, deterministic linear-color offset for native natural ground.
 * Layered smooth value noise avoids the four-tile grid pattern while keeping
 * OpenTTD terrain classes and topology visually dominant.
 */
[[nodiscard]] inline float NativeTerrainColorVariation(std::int32_t tile_x, std::int32_t tile_y) noexcept {
    const float x = static_cast<float>(tile_x);
    const float y = static_cast<float>(tile_y);
    const float macro = detail::SmoothTerrainNoise(x * 0.045f, y * 0.045f);
    const float meso = detail::SmoothTerrainNoise(x * 0.18f + 17.0f, y * 0.18f - 9.0f);
    const float micro = detail::SmoothTerrainNoise(x * 0.48f - 31.0f, y * 0.48f + 23.0f);
    const float layered = macro * 0.55f + meso * 0.30f + micro * 0.15f;
    return std::clamp(0.016f + layered * 0.022f, -0.006f, 0.038f);
}

}  // namespace ttd3d::presentation
