#pragma once

#include <array>
#include <cmath>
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

/**
 * Converts an authoritative OpenTTD sub-tile coordinate (16 units per tile, 0..15
 * inside a tile with tile center at 7.5) to Unreal world cm. Adding +0.5 centers
 * OpenTTD's road lanes (6 and 9) symmetrically at +/-150 cm around the 800 cm
 * tile centerline inside the +/-250 cm road carriageway.
 */
[[nodiscard]] constexpr float NativeVehicleWorldXYCm(
    int32_t native_subtile_coord,
    float tile_size_cm) noexcept {
    return (static_cast<float>(native_subtile_coord) + 0.5f) * (tile_size_cm / 16.0f);
}

struct SmoothVehiclePose {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float yaw_deg = 0.0f;
    float pitch_deg = 0.0f;
    float roll_deg = 0.0f;
};

/**
 * Detects rapid OpenTTD vehicle ID reuse when a different vehicle_type or engine_type
 * occupies the same slot between snapshots.
 */
[[nodiscard]] constexpr bool ShouldResetVehiclePresentation(
    uint8_t prev_vehicle_type, uint16_t prev_engine_type,
    uint8_t cur_vehicle_type, uint16_t cur_engine_type) noexcept {
    return prev_vehicle_type != cur_vehicle_type || prev_engine_type != cur_engine_type;
}

/**
 * Computes smooth aircraft pitch (from climb/descent dz) and bank/roll (from yaw delta),
 * clamped to +-18 deg pitch and +-22 deg roll, with zero NaN and zero ground-taxi pitch/bank.
 * Blends from prev_pitch_deg/prev_roll_deg across snapshot boundaries for continuity.
 */
inline void ComputeAircraftAttitudeDeg(
    float dx, float dy, float dz, float yaw_delta_deg, float alpha,
    float& out_pitch_deg, float& out_roll_deg,
    bool is_airborne = true, float prev_pitch_deg = 0.0f, float prev_roll_deg = 0.0f) noexcept {
    const float t = alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha);
    const float horiz = std::sqrt(dx * dx + dy * dy);
    if (!is_airborne) {
        out_pitch_deg = 0.0f;
        out_roll_deg = 0.0f;
        return;
    }
    float target_pitch = 0.0f;
    float target_roll = 0.0f;
    if (horiz >= 10.0f) {
        constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;
        const float raw_pitch = std::atan2(dz, horiz) * kRadToDeg;
        target_pitch = raw_pitch < -18.0f ? -18.0f : (raw_pitch > 18.0f ? 18.0f : raw_pitch);

        // Smooth bell-shaped bank envelope sin(pi * alpha) so roll eases in/out of turns.
        constexpr float kBankPi = 3.14159265358979323846f;
        const float env = std::sin(kBankPi * t);
        const float raw_roll = yaw_delta_deg * 0.45f * env;
        target_roll = raw_roll < -22.0f ? -22.0f : (raw_roll > 22.0f ? 22.0f : raw_roll);
    }
    out_pitch_deg = prev_pitch_deg + (target_pitch - prev_pitch_deg) * t;
    out_roll_deg = prev_roll_deg * (1.0f - t) + target_roll;
    if (out_pitch_deg < -18.0f) out_pitch_deg = -18.0f;
    if (out_pitch_deg > 18.0f) out_pitch_deg = 18.0f;
    if (out_roll_deg < -22.0f) out_roll_deg = -22.0f;
    if (out_roll_deg > 22.0f) out_roll_deg = 22.0f;
}

[[nodiscard]] inline float ShortestAngleDeltaDeg(float from_deg, float to_deg) noexcept {
    float delta = to_deg - from_deg;
    while (delta > 180.0f) delta -= 360.0f;
    while (delta < -180.0f) delta += 360.0f;
    return delta;
}

/**
 * Evaluates a smooth position and heading between two authoritative native vehicle
 * snapshots. For curved road/rail transitions where the heading changes across a
 * bend, uses a Cubic Hermite curve aligned to the start/target headings so vehicles
 * follow the road curve instead of cutting diagonally across the inside corner.
 */
