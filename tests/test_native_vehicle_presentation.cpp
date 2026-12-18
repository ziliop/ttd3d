#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeVehiclePresentation.hpp"
#include "presentation_3d/ProceduralModels.hpp"
#include "presentation_3d/PresentationTypes.hpp"
#include "presentation_3d/ProceduralModels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

using Catch::Approx;
using namespace ttd3d::presentation;

TEST_CASE("Native vehicle direction yaw steps align local +X with OpenTTD GetNewVehiclePos deltas", "[presentation_3d][native_vehicle][orientation]") {
    // OpenTTD 16.0-RC2 third_party/openttd/src/vehicle.cpp GetNewVehiclePos delta_coord
    // for Direction::N (0) .. Direction::NW (7).
    constexpr std::array<NativeDirectionDelta, 8> expected_deltas = {{
        {-1, -1},  // N  (0)
        {-1,  0},  // NE (1)
        {-1,  1},  // E  (2)
        { 0,  1},  // SE (3)
        { 1,  1},  // S  (4)
        { 1,  0},  // SW (5)
        { 1, -1},  // W  (6)
        { 0, -1},  // NW (7)
    }};
    constexpr std::array<uint8_t, 8> expected_yaw_steps = {5u, 4u, 3u, 2u, 1u, 0u, 7u, 6u};

    for (uint8_t dir = 0u; dir < 8u; ++dir) {
        const NativeDirectionDelta delta = NativeDirectionToMoveDelta(dir);
        CHECK(delta.dx == expected_deltas[dir].dx);
        CHECK(delta.dy == expected_deltas[dir].dy);

        const uint8_t yaw_step = NativeDirectionToUnrealYawStep(dir);
        CHECK(yaw_step == expected_yaw_steps[dir]);

        const float yaw_deg = NativeDirectionToUnrealYawDegrees(dir);
        CHECK(yaw_deg == Approx(static_cast<float>(expected_yaw_steps[dir]) * 45.0f));

        // Rotating Build*Mesh() local +X (1, 0) by Unreal yaw around +Z gives (cos(yaw), sin(yaw)).
        // Under TTD3D's direct native (x, y) -> Unreal (X, Y) mapping, this must match the unit delta.
        const float yaw_rad = yaw_deg * (kPi / 180.0f);
        const float forward_x = std::cos(yaw_rad);
        const float forward_y = std::sin(yaw_rad);
        const float delta_len = std::hypot(static_cast<float>(delta.dx), static_cast<float>(delta.dy));
        REQUIRE(delta_len > 0.0f);
        CHECK(forward_x == Approx(static_cast<float>(delta.dx) / delta_len).margin(1e-5f));
        CHECK(forward_y == Approx(static_cast<float>(delta.dy) / delta_len).margin(1e-5f));
    }

    // Out-of-range direction values wrap cleanly modulo 8.
    for (uint8_t dir = 0u; dir < 8u; ++dir) {
        CHECK(NativeDirectionToUnrealYawStep(static_cast<uint8_t>(dir + 8u)) == expected_yaw_steps[dir]);
        CHECK(NativeDirectionToUnrealYawStep(static_cast<uint8_t>(dir + 16u)) == expected_yaw_steps[dir]);
    }
    CHECK(NativeDirectionToUnrealYawStep(255u) == expected_yaw_steps[7u]);
}

