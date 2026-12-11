#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/FacilityModels.hpp"
#include "presentation_3d/NativeDiagDirection.hpp"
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

namespace {

/// Applies Unreal Z-yaw (FRotator(0, yaw_deg, 0)) to a local XY vector.
Vec2f RotateUnrealYawXY(const Vec2f& v, float yaw_deg) noexcept {
    const float rad = yaw_deg * (kPi / 180.0f);
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}

Vec2f TileCenterWorldXY(int32_t tile_x, int32_t tile_y, float tile_size_cm) noexcept {
    return {
        (static_cast<float>(tile_x) + 0.5f) * tile_size_cm,
        (static_cast<float>(tile_y) + 0.5f) * tile_size_cm,
    };
}

float Dot2(const Vec2f& a, const Vec2f& b) noexcept {
    return a.x * b.x + a.y * b.y;
}

float Cross2(const Vec2f& a, const Vec2f& b) noexcept {
    return a.x * b.y - a.y * b.x;
}

float Dist2(const Vec2f& a, const Vec2f& b) noexcept {
    return std::hypot(a.x - b.x, a.y - b.y);
}

struct DepotApertureSummary {
    Vec2f entrance_center{};
    Vec2f rear_wall_center{};
    size_t entrance_vertex_count = 0u;
    size_t rear_wall_vertex_count = 0u;
};

struct Bounds2D {
    float min_x = std::numeric_limits<float>::infinity();
    float max_x = -std::numeric_limits<float>::infinity();
    float min_y = std::numeric_limits<float>::infinity();
    float max_y = -std::numeric_limits<float>::infinity();

    void Expand(float x, float y) noexcept {
        min_x = std::min(min_x, x);
        max_x = std::max(max_x, x);
        min_y = std::min(min_y, y);
        max_y = std::max(max_y, y);
    }

    [[nodiscard]] Vec2f Center() const noexcept {
        return {0.5f * (min_x + max_x), 0.5f * (min_y + max_y)};
    }
};

DepotApertureSummary InspectRailDepotAperture(const MeshData& mesh) {
    DepotApertureSummary out{};
    Bounds2D entrance_bounds{};
    Bounds2D rear_bounds{};
    for (size_t i = 0; i < mesh.positions.size(); ++i) {
        const Vec3f& p = mesh.positions[i];
        // BuildDepotMesh() frames the open +X locomotive portal with steel jambs and header lintel (x > 400).
        if (p.x > 400.0f && std::abs(p.y) <= 210.0f && p.z <= 440.0f) {
            entrance_bounds.Expand(p.x, p.y);
            ++out.entrance_vertex_count;
        }
        // Rear brick wall closes the -X end (x < -360) across the central bay.
        if (p.x < -360.0f && std::abs(p.y) <= 225.0f && p.z <= 425.0f) {
            rear_bounds.Expand(p.x, p.y);
            ++out.rear_wall_vertex_count;
        }
    }
    if (out.entrance_vertex_count > 0u) {
        out.entrance_center = entrance_bounds.Center();
    }
    if (out.rear_wall_vertex_count > 0u) {
        out.rear_wall_center = rear_bounds.Center();
    }
    return out;
}

DepotApertureSummary InspectRoadDepotAperture(const MeshData& structure, const MeshData& ground) {
    DepotApertureSummary out{};
    Bounds2D entrance_bounds{};
    Bounds2D rear_bounds{};
    // Driveway apron in ground extends along +X well past the building facade (x > 400).
    for (const Vec3f& p : ground.positions) {
        if (p.x > 400.0f) {
            entrance_bounds.Expand(p.x, p.y);
            ++out.entrance_vertex_count;
        }
    }
    // Rear masonry wall closes the -X end (x < -250) across the central bay.
    for (const Vec3f& p : structure.positions) {
        if (p.x < -250.0f && std::abs(p.y) <= 170.0f && p.z >= 20.0f && p.z <= 265.0f) {
            rear_bounds.Expand(p.x, p.y);
            ++out.rear_wall_vertex_count;
        }
    }
    if (out.entrance_vertex_count > 0u) {
        out.entrance_center = entrance_bounds.Center();
    }
    if (out.rear_wall_vertex_count > 0u) {
        out.rear_wall_center = rear_bounds.Center();
    }
    return out;
}

size_t CountTrianglesInBox(
    const MeshData& mesh,
    const Vec3f& box_min,
    const Vec3f& box_max) noexcept {
    size_t hits = 0u;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const Vec3f& a = mesh.positions[mesh.indices[i]];
        const Vec3f& b = mesh.positions[mesh.indices[i + 1]];
        const Vec3f& c = mesh.positions[mesh.indices[i + 2]];
        const float tri_min_x = std::min({a.x, b.x, c.x});
        const float tri_max_x = std::max({a.x, b.x, c.x});
        const float tri_min_y = std::min({a.y, b.y, c.y});
        const float tri_max_y = std::max({a.y, b.y, c.y});
        const float tri_min_z = std::min({a.z, b.z, c.z});
        const float tri_max_z = std::max({a.z, b.z, c.z});
        const bool overlaps =
            tri_max_x > box_min.x && tri_min_x < box_max.x &&
            tri_max_y > box_min.y && tri_min_y < box_max.y &&
            tri_max_z > box_min.z && tri_min_z < box_max.z;
        if (overlaps) {
            ++hits;
        }
    }
    return hits;
}

}  // namespace