[[nodiscard]] inline SmoothVehiclePose EvaluateSmoothNativeVehiclePose(
    float start_x, float start_y, float start_z, float start_yaw_deg,
    float target_x, float target_y, float target_z, float target_yaw_deg,
    float alpha,
    bool use_curved_path,
    float max_curve_distance_cm = 6400.0f,
    bool is_aircraft = false,
    bool is_airborne = true,
    float prev_pitch_deg = 0.0f,
    float prev_roll_deg = 0.0f) noexcept {
    const float t = alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha);
    const float dx = target_x - start_x;
    const float dy = target_y - start_y;
    const float dz = target_z - start_z;
    const float dist = std::sqrt(dx * dx + dy * dy);
    const float yaw_delta = ShortestAngleDeltaDeg(start_yaw_deg, target_yaw_deg);
    const float abs_yaw_delta = yaw_delta < 0.0f ? -yaw_delta : yaw_delta;

    SmoothVehiclePose pose{};
    pose.z = start_z + dz * t;
    if (is_aircraft) {
        ComputeAircraftAttitudeDeg(dx, dy, dz, yaw_delta, t, pose.pitch_deg, pose.roll_deg,
            is_airborne, prev_pitch_deg, prev_roll_deg);
    }

    if (!use_curved_path || dist < 10.0f || dist > max_curve_distance_cm || abs_yaw_delta < 5.0f || abs_yaw_delta > 125.0f) {
        pose.x = start_x + dx * t;
        pose.y = start_y + dy * t;
        pose.yaw_deg = start_yaw_deg + yaw_delta * t;
        return pose;
    }

    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;
    const float s_rad = start_yaw_deg * kDegToRad;
    const float e_rad = target_yaw_deg * kDegToRad;
    const float sx = std::cos(s_rad);
    const float sy = std::sin(s_rad);
    const float ex = std::cos(e_rad);
    const float ey = std::sin(e_rad);

    // Guard against U-turns or reversed snapshots where tangents oppose the chord.
    if (dx * (sx + ex) + dy * (sy + ey) <= 0.0f) {
        pose.x = start_x + dx * t;
        pose.y = start_y + dy * t;
        pose.yaw_deg = start_yaw_deg + yaw_delta * t;
        return pose;
    }

    // Exact circular-arc cubic Hermite tangent magnitude: dist / cos^2(theta / 4).
    // For a 90-degree turn this yields (4 - 2*sqrt(2))*dist ~= 1.17157*dist,
    // matching a quarter-circle arc to <0.03% radial error with zero corner-cutting.
    const float cos_quarter = std::cos((abs_yaw_delta * 0.25f) * kDegToRad);
    const float tangent_len = dist / (cos_quarter * cos_quarter);
    const float m0x = sx * tangent_len;
    const float m0y = sy * tangent_len;
    const float m1x = ex * tangent_len;
    const float m1y = ey * tangent_len;

    const float t2 = t * t;
    const float t3 = t2 * t;
    const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
    const float h10 = t3 - 2.0f * t2 + t;
    const float h01 = -2.0f * t3 + 3.0f * t2;
    const float h11 = t3 - t2;

    pose.x = h00 * start_x + h10 * m0x + h01 * target_x + h11 * m1x;
    pose.y = h00 * start_y + h10 * m0y + h01 * target_y + h11 * m1y;

    const float dh00 = 6.0f * t2 - 6.0f * t;
    const float dh10 = 3.0f * t2 - 4.0f * t + 1.0f;
    const float dh01 = -6.0f * t2 + 6.0f * t;
    const float dh11 = 3.0f * t2 - 2.0f * t;
    const float vx = dh00 * start_x + dh10 * m0x + dh01 * target_x + dh11 * m1x;
    const float vy = dh00 * start_y + dh10 * m0y + dh01 * target_y + dh11 * m1y;
    if ((vx * vx + vy * vy) > 1.0f) {
        pose.yaw_deg = std::atan2(vy, vx) * kRadToDeg;
    } else {
        pose.yaw_deg = start_yaw_deg + yaw_delta * t;
    }
    return pose;
}

}  // namespace ttd3d::presentation