TEST_CASE("Ship waterline reference matches ProceduralModels::BuildShipMesh midship hull boundary", "[presentation_3d][native_vehicle][waterline]") {
    const MeshData ship = ProceduralModels::BuildShipMesh();
    REQUIRE(ship.IsValid());
    REQUIRE(ship.colors.size() == ship.positions.size());

    float lower_hull_min_z = std::numeric_limits<float>::infinity();
    float lower_hull_max_z = -std::numeric_limits<float>::infinity();
    float waterline_band_min_z = std::numeric_limits<float>::infinity();
    float waterline_band_max_z = -std::numeric_limits<float>::infinity();
    size_t lower_hull_count = 0u;
    size_t waterline_band_count = 0u;

    for (size_t i = 0; i < ship.positions.size(); ++i) {
        const Vec3f& p = ship.positions[i];
        const Vec3f& c = ship.colors[i];
        // Midship parallel body spans x = -80..70 in BuildShipMesh().
        if (p.x < -80.5f || p.x > 70.5f || p.z > 80.0f) {
            continue;
        }
        // Lower anti-fouling hull strake (reddish).
        if (c.x > 0.45f && c.y < 0.25f && c.z < 0.25f) {
            lower_hull_min_z = std::min(lower_hull_min_z, p.z);
            lower_hull_max_z = std::max(lower_hull_max_z, p.z);
            ++lower_hull_count;
        }
        // White boot-top waterline strake sitting directly on top of the lower hull.
        if (c.x > 0.85f && c.y > 0.85f && c.z > 0.80f && std::abs(p.y) > 70.0f) {
            waterline_band_min_z = std::min(waterline_band_min_z, p.z);
            waterline_band_max_z = std::max(waterline_band_max_z, p.z);
            ++waterline_band_count;
        }
    }

    REQUIRE(lower_hull_count > 0u);
    REQUIRE(waterline_band_count > 0u);
    CHECK(lower_hull_min_z < kShipMeshWaterlineZCm);
    CHECK(lower_hull_max_z == Approx(kShipMeshWaterlineZCm).margin(1e-3f));
    CHECK(waterline_band_min_z == Approx(kShipMeshWaterlineZCm).margin(1e-3f));
    CHECK(waterline_band_max_z > kShipMeshWaterlineZCm);

    // At sea level with the actor's default scale, the ship keel is submerged and the boot-top rises above Z = 0.
    const float ship_world_z = NativeVehicleWorldZCm(
        kNativeVehicleTypeShip, 0, 200.0f, kNativeVehicleInstanceScale);
    CHECK(ship_world_z + lower_hull_min_z * kNativeVehicleInstanceScale < 0.0f);
    CHECK(ship_world_z + kShipMeshWaterlineZCm * kNativeVehicleInstanceScale == Approx(0.0f).margin(1e-4f));
    CHECK(ship_world_z + waterline_band_max_z * kNativeVehicleInstanceScale > 0.0f);
}

TEST_CASE("Ship vertical placement aligns scaled waterline with authoritative native water height", "[presentation_3d][native_vehicle][waterline]") {
    constexpr float default_height_step_cm = 200.0f;

    SECTION("Sea level, canals/rivers, lock transitions, and aqueduct elevations follow native Vehicle.z") {
        // Sea level (0 px), lock mid-steps (1..7 px), level-1 canal (8 px),
        // level-1.5 lock step (12 px), level-3 aqueduct (24 px).
        const std::array<int32_t, 6> native_z_samples = {0, 3, 8, 12, 16, 24};
        for (float scale : {0.5f, kNativeVehicleInstanceScale, 1.0f, 1.25f}) {
            for (float height_step : {160.0f, default_height_step_cm}) {
                for (int32_t native_z : native_z_samples) {
                    const float water_surface_z = NativeVehicleSurfaceZCm(native_z, height_step);
                    const float ship_world_z = NativeVehicleWorldZCm(
                        kNativeVehicleTypeShip, native_z, height_step, scale);
                    const float scaled_waterline_world_z = ship_world_z + kShipMeshWaterlineZCm * scale;

                    CHECK(ShipWaterlineWorldZOffsetCm(scale) == Approx(-kShipMeshWaterlineZCm * scale).margin(1e-4f));
                    CHECK(scaled_waterline_world_z == Approx(water_surface_z).margin(1e-4f));
                }
            }
        }
    }

    SECTION("Lock elevation increments move ship linearly by one native pixel step") {
        const float pixel_step_cm = default_height_step_cm / kNativePixelsPerHeightLevel;
        for (int32_t z_px = 0; z_px < 16; ++z_px) {
            const float z0 = NativeVehicleWorldZCm(kNativeVehicleTypeShip, z_px, default_height_step_cm);
            const float z1 = NativeVehicleWorldZCm(kNativeVehicleTypeShip, z_px + 1, default_height_step_cm);
            CHECK((z1 - z0) == Approx(pixel_step_cm).margin(1e-4f));
        }
    }

    SECTION("Explicit custom local waterline height scales cleanly") {
        CHECK(ShipWaterlineWorldZOffsetCm(0.95f, 58.0f) == Approx(-55.1f).margin(1e-4f));
        CHECK(ShipWaterlineWorldZOffsetCm(1.0f, 40.0f) == Approx(-40.0f).margin(1e-4f));
        CHECK(NativeVehicleWorldZCm(kNativeVehicleTypeShip, 8, 200.0f, 0.8f, 50.0f) ==
              Approx(200.0f - 40.0f).margin(1e-4f));
    }
}

