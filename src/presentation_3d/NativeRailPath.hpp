#pragma once

#include "presentation_3d/PresentationTypes.hpp"

#include <array>

namespace ttd3d::presentation {

struct NativeRailPath {
    Vec2f start;
    Vec2f control;
    Vec2f end;

    [[nodiscard]] constexpr Vec2f Point(float t) const {
        const float u = 1.0f - t;
        return start * (u * u) + control * (2.0f * u * t) + end * (t * t);
    }

    [[nodiscard]] constexpr Vec2f Tangent(float t) const {
        return (control - start) * (2.0f * (1.0f - t)) + (end - control) * (2.0f * t);
    }
};

// TrackBits in OpenTTD order: X, Y, Upper, Lower, Left, Right.
// Both track and wire rendering sample these same centerlines.
// OpenTTD Upper/Lower/Left/Right are straight 45-degree diagonal chords connecting
// adjacent tile edge midpoints so consecutive diagonal tiles join seamlessly at 45 deg.
inline constexpr std::array<NativeRailPath, 6> kNativeRailPaths{{
    {{0.0f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}},
    {{0.5f, 0.0f}, {0.5f, 0.5f}, {0.5f, 1.0f}},
    {{0.0f, 0.5f}, {0.25f, 0.25f}, {0.5f, 0.0f}},
    {{0.5f, 1.0f}, {0.75f, 0.75f}, {1.0f, 0.5f}},
    {{1.0f, 0.5f}, {0.75f, 0.25f}, {0.5f, 0.0f}},
    {{0.0f, 0.5f}, {0.25f, 0.75f}, {0.5f, 1.0f}},
}};

[[nodiscard]] constexpr float SampleNativeRailPathZ(
    Vec2f local, float north, float east, float south, float west) {
    const float top = north + (west - north) * local.x;
    const float bottom = east + (south - east) * local.x;
    return top + (bottom - top) * local.y;
}

} // namespace ttd3d::presentation