TEST_CASE("Procedural rail and road depot models open along local +X without mirroring", "[presentation_3d][native_depot][geometry]") {
    const MeshData rail_depot = ProceduralModels::BuildDepotMesh();
    REQUIRE(rail_depot.IsValid());
    REQUIRE(rail_depot.colors.size() == rail_depot.positions.size());

    const DepotApertureSummary rail = InspectRailDepotAperture(rail_depot);
    REQUIRE(rail.entrance_vertex_count > 0u);
    REQUIRE(rail.rear_wall_vertex_count > 0u);
    CHECK(rail.entrance_center.x > 400.0f);
    CHECK(rail.rear_wall_center.x < -380.0f);
    CHECK(rail.entrance_center.y == Approx(0.0f).margin(1e-3f));
    CHECK(rail.rear_wall_center.y == Approx(0.0f).margin(1e-3f));

    // Verify rail depot has a real open +X locomotive aperture and a closed -X rear wall.
    const size_t rail_front_aperture_obstructions = CountTrianglesInBox(
        rail_depot, {350.0f, -150.0f, 0.0f}, {800.0f, 150.0f, 380.0f});
    const size_t rail_rear_wall_triangles = CountTrianglesInBox(
        rail_depot, {-440.0f, -150.0f, 20.0f}, {-370.0f, 150.0f, 380.0f});
    CHECK(rail_front_aperture_obstructions == 0u);
    CHECK(rail_rear_wall_triangles > 0u);

    MeshData road_depot_ground;
    const MeshData road_depot = ProceduralModels::BuildRoadDepotMesh(&road_depot_ground);
    REQUIRE(road_depot.IsValid());
    REQUIRE(road_depot_ground.IsValid());

    const DepotApertureSummary road = InspectRoadDepotAperture(road_depot, road_depot_ground);
    REQUIRE(road.entrance_vertex_count > 0u);
    REQUIRE(road.rear_wall_vertex_count > 0u);
    CHECK(road.entrance_center.x > 500.0f);
    CHECK(road.rear_wall_center.x < -250.0f);
    CHECK(road.entrance_center.y == Approx(0.0f).margin(1e-3f));
    CHECK(road.rear_wall_center.y == Approx(0.0f).margin(1e-3f));

    // Verify road depot has a real open +X garage aperture and a closed -X rear wall.
    const size_t front_aperture_obstructions = CountTrianglesInBox(
        road_depot, {260.0f, -130.0f, 25.0f}, {420.0f, 130.0f, 232.0f});
    const size_t rear_wall_triangles = CountTrianglesInBox(
        road_depot, {-320.0f, -130.0f, 25.0f}, {-255.0f, 130.0f, 232.0f});
    CHECK(front_aperture_obstructions == 0u);
    CHECK(rear_wall_triangles > 0u);

    // Driveway apron extends toward +X tile boundary rather than -X.
    float ground_min_x = std::numeric_limits<float>::infinity();
    float ground_max_x = -std::numeric_limits<float>::infinity();
    for (const Vec3f& p : road_depot_ground.positions) {
        ground_min_x = std::min(ground_min_x, p.x);
        ground_max_x = std::max(ground_max_x, p.x);
    }
    CHECK(ground_max_x > 750.0f);
    CHECK(ground_min_x > -400.0f);
}