TEST_CASE("Non-ship native vehicles preserve the +45 cm vertical offset", "[presentation_3d][native_vehicle][waterline]") {
    constexpr float height_step_cm = 200.0f;
    const std::array<uint8_t, 3> non_ship_types = {
        kNativeVehicleTypeTrain,
        kNativeVehicleTypeRoad,
        kNativeVehicleTypeAircraft,
    };

    for (uint8_t vehicle_type : non_ship_types) {
        for (float scale : {0.5f, kNativeVehicleInstanceScale, 1.25f}) {
            CHECK(NativeVehicleVerticalOffsetCm(vehicle_type, scale) == Approx(kNativeVehicleDefaultZOffsetCm));
            for (int32_t native_z : {0, 8, 16, 40}) {
                const float expected_z =
                    static_cast<float>(native_z) * (height_step_cm / 8.0f) + 45.0f;
                CHECK(NativeVehicleWorldZCm(vehicle_type, native_z, height_step_cm, scale) ==
                      Approx(expected_z).margin(1e-4f));
            }
        }
    }
}

TEST_CASE("Road vehicle 90-degree cornering follows outer circular arc without chord cutting",
          "[presentation_3d][native_vehicle_presentation]") {
    using namespace ttd3d::presentation;

    // Quarter-circle turn of radius R = 800 cm: (0, 0) heading 0 deg (+X) -> (800, 800) heading 90 deg (+Y).
    // Arc center is at (0, 800). Exact midpoint on circular arc is (R * sqrt(2)/2, R * (1 - sqrt(2)/2))
    // ~= (565.69, 234.31), whereas a straight chord cuts through (400, 400).
    constexpr float R = 800.0f;
    const auto mid = EvaluateSmoothNativeVehiclePose(
        0.0f, 0.0f, 0.0f, 0.0f,
        R, R, 0.0f, 90.0f,
        0.5f, true);

    // Midpoint stays firmly on the outer arc (x > 550, y < 250), nowhere near chord (400, 400).
    CHECK(mid.x > 550.0f);
    CHECK(mid.y < 250.0f);
    const float radius_at_mid = std::hypot(mid.x - 0.0f, mid.y - R);
    CHECK(radius_at_mid == Approx(R).margin(5.0f));
    CHECK(mid.yaw_deg == Approx(45.0f).margin(0.5f));

    // Yaw rotates monotonically along the curve tangent from 0 deg to 90 deg.
    float prev_yaw = -1.0f;
    for (int i = 0; i <= 10; ++i) {
        const float alpha = static_cast<float>(i) / 10.0f;
        const auto p = EvaluateSmoothNativeVehiclePose(
            0.0f, 0.0f, 0.0f, 0.0f,
            R, R, 0.0f, 90.0f,
            alpha, true);
        CHECK(p.yaw_deg >= prev_yaw - 1e-3f);
        prev_yaw = p.yaw_deg;
    }
    CHECK(prev_yaw == Approx(90.0f).margin(0.5f));
}

TEST_CASE("Train consist curved transition stays continuous with zero snap jumps",
          "[presentation_3d][native_vehicle_presentation]") {
    using namespace ttd3d::presentation;

    // 45-degree rail curve transition: (0, 0) heading 0 deg -> (1000, 414.21) heading 45 deg.
    const auto p0 = EvaluateSmoothNativeVehiclePose(0.0f, 0.0f, 100.0f, 0.0f, 1000.0f, 414.21f, 100.0f, 45.0f, 0.0f, true);
    const auto p1 = EvaluateSmoothNativeVehiclePose(0.0f, 0.0f, 100.0f, 0.0f, 1000.0f, 414.21f, 100.0f, 45.0f, 1.0f, true);
    CHECK(p0.x == Approx(0.0f).margin(1e-3f));
    CHECK(p0.y == Approx(0.0f).margin(1e-3f));
    CHECK(p0.yaw_deg == Approx(0.0f).margin(0.1f));
    CHECK(p1.x == Approx(1000.0f).margin(1e-3f));
    CHECK(p1.y == Approx(414.21f).margin(1e-3f));
    CHECK(p1.yaw_deg == Approx(45.0f).margin(0.1f));

    auto prev = p0;
    for (int i = 1; i <= 20; ++i) {
        const float alpha = static_cast<float>(i) / 20.0f;
        const auto cur = EvaluateSmoothNativeVehiclePose(0.0f, 0.0f, 100.0f, 0.0f, 1000.0f, 414.21f, 100.0f, 45.0f, alpha, true);
        const float step_dist = std::hypot(cur.x - prev.x, cur.y - prev.y);
        CHECK(step_dist > 10.0f);
        CHECK(step_dist < 100.0f);
        CHECK(std::abs(ShortestAngleDeltaDeg(prev.yaw_deg, cur.yaw_deg)) < 5.0f);
        prev = cur;
    }
}

