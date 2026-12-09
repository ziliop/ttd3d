#pragma once

#include <array>
#include <cstdint>

namespace ttd3d::presentation {

inline constexpr uint8_t kNativeVehicleTypeTrain = 0u;
inline constexpr uint8_t kNativeVehicleTypeRoad = 1u;
inline constexpr uint8_t kNativeVehicleTypeShip = 2u;
inline constexpr uint8_t kNativeVehicleTypeAircraft = 3u;

inline constexpr float kNativeDirectionYawStepDegrees = 45.0f;
inline constexpr float kNativePixelsPerHeightLevel = 8.0f;  // OpenTTD TILE_HEIGHT (src/tile_type.h)
inline constexpr float kNativeVehicleInstanceScale = 0.95f;
inline constexpr float kNativeVehicleDefaultZOffsetCm = 45.0f;

// Midship waterline Z (x = -80..70, hull_lower -> waterline_col strake boundary)
// of ProceduralModels::BuildShipMesh() in local mesh centimeters.
inline constexpr float kShipMeshWaterlineZCm = 58.0f;

struct NativeDirectionDelta {
    int8_t dx = 0;
    int8_t dy = 0;
};

/**
 * Authoritative OpenTTD 16.0-RC2 vehicle position step delta per Direction.
 *
 * Source:
 * - third_party/openttd/src/direction_type.h: Direction::N (0) .. Direction::NW (7)
 * - third_party/openttd/src/vehicle_base.h: Vehicle::GetMovingDirection()
 * - third_party/openttd/src/vehicle.cpp: GetNewVehiclePos() delta_coord table
 */
inline constexpr std::array<NativeDirectionDelta, 8> kNativeDirectionMoveDeltas = {{
    {-1, -1},  // 0: N
    {-1,  0},  // 1: NE
    {-1,  1},  // 2: E
    { 0,  1},  // 3: SE
    { 1,  1},  // 4: S
    { 1,  0},  // 5: SW
    { 1, -1},  // 6: W
    { 0, -1},  // 7: NW
}};

[[nodiscard]] constexpr NativeDirectionDelta NativeDirectionToMoveDelta(uint8_t direction) noexcept {
    return kNativeDirectionMoveDeltas[direction & 7u];
}

/**
 * Maps an OpenTTD Direction (0..7: N..NW) to an Unreal 45-degree yaw step
 * (0..7, where step 0 aligns local +X with Unreal +X and positive yaw rotates
 * +X toward +Y in Unreal's left-handed Z-up coordinate system).
 *
 * Derivation:
 * - OpenTTD GetNewVehiclePos() advances (x_pos, y_pos) by kNativeDirectionMoveDeltas[dir].
 * - TtdGameWorldActor maps native +x -> Unreal +X and native +y -> Unreal +Y directly
 *   for both tile corners and vehicle positions.
 * - Procedural vehicle meshes (BuildLocomotiveMesh, BuildBusMesh, BuildTruckMesh,
 *   BuildShipMesh, BuildAircraftMesh) orient forward along local +X.
 * - Rotating local +X by yaw = step * 45 deg produces (cos(yaw), sin(yaw)), matching
 *   the normalized OpenTTD delta for every direction 0..7:
 *     0 (N)  -> delta (-1, -1) -> 225 deg -> step 5
 *     1 (NE) -> delta (-1,  0) -> 180 deg -> step 4
 *     2 (E)  -> delta (-1, +1) -> 135 deg -> step 3
 *     3 (SE) -> delta ( 0, +1) ->  90 deg -> step 2
 *     4 (S)  -> delta (+1, +1) ->  45 deg -> step 1
 *     5 (SW) -> delta (+1,  0) ->   0 deg -> step 0
 *     6 (W)  -> delta (+1, -1) -> 315 deg -> step 7
 *     7 (NW) -> delta ( 0, -1) -> 270 deg -> step 6
 */
[[nodiscard]] constexpr uint8_t NativeDirectionToUnrealYawStep(uint8_t direction) noexcept {
    constexpr std::array<uint8_t, 8> kYawSteps = {5u, 4u, 3u, 2u, 1u, 0u, 7u, 6u};
    return kYawSteps[direction & 7u];
}

static_assert(NativeDirectionToUnrealYawStep(0u) == 5u);  // N:  delta (-1, -1) -> 225 deg
static_assert(NativeDirectionToUnrealYawStep(1u) == 4u);  // NE: delta (-1,  0) -> 180 deg
static_assert(NativeDirectionToUnrealYawStep(2u) == 3u);  // E:  delta (-1, +1) -> 135 deg
static_assert(NativeDirectionToUnrealYawStep(3u) == 2u);  // SE: delta ( 0, +1) ->  90 deg
static_assert(NativeDirectionToUnrealYawStep(4u) == 1u);  // S:  delta (+1, +1) ->  45 deg
static_assert(NativeDirectionToUnrealYawStep(5u) == 0u);  // SW: delta (+1,  0) ->   0 deg
static_assert(NativeDirectionToUnrealYawStep(6u) == 7u);  // W:  delta (+1, -1) -> 315 deg
static_assert(NativeDirectionToUnrealYawStep(7u) == 6u);  // NW: delta ( 0, -1) -> 270 deg

[[nodiscard]] constexpr float NativeDirectionToUnrealYawDegrees(uint8_t direction) noexcept {
    return static_cast<float>(NativeDirectionToUnrealYawStep(direction)) * kNativeDirectionYawStepDegrees;
}

/**
 * Converts authoritative OpenTTD vehicle z_pos (8 native pixels per tile height level,
 * matching GetSlopePixelZ / ShipMoveUpDownOnLock) into Unreal world Z centimeters,
 * aligned with native terrain and water mesh corner heights.
 */
[[nodiscard]] constexpr float NativeVehicleSurfaceZCm(
    int32_t native_z_pixels,
    float height_step_cm) noexcept {
    return static_cast<float>(native_z_pixels) * (height_step_cm / kNativePixelsPerHeightLevel);
}

/**
 * Computes the world-space Z offset applied to a ship instance so that its scaled
 * local waterline lands on the authoritative native water surface height:
 *   world_z + local_waterline_z_cm * instance_scale == native_water_surface_z
 */
[[nodiscard]] constexpr float ShipWaterlineWorldZOffsetCm(
    float instance_scale = kNativeVehicleInstanceScale,
    float local_waterline_z_cm = kShipMeshWaterlineZCm) noexcept {
    return -local_waterline_z_cm * instance_scale;
}

/**
 * Returns the vertical placement offset relative to NativeVehicleSurfaceZCm for a
 * native OpenTTD vehicle type. Ships align their local waterline with the water
 * surface; trains, road vehicles, and aircraft preserve the +45 cm vertical offset.
 */
[[nodiscard]] constexpr float NativeVehicleVerticalOffsetCm(
    uint8_t vehicle_type,
    float instance_scale = kNativeVehicleInstanceScale,
    float ship_local_waterline_z_cm = kShipMeshWaterlineZCm) noexcept {
    if (vehicle_type == kNativeVehicleTypeShip) {
        return ShipWaterlineWorldZOffsetCm(instance_scale, ship_local_waterline_z_cm);
    }
    return kNativeVehicleDefaultZOffsetCm;
}

/**
 * Computes the Unreal world Z coordinate for an authoritative native OpenTTD vehicle.
 * Ship vertical placement stays driven by native Vehicle.z across sea level, canals,
 * rivers, locks, and aqueducts, shifted so the scaled hull waterline meets the water
 * surface rather than floating above it.
 */
[[nodiscard]] constexpr float NativeVehicleWorldZCm(
    uint8_t vehicle_type,
    int32_t native_z_pixels,
    float height_step_cm,
    float instance_scale = kNativeVehicleInstanceScale,
    float ship_local_waterline_z_cm = kShipMeshWaterlineZCm) noexcept {
    return NativeVehicleSurfaceZCm(native_z_pixels, height_step_cm) +
           NativeVehicleVerticalOffsetCm(vehicle_type, instance_scale, ship_local_waterline_z_cm);
}

}  // namespace ttd3d::presentation