TEST_CASE("Native depot DiagDirection yaw aligns local +X apertures with neighboring entrance tile and vehicle approach", "[presentation_3d][native_depot][orientation]") {
    constexpr float tile_size_cm = 1600.0f;
    constexpr int32_t depot_tile_x = 10;
    constexpr int32_t depot_tile_y = 20;
    const Vec2f depot_center = TileCenterWorldXY(depot_tile_x, depot_tile_y, tile_size_cm);

    const MeshData rail_depot = ProceduralModels::BuildDepotMesh();
    const DepotApertureSummary rail = InspectRailDepotAperture(rail_depot);
    REQUIRE(rail.entrance_vertex_count > 0u);
    REQUIRE(rail.rear_wall_vertex_count > 0u);

    MeshData road_depot_ground;
    const MeshData road_depot = ProceduralModels::BuildRoadDepotMesh(&road_depot_ground);
    const DepotApertureSummary road = InspectRoadDepotAperture(road_depot, road_depot_ground);
    REQUIRE(road.entrance_vertex_count > 0u);
    REQUIRE(road.rear_wall_vertex_count > 0u);

    // Authoritative OpenTTD _tileoffs_by_diagdir (third_party/openttd/src/map.cpp)
    // and DiagDirToDir (third_party/openttd/src/direction_func.h).
    struct NativeDiagCase {
        uint8_t diag_dir;
        int32_t neighbor_dx;
        int32_t neighbor_dy;
        uint8_t exit_vehicle_dir;      // Direction a vehicle moves when leaving the depot
        uint8_t approach_vehicle_dir;  // Direction a vehicle moves when approaching/entering the depot
    };

    constexpr std::array<NativeDiagCase, 4> cases = {{
        {kNativeDiagDirNE, -1,  0, 1u, 5u},  // NE exit -> (-1, 0), SW vehicle enters from NE neighbor
        {kNativeDiagDirSE,  0,  1, 3u, 7u},  // SE exit -> ( 0,+1), NW vehicle enters from SE neighbor
        {kNativeDiagDirSW,  1,  0, 5u, 1u},  // SW exit -> (+1, 0), NE vehicle enters from SW neighbor
        {kNativeDiagDirNW,  0, -1, 7u, 3u},  // NW exit -> ( 0,-1), SE vehicle enters from NW neighbor
    }};

    for (const NativeDiagCase& tc : cases) {
        REQUIRE(IsValidNativeDiagDirection(tc.diag_dir));

        const NativeDirectionDelta delta = NativeDiagDirectionToTileDelta(tc.diag_dir);
        CHECK(delta.dx == tc.neighbor_dx);
        CHECK(delta.dy == tc.neighbor_dy);

        const int32_t neighbor_x = depot_tile_x + tc.neighbor_dx;
        const int32_t neighbor_y = depot_tile_y + tc.neighbor_dy;
        const Vec2f neighbor_center = TileCenterWorldXY(neighbor_x, neighbor_y, tile_size_cm);
        const Vec2f to_neighbor{
            (neighbor_center.x - depot_center.x) / tile_size_cm,
            (neighbor_center.y - depot_center.y) / tile_size_cm,
        };

        const float depot_yaw_deg = NativeDiagDirectionToUnrealYawDegrees(tc.diag_dir);
        CHECK(depot_yaw_deg == Approx(FacilityModels::DockDirectionToUnrealYawDeg(tc.diag_dir)));

        const Vec2f world_plus_x = RotateUnrealYawXY({1.0f, 0.0f}, depot_yaw_deg);
        const Vec2f world_plus_y = RotateUnrealYawXY({0.0f, 1.0f}, depot_yaw_deg);

        // Transformed local +X must point directly toward the neighboring entrance tile.
        CHECK(world_plus_x.x == Approx(to_neighbor.x).margin(1e-5f));
        CHECK(world_plus_x.y == Approx(to_neighbor.y).margin(1e-5f));
        CHECK(Dot2(world_plus_x, to_neighbor) == Approx(1.0f).margin(1e-5f));
        // Proper 2D rotation in Unreal XY preserves handedness (det == +1, no mirror).
        CHECK(Cross2(world_plus_x, world_plus_y) == Approx(1.0f).margin(1e-5f));

        // Actual rail-depot door and road-depot driveway centers rotate toward the neighbor tile,
        // while their rear walls rotate away from it.
        const auto check_aperture = [&](const DepotApertureSummary& aperture) {
            const Vec2f entrance_offset = RotateUnrealYawXY(aperture.entrance_center, depot_yaw_deg);
            const Vec2f rear_offset = RotateUnrealYawXY(aperture.rear_wall_center, depot_yaw_deg);
            const Vec2f entrance_world{depot_center.x + entrance_offset.x, depot_center.y + entrance_offset.y};
            const Vec2f rear_world{depot_center.x + rear_offset.x, depot_center.y + rear_offset.y};

            CHECK(Dot2(entrance_offset, to_neighbor) > 400.0f);
            CHECK(Dot2(rear_offset, to_neighbor) < -250.0f);
            CHECK(Dist2(entrance_world, neighbor_center) + 700.0f < Dist2(rear_world, neighbor_center));
        };
        check_aperture(rail);
        check_aperture(road);

        // Representative native vehicle leaving the depot aligns with the depot's local +X exit.
        CHECK(NativeDiagDirectionToDirection(tc.diag_dir) == tc.exit_vehicle_dir);
        const float exit_vehicle_yaw = NativeDirectionToUnrealYawDegrees(tc.exit_vehicle_dir);
        const Vec2f exit_vehicle_fwd = RotateUnrealYawXY({1.0f, 0.0f}, exit_vehicle_yaw);
        CHECK(Dot2(exit_vehicle_fwd, world_plus_x) == Approx(1.0f).margin(1e-5f));

        // Representative native vehicle approaching from the neighboring tile aligns head-on into the +X aperture.
        const uint8_t reverse_diag = ReverseNativeDiagDirection(tc.diag_dir);
        CHECK(NativeDiagDirectionToDirection(reverse_diag) == tc.approach_vehicle_dir);
        const float approach_vehicle_yaw = NativeDirectionToUnrealYawDegrees(tc.approach_vehicle_dir);
        const Vec2f approach_vehicle_fwd = RotateUnrealYawXY({1.0f, 0.0f}, approach_vehicle_yaw);
        CHECK(Dot2(approach_vehicle_fwd, world_plus_x) == Approx(-1.0f).margin(1e-5f));

        const Vec2f approached_tile_center{
            neighbor_center.x + approach_vehicle_fwd.x * tile_size_cm,
            neighbor_center.y + approach_vehicle_fwd.y * tile_size_cm,
        };
        CHECK(approached_tile_center.x == Approx(depot_center.x).margin(1e-3f));
        CHECK(approached_tile_center.y == Approx(depot_center.y).margin(1e-3f));
    }
}

TEST_CASE("Invalid native DiagDirection values fall back explicitly and safely", "[presentation_3d][native_depot][validation]") {
    constexpr std::array<uint8_t, 5> invalid_dirs = {4u, 5u, 7u, 128u, kNativeDiagDirInvalid};
    for (uint8_t invalid : invalid_dirs) {
        CHECK_FALSE(IsValidNativeDiagDirection(invalid));
        CHECK(NativeDiagDirectionToDirection(invalid) == kNativeDirectionInvalid);
        CHECK(ReverseNativeDiagDirection(invalid) == kNativeDiagDirInvalid);

        const NativeDirectionDelta delta = NativeDiagDirectionToTileDelta(invalid);
        CHECK(delta.dx == 0);
        CHECK(delta.dy == 0);

        const float yaw_deg = NativeDiagDirectionToUnrealYawDegrees(invalid);
        CHECK(std::isfinite(yaw_deg));
        CHECK(yaw_deg == Approx(0.0f));
    }
}
