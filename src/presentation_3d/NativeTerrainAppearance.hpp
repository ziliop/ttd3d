#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ttd3d::presentation {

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
