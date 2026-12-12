#pragma once

#include <algorithm>
#include <array>

namespace ttd3d::presentation {

struct NativeBridgeRange {
    float begin_cm;
    float end_cm;

    [[nodiscard]] constexpr bool HasLength() const { return begin_cm < end_cm; }

    [[nodiscard]] constexpr NativeBridgeRange Intersect(NativeBridgeRange other) const {
        return {std::max(begin_cm, other.begin_cm), std::min(end_cm, other.end_cm)};
    }
};

struct NativeBridgeDeckSection {
    NativeBridgeRange range;
    bool is_middle;
};

// Offsets are relative to the start head's center, along the bridge axis.
// OpenTTD draws the outer two head tiles separately from the elevated middle.
[[nodiscard]] constexpr std::array<NativeBridgeDeckSection, 3> NativeBridgeDeckSections(
    float head_center_distance_cm, float tile_size_cm)
{
    const float half_tile = tile_size_cm * 0.5f;
    const float end_head_inner_edge = head_center_distance_cm - half_tile;
    return {{
        {{-half_tile, half_tile}, false},
        {{half_tile, end_head_inner_edge}, true},
        {{end_head_inner_edge, head_center_distance_cm + half_tile}, false},
    }};
}

} // namespace ttd3d::presentation