TEST_CASE("P1.13 aircraft climb/descent pitch and turn banking are clamped and NaN-free",
          "[presentation_3d][native_vehicle_presentation][aircraft]") {
    using namespace ttd3d::presentation;

    // Steep climb: dz = +1000 over horiz = 1000 -> atan2 = 45 deg, clamped to +18 deg at alpha=1.
    const auto climb = EvaluateSmoothNativeVehiclePose(
        0.0f, 0.0f, 100.0f, 0.0f,
        1000.0f, 0.0f, 1100.0f, 0.0f,
        1.0f, true, 6400.0f, true, true, 0.0f, 0.0f);
    CHECK(climb.pitch_deg == Approx(18.0f).margin(0.01f));
    CHECK(climb.roll_deg == Approx(0.0f).margin(0.01f));

    // Steep descent: clamped to -18 deg at alpha=1.
    const auto descent = EvaluateSmoothNativeVehiclePose(
        0.0f, 0.0f, 1100.0f, 0.0f,
        1000.0f, 0.0f, 100.0f, 0.0f,
        1.0f, true, 6400.0f, true, true, 0.0f, 0.0f);
    CHECK(descent.pitch_deg == Approx(-18.0f).margin(0.01f));

    // Sharp 90-degree turn at level altitude -> roll peaks at +-22 deg mid-turn, 0 at endpoints.
    const auto turn_start = EvaluateSmoothNativeVehiclePose(0.0f, 0.0f, 500.0f, 0.0f, 800.0f, 800.0f, 500.0f, 90.0f, 0.0f, true, 6400.0f, true, true, 0.0f, 0.0f);
    const auto turn_mid   = EvaluateSmoothNativeVehiclePose(0.0f, 0.0f, 500.0f, 0.0f, 800.0f, 800.0f, 500.0f, 90.0f, 0.5f, true, 6400.0f, true, true, 0.0f, 0.0f);
    const auto turn_end   = EvaluateSmoothNativeVehiclePose(0.0f, 0.0f, 500.0f, 0.0f, 800.0f, 800.0f, 500.0f, 90.0f, 1.0f, true, 6400.0f, true, true, 0.0f, 0.0f);
    CHECK(turn_start.roll_deg == Approx(0.0f).margin(0.01f));
    CHECK(turn_mid.roll_deg == Approx(22.0f).margin(0.01f));
    CHECK(turn_end.roll_deg == Approx(0.0f).margin(0.01f));

    // Ground taxi (is_airborne = false) on a 90-degree turn: zero pitch and zero bank!
    const auto taxi_turn = EvaluateSmoothNativeVehiclePose(0.0f, 0.0f, 0.0f, 0.0f, 800.0f, 800.0f, 0.0f, 90.0f, 0.5f, true, 6400.0f, true, false, 12.0f, 15.0f);
    CHECK(taxi_turn.pitch_deg == 0.0f);
    CHECK(taxi_turn.roll_deg == 0.0f);

    // Climb-to-level continuity: prev_pitch=18 deg smoothly blends toward 0 deg across alpha=0..1.
    const auto level_start = EvaluateSmoothNativeVehiclePose(0.0f, 0.0f, 500.0f, 0.0f, 1000.0f, 0.0f, 500.0f, 0.0f, 0.0f, true, 6400.0f, true, true, 18.0f, 0.0f);
    const auto level_mid   = EvaluateSmoothNativeVehiclePose(0.0f, 0.0f, 500.0f, 0.0f, 1000.0f, 0.0f, 500.0f, 0.0f, 0.5f, true, 6400.0f, true, true, 18.0f, 0.0f);
    const auto level_end   = EvaluateSmoothNativeVehiclePose(0.0f, 0.0f, 500.0f, 0.0f, 1000.0f, 0.0f, 500.0f, 0.0f, 1.0f, true, 6400.0f, true, true, 18.0f, 0.0f);
    CHECK(level_start.pitch_deg == Approx(18.0f).margin(0.01f));
    CHECK(level_mid.pitch_deg == Approx(9.0f).margin(0.01f));
    CHECK(level_end.pitch_deg == Approx(0.0f).margin(0.01f));

    // Rapid vehicle ID reuse guard: resets when vehicle_type or engine_type changes.
    CHECK_FALSE(ShouldResetVehiclePresentation(0, 12, 0, 12));
    CHECK(ShouldResetVehiclePresentation(0, 12, 1, 12));
    CHECK(ShouldResetVehiclePresentation(0, 12, 0, 13));
}

TEST_CASE("P1.11/P1.12 buoy and level-crossing 3D procedural meshes are valid and non-empty",
          "[presentation_3d][buoy][crossing]") {
    using namespace ttd3d::presentation;

    const auto buoy = ProceduralModels::BuildBuoyMesh();
    const auto crossing = ProceduralModels::BuildLevelCrossingMesh();
    CHECK(buoy.IsValid());
    CHECK(crossing.IsValid());
    CHECK(buoy.positions.size() > 40);
    CHECK(crossing.positions.size() > 100);
}
