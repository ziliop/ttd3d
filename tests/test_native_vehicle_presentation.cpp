#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeVehiclePresentation.hpp"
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
