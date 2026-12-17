#pragma once

#include "presentation_3d/NativeDiagDirection.hpp"

#include <cstdint>

namespace ttd3d::presentation {

inline constexpr uint8_t kNativeStationTypeTruck = 2u;
inline constexpr uint8_t kNativeStationTypeBus = 3u;

// Protocol 170 TileRecord::reserved encoding for native bus/truck road-stop station tiles.
// Must match Ttd3dBridge::ROAD_STOP_DIRECTION_MASK / ROAD_STOP_DRIVE_THROUGH.
inline constexpr uint8_t kNativeRoadStopDirectionMask = 0x03u;
inline constexpr uint8_t kNativeRoadStopDriveThroughBit = 0x04u;

enum class NativeRoadStopArchetype : uint8_t {
    None = 0,
    BusBay = 1,
    BusDriveThrough = 2,
    TruckBay = 3,
    TruckDriveThrough = 4,
};

struct NativeRoadStopPlacement {
    NativeRoadStopArchetype archetype = NativeRoadStopArchetype::None;
    uint8_t diag_direction = 0u;
    bool is_drive_through = false;
    float yaw_degrees = 0.0f;
};

/**
 * Resolves a native OpenTTD station tile's road-stop archetype and Unreal Z-yaw from
 * protocol 170 TileRecord::station_type and TileRecord::reserved metadata.
 *
 * Bay stops encode GetBayRoadStopDir(tile) in bits 0..1 with bit 2 clear.
 * Drive-through stops set bit 2 and encode SW (2, yaw 0 deg) for Axis::X or
 * SE (1, yaw 90 deg) for Axis::Y so local X aligns with the through-road axis.
 */
[[nodiscard]] constexpr NativeRoadStopPlacement ResolveNativeRoadStopPlacement(
    uint8_t station_type,
    uint8_t reserved) noexcept {
    const uint8_t dir = static_cast<uint8_t>(reserved & kNativeRoadStopDirectionMask);
    const bool drive_through = (reserved & kNativeRoadStopDriveThroughBit) != 0u;
    const float yaw = NativeDiagDirectionToUnrealYawDegrees(dir);
    if (station_type == kNativeStationTypeBus) {
        return {
            drive_through ? NativeRoadStopArchetype::BusDriveThrough : NativeRoadStopArchetype::BusBay,
            dir,
            drive_through,
            yaw,
        };
    }
    if (station_type == kNativeStationTypeTruck) {
        return {
            drive_through ? NativeRoadStopArchetype::TruckDriveThrough : NativeRoadStopArchetype::TruckBay,
            dir,
            drive_through,
            yaw,
        };
    }
    return {};
}

static_assert(ResolveNativeRoadStopPlacement(kNativeStationTypeBus, kNativeDiagDirSW).archetype ==
              NativeRoadStopArchetype::BusBay);
static_assert(ResolveNativeRoadStopPlacement(kNativeStationTypeBus, kNativeDiagDirSW).yaw_degrees == 0.0f);
static_assert(ResolveNativeRoadStopPlacement(
                  kNativeStationTypeBus,
                  static_cast<uint8_t>(kNativeDiagDirSW | kNativeRoadStopDriveThroughBit))
                  .archetype == NativeRoadStopArchetype::BusDriveThrough);
static_assert(ResolveNativeRoadStopPlacement(
                  kNativeStationTypeTruck,
                  static_cast<uint8_t>(kNativeDiagDirSE | kNativeRoadStopDriveThroughBit))
                  .archetype == NativeRoadStopArchetype::TruckDriveThrough);
static_assert(ResolveNativeRoadStopPlacement(
                  kNativeStationTypeTruck,
                  static_cast<uint8_t>(kNativeDiagDirSE | kNativeRoadStopDriveThroughBit))
                  .yaw_degrees == 90.0f);

}  // namespace ttd3d::presentation
