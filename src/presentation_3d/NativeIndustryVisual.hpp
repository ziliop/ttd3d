#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace ttd3d::presentation {

// OpenTTD 16.0-RC2 IndustryTypes in third_party/openttd/src/table/build_industry.h.
enum class OpenTtdIndustryType : uint8_t {
    CoalMine = 0,
    PowerStation = 1,
    Sawmill = 2,
    Forest = 3,
    OilRig = 5,
    Factory = 6,
    SteelMill = 8,
    Farm = 9,
    IronMine = 18,
};

enum class NativeIndustryVisual : uint8_t {
    CoalMine,
    PowerStation,
    Sawmill,
    Forest,
    OilRig,
    Factory,
    SteelMill,
    Farm,
    IronMine,
};

[[nodiscard]] constexpr NativeIndustryVisual SelectNativeIndustryVisual(uint8_t type) noexcept {
    switch (static_cast<OpenTtdIndustryType>(type)) {
        case OpenTtdIndustryType::CoalMine: return NativeIndustryVisual::CoalMine;
        case OpenTtdIndustryType::PowerStation: return NativeIndustryVisual::PowerStation;
        case OpenTtdIndustryType::Sawmill: return NativeIndustryVisual::Sawmill;
        case OpenTtdIndustryType::Forest: return NativeIndustryVisual::Forest;
        case OpenTtdIndustryType::OilRig: return NativeIndustryVisual::OilRig;
        case OpenTtdIndustryType::SteelMill: return NativeIndustryVisual::SteelMill;
        case OpenTtdIndustryType::Farm: return NativeIndustryVisual::Farm;
        case OpenTtdIndustryType::IronMine: return NativeIndustryVisual::IronMine;
        case OpenTtdIndustryType::Factory:
        default: return NativeIndustryVisual::Factory;
    }
}

struct NativeForestTree {
    float tile_u;
    float tile_v;
    float yaw_degrees;
    float scale;
};

// Forests are industries occupying individual tiles. The bridge supplies
// those tiles but no per-tree state. Use two stable conifers on each one.
[[nodiscard]] constexpr std::array<NativeForestTree, 2> PlaceNativeForestTrees(
    uint32_t industry_id, int32_t tile_x, int32_t tile_y) noexcept {
    uint32_t seed = industry_id * 747796405u +
        static_cast<uint32_t>(tile_x) * 2891336453u +
        static_cast<uint32_t>(tile_y) * 277803737u;
    const bool flip_diagonal = (seed & 1u) != 0;
    std::array<NativeForestTree, 2> trees{};
    for (std::size_t i = 0; i < trees.size(); ++i) {
        seed = seed * 1664525u + 1013904223u;
        const float side = i == 0 ? 0.28f : 0.72f;
        const float jitter_x = static_cast<float>((seed >> 8) & 0xFFu) * (0.12f / 255.0f) - 0.06f;
        const float jitter_y = static_cast<float>((seed >> 16) & 0xFFu) * (0.12f / 255.0f) - 0.06f;
        const float scale = 0.75f + static_cast<float>((seed >> 24) & 0xFFu) * (0.2f / 255.0f);
        trees[i] = {side + jitter_x, (flip_diagonal ? 1.0f - side : side) + jitter_y,
            static_cast<float>((seed >> 10) % 360u), scale};
    }
    return trees;
}

struct NativeIndustryCompoundScale {
    float scale_xy = 3.4f;
    float scale_z = 3.1f;
};

/**
 * Computes monumental 3D compound scaling for multi-tile OpenTTD industries
 * (2x2..4x4 tiles) whose base procedural meshes span ~900x600 cm on 1600 cm tiles.
 */
[[nodiscard]] inline NativeIndustryCompoundScale ComputeNativeIndustryCompoundScale(
    int span_tiles_x, int span_tiles_y, float tile_size_cm) noexcept {
    const int min_span = span_tiles_x < span_tiles_y ? span_tiles_x : span_tiles_y;
    const float effective_span = min_span > 2 ? static_cast<float>(min_span) : 2.4f;
    float scale_xy = effective_span * (tile_size_cm / 1100.0f);
    if (scale_xy < 3.4f) scale_xy = 3.4f;
    if (scale_xy > 5.2f) scale_xy = 5.2f;
    float scale_z = scale_xy * 0.92f;
    if (scale_z < 3.1f) scale_z = 3.1f;
    if (scale_z > 4.8f) scale_z = 4.8f;
    return {scale_xy, scale_z};
}

}  // namespace ttd3d::presentation
