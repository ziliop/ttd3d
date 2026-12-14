#pragma once

#include <algorithm>
#include <cmath>

namespace ttd3d::presentation {

/**
 * Computes the camera eye Z offset above the spring-arm root for a given arm
 * length and negative pitch angle (degrees, e.g. -38 deg looks downward).
 */
inline double CameraEyeOffsetZ(double arm_length_cm, double pitch_deg) noexcept {
    constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
    const double clamped_arm = std::max(0.0, arm_length_cm);
    const double downward_rad = std::clamp(-pitch_deg, 1.0, 89.0) * kDegToRad;
    return clamped_arm * std::sin(downward_rad);
}

/**
 * Computes a terrain-safe root Z so the camera eye stays at least
 * `min_clearance_cm` above steep hills beneath the eye (especially near
 * MinZoom) without enabling spring-arm collision pop-in.
 */
inline double ComputeTerrainSafeCameraRootZ(
    double current_root_z_cm,
    double terrain_z_under_eye_cm,
    double arm_length_cm,
    double pitch_deg,
    double min_clearance_cm = 260.0) noexcept
{
    const double eye_offset_z = CameraEyeOffsetZ(arm_length_cm, pitch_deg);
    const double min_root_z = terrain_z_under_eye_cm + min_clearance_cm - eye_offset_z;
    return std::max(current_root_z_cm, min_root_z);
}

} // namespace ttd3d::presentation
