#pragma once

#include "presentation_3d/PresentationTypes.hpp"
#include <algorithm>
#include <cstdint>

namespace ttd3d::presentation {

/**
 * Returns a distinct, finite, in-range [0..1] RGB ground color for all 4 OpenTTD climates:
 *   0 = Temperate (lush green rolling hills, richer uplands)
 *   1 = Sub-Arctic (pine-olive lowlands, crisp blue-tinted snow above snowline)
 *   2 = Sub-Tropical (golden desert sands, vibrant tropical rainforest, arid rock hills)
 *   3 = Toyland (bright lime/mint meadow with playful pastel upland accents)
 */
[[nodiscard]] inline Vec3f NativeClimateGroundColor(
    uint8_t landscape, bool is_snow, bool is_desert, bool is_rainforest, uint8_t height) noexcept
{
    const float h = std::min<float>(static_cast<float>(height) / 15.0f, 1.0f);
    if (is_snow) {
        return {0.86f + 0.08f * h, 0.90f + 0.06f * h, 0.95f + 0.04f * h};
    }
    switch (landscape) {
        case 1: // Sub-Arctic
            return {0.20f + 0.08f * h, 0.36f + 0.06f * h, 0.21f + 0.06f * h};
        case 2: // Sub-Tropical
            if (is_desert) {
                return {0.78f + 0.08f * h, 0.66f + 0.06f * h, 0.40f + 0.05f * h};
            }
            if (is_rainforest) {
                return {0.13f + 0.05f * h, 0.42f + 0.08f * h, 0.15f + 0.05f * h};
            }
            return {0.46f + 0.12f * h, 0.49f + 0.05f * h, 0.26f + 0.06f * h};
        case 3: // Toyland
            return {0.36f + 0.16f * h, 0.72f + 0.10f * h, 0.34f + 0.18f * h};
        case 0: // Temperate
        default:
            return {0.25f + 0.08f * h, 0.49f + 0.07f * h, 0.19f + 0.05f * h};
    }
}

} // namespace ttd3d::presentation
