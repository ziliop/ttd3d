#pragma once

#include "presentation_3d/PresentationTypes.hpp"

#include <cstdint>

namespace ttd3d::presentation {

/**
 * Authoritative OpenTTD TrackBits for straight rail station tiles.
 *
 * Source:
 * - third_party/openttd/src/track_type.h: TRACK_BIT_X (0x01), TRACK_BIT_Y (0x02)
 * - src/presentation_3d/NativeRailPath.hpp: kNativeRailPaths[0] (X), kNativeRailPaths[1] (Y)
 */
inline constexpr uint8_t kNativeRailStationTrackBitX = 0x01u;
inline constexpr uint8_t kNativeRailStationTrackBitY = 0x02u;

/**
 * Spatial clearance constants (cm) for local open-track rail station geometry
 * authored with the rail track running along local X at y = 0.
 */
inline constexpr float kNativeRailStationTileHalfSpanCm = 800.0f;
inline constexpr float kNativeRailStationBallastHalfWidthCm = 150.0f;
inline constexpr float kNativeRailStationTrainWidthCm = 109.0f;
inline constexpr float kNativeRailStationTrainHeightCm = 373.7f;
inline constexpr float kNativeRailStationCatenaryHeightCm = 560.0f;

/**
 * Returns true when native rail_track_bits selects a Y-axis rail station tile
 * (TRACK_BIT_Y set without TRACK_BIT_X).
 */
[[nodiscard]] constexpr bool IsNativeRailStationYAxis(uint8_t rail_track_bits) noexcept {
    return (rail_track_bits & kNativeRailStationTrackBitY) != 0u &&
           (rail_track_bits & kNativeRailStationTrackBitX) == 0u;
}

/**
 * Maps native rail station track bits to Unreal Z-yaw degrees matching existing
 * rail waypoints:
 *   X-axis (0x01) ->   0.0f deg (local +X along world +X)
 *   Y-axis (0x02) -> -90.0f deg (local +X along world -Y)
 * Falls back to 0.0f deg for empty or ambiguous bitmasks.
 */
[[nodiscard]] constexpr float NativeRailStationYawDegrees(uint8_t rail_track_bits) noexcept {
    return IsNativeRailStationYAxis(rail_track_bits) ? -90.0f : 0.0f;
}

/**
 * Legacy simulation station placement sits at tile center (zero local offset)
 * because BuildStationMesh now authors side platforms offset from local y = 0,
 * replacing the obsolete +340 cm Y shift while preserving X-axis orientation.
 */
[[nodiscard]] constexpr Vec3f LegacyRailStationCenterOffsetCm() noexcept {
    return {0.0f, 0.0f, 0.0f};
}

[[nodiscard]] constexpr float LegacyRailStationYawDegrees() noexcept {
    return 0.0f;
}

static_assert(!IsNativeRailStationYAxis(kNativeRailStationTrackBitX));
static_assert(IsNativeRailStationYAxis(kNativeRailStationTrackBitY));
static_assert(!IsNativeRailStationYAxis(0u));
static_assert(NativeRailStationYawDegrees(kNativeRailStationTrackBitX) == 0.0f);
static_assert(NativeRailStationYawDegrees(kNativeRailStationTrackBitY) == -90.0f);
static_assert(NativeRailStationYawDegrees(0u) == 0.0f);
static_assert(LegacyRailStationCenterOffsetCm().x == 0.0f);
static_assert(LegacyRailStationCenterOffsetCm().y == 0.0f);
static_assert(LegacyRailStationCenterOffsetCm().z == 0.0f);
static_assert(LegacyRailStationYawDegrees() == 0.0f);

}  // namespace ttd3d::presentation
