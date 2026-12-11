#pragma once

#include "presentation_3d/NativeVehiclePresentation.hpp"

#include <cstdint>

namespace ttd3d::presentation {

/**
 * Authoritative OpenTTD 16.0-RC2 DiagDirection values.
 *
 * Source:
 * - third_party/openttd/src/direction_type.h: DiagDirection::NE (0) .. DiagDirection::NW (3), Invalid (0xFF)
 * - third_party/openttd/src/map.cpp: _tileoffs_by_diagdir
 * - third_party/openttd/src/direction_func.h: DiagDirToDir(), ReverseDiagDir()
 * - third_party/openttd/src/rail_map.h: GetRailDepotDirection()
 * - third_party/openttd/src/road_map.h: GetRoadDepotDirection()
 */
inline constexpr uint8_t kNativeDiagDirNE = 0u;
inline constexpr uint8_t kNativeDiagDirSE = 1u;
inline constexpr uint8_t kNativeDiagDirSW = 2u;
inline constexpr uint8_t kNativeDiagDirNW = 3u;
inline constexpr uint8_t kNativeDiagDirCount = 4u;
inline constexpr uint8_t kNativeDiagDirInvalid = 0xFFu;
inline constexpr uint8_t kNativeDirectionInvalid = 0xFFu;

[[nodiscard]] constexpr bool IsValidNativeDiagDirection(uint8_t diag_direction) noexcept {
    return diag_direction < kNativeDiagDirCount;
}

/**
 * Converts an OpenTTD DiagDirection (0..3) to the corresponding 8-way OpenTTD Direction
 * matching DiagDirToDir() in third_party/openttd/src/direction_func.h:
 *   NE (0) -> Direction::NE (1)
 *   SE (1) -> Direction::SE (3)
 *   SW (2) -> Direction::SW (5)
 *   NW (3) -> Direction::NW (7)
 * Returns kNativeDirectionInvalid (0xFF) for any out-of-range value.
 */
[[nodiscard]] constexpr uint8_t NativeDiagDirectionToDirection(uint8_t diag_direction) noexcept {
    if (!IsValidNativeDiagDirection(diag_direction)) {
        return kNativeDirectionInvalid;
    }
    return static_cast<uint8_t>(diag_direction * 2u + 1u);
}

/**
 * Returns the opposite OpenTTD DiagDirection matching ReverseDiagDir(),
 * or kNativeDiagDirInvalid (0xFF) for any out-of-range value.
 */
[[nodiscard]] constexpr uint8_t ReverseNativeDiagDirection(uint8_t diag_direction) noexcept {
    if (!IsValidNativeDiagDirection(diag_direction)) {
        return kNativeDiagDirInvalid;
    }
    return static_cast<uint8_t>(diag_direction ^ 2u);
}

/**
 * Returns the neighboring tile offset (dx, dy) for an OpenTTD DiagDirection,
 * matching _tileoffs_by_diagdir in third_party/openttd/src/map.cpp:
 *   NE (0) -> (-1,  0)
 *   SE (1) -> ( 0, +1)
 *   SW (2) -> (+1,  0)
 *   NW (3) -> ( 0, -1)
 * Returns {0, 0} for any out-of-range value.
 */
[[nodiscard]] constexpr NativeDirectionDelta NativeDiagDirectionToTileDelta(uint8_t diag_direction) noexcept {
    if (!IsValidNativeDiagDirection(diag_direction)) {
        return {0, 0};
    }
    return NativeDirectionToMoveDelta(NativeDiagDirectionToDirection(diag_direction));
}

/**
 * Maps an OpenTTD DiagDirection (0..3: NE, SE, SW, NW) to Unreal Z-yaw degrees
 * for a procedural mesh whose front/exit/aperture faces local +X, under TTD3D's
 * direct native tile (x, y) -> Unreal (X, Y) coordinate mapping:
 *   NE (0) -> (-1,  0) -> 180 deg
 *   SE (1) -> ( 0, +1) ->  90 deg
 *   SW (2) -> (+1,  0) ->   0 deg
 *   NW (3) -> ( 0, -1) -> 270 deg
 * Explicitly falls back to 0.0f for any out-of-range value.
 */
[[nodiscard]] constexpr float NativeDiagDirectionToUnrealYawDegrees(uint8_t diag_direction) noexcept {
    if (!IsValidNativeDiagDirection(diag_direction)) {
        return 0.0f;
    }
    return NativeDirectionToUnrealYawDegrees(NativeDiagDirectionToDirection(diag_direction));
}

static_assert(NativeDiagDirectionToDirection(kNativeDiagDirNE) == 1u);
static_assert(NativeDiagDirectionToDirection(kNativeDiagDirSE) == 3u);
static_assert(NativeDiagDirectionToDirection(kNativeDiagDirSW) == 5u);
static_assert(NativeDiagDirectionToDirection(kNativeDiagDirNW) == 7u);
static_assert(NativeDiagDirectionToDirection(kNativeDiagDirInvalid) == kNativeDirectionInvalid);

static_assert(NativeDiagDirectionToUnrealYawDegrees(kNativeDiagDirNE) == 180.0f);
static_assert(NativeDiagDirectionToUnrealYawDegrees(kNativeDiagDirSE) == 90.0f);
static_assert(NativeDiagDirectionToUnrealYawDegrees(kNativeDiagDirSW) == 0.0f);
static_assert(NativeDiagDirectionToUnrealYawDegrees(kNativeDiagDirNW) == 270.0f);
static_assert(NativeDiagDirectionToUnrealYawDegrees(kNativeDiagDirInvalid) == 0.0f);

}  // namespace ttd3d::presentation
