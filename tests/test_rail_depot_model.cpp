#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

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

struct Bounds3D {
    float min_x = std::numeric_limits<float>::infinity();
    float max_x = -std::numeric_limits<float>::infinity();
    float min_y = std::numeric_limits<float>::infinity();
    float max_y = -std::numeric_limits<float>::infinity();
    float min_z = std::numeric_limits<float>::infinity();
    float max_z = -std::numeric_limits<float>::infinity();

    void Expand(const Vec3f& p) noexcept {
        min_x = std::min(min_x, p.x);
        max_x = std::max(max_x, p.x);
        min_y = std::min(min_y, p.y);
        max_y = std::max(max_y, p.y);
        min_z = std::min(min_z, p.z);
        max_z = std::max(max_z, p.z);
    }

    void Expand(const Bounds3D& other) noexcept {
        min_x = std::min(min_x, other.min_x);
        max_x = std::max(max_x, other.max_x);
        min_y = std::min(min_y, other.min_y);
        max_y = std::max(max_y, other.max_y);
        min_z = std::min(min_z, other.min_z);
        max_z = std::max(max_z, other.max_z);
    }
};

Bounds3D ComputeBounds(const MeshData& mesh) noexcept {
    Bounds3D b{};
    for (const Vec3f& p : mesh.positions) {
        b.Expand(p);
    }
    return b;
}

float Dot3(const Vec3f& a, const Vec3f& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec2f RotateUnrealYawXY(const Vec2f& v, float yaw_deg) noexcept {
    const float rad = yaw_deg * (kPi / 180.0f);
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}

Vec3f RotateUnrealYawXYZ(const Vec3f& v, float yaw_deg) noexcept {
    const Vec2f xy = RotateUnrealYawXY({v.x, v.y}, yaw_deg);
    return {xy.x, xy.y, v.z};
}

/// Conservative AABB overlap test between every mesh triangle and an axis-aligned box.
size_t CountTrianglesOverlappingBox(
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

bool MeshesBitIdentical(const MeshData& a, const MeshData& b) noexcept {
    if (a.positions.size() != b.positions.size() ||
        a.normals.size() != b.normals.size() ||
        a.uvs.size() != b.uvs.size() ||
        a.colors.size() != b.colors.size() ||
        a.indices != b.indices) {
        return false;
    }
    for (size_t i = 0; i < a.positions.size(); ++i) {
        if (a.positions[i].x != b.positions[i].x ||
            a.positions[i].y != b.positions[i].y ||
            a.positions[i].z != b.positions[i].z ||
            a.normals[i].x != b.normals[i].x ||
            a.normals[i].y != b.normals[i].y ||
            a.normals[i].z != b.normals[i].z ||
            a.uvs[i].x != b.uvs[i].x ||
            a.uvs[i].y != b.uvs[i].y ||
            a.colors[i].x != b.colors[i].x ||
            a.colors[i].y != b.colors[i].y ||
            a.colors[i].z != b.colors[i].z) {
            return false;
        }
    }
    return true;
}

struct ScaledTrainEnvelope {
    float max_half_length_x = 0.0f;
    float max_half_width_y = 0.0f;
    float min_z = std::numeric_limits<float>::infinity();
    float max_z = 0.0f;
};

/// Measures the actual worst-case envelope across all procedural locomotives (model 0..4)
/// and wagon cargo variants at the native instance scale and vertical placement offset.
ScaledTrainEnvelope MeasureNativeTrainEnvelope() {
    ScaledTrainEnvelope env{};
    const float scale = kNativeVehicleInstanceScale;
    const WorldScaleConfig cfg{};
    const float sim_z_offset = cfg.ballast_height_cm + cfg.rail_height_cm;
    const float native_z_offset = NativeVehicleVerticalOffsetCm(kNativeVehicleTypeTrain, scale);

    auto accumulate = [&](const MeshData& vehicle) {
        const Bounds3D b = ComputeBounds(vehicle);
        env.max_half_length_x = std::max(env.max_half_length_x, std::max(std::abs(b.min_x), std::abs(b.max_x)) * scale);
        env.max_half_width_y = std::max(env.max_half_width_y, std::max(std::abs(b.min_y), std::abs(b.max_y)) * scale);
        env.min_z = std::min(env.min_z, std::min(sim_z_offset, native_z_offset) + b.min_z * scale);
        env.max_z = std::max(env.max_z, std::max(sim_z_offset, native_z_offset) + b.max_z * scale);
    };

    for (uint8_t model_id = 0u; model_id <= 4u; ++model_id) {
        accumulate(ProceduralModels::BuildLocomotiveMesh(model_id));
    }
    for (uint8_t cargo_slot : {uint8_t{0}, uint8_t{1}, uint8_t{3}, uint8_t{5}, uint8_t{7}, uint8_t{8}}) {
        accumulate(ProceduralModels::BuildWagonMesh(cargo_slot));
    }
    return env;
}

}  // namespace

TEST_CASE("Procedural rail depot mesh is valid, deterministic, UE5-wound, and tile-bounded", "[presentation_3d][rail_depot][geometry]") {
    const MeshData depot = ProceduralModels::BuildDepotMesh();
    const MeshData depot_repeat = ProceduralModels::BuildDepotMesh();

    REQUIRE(depot.IsValid());
    REQUIRE_FALSE(depot.positions.empty());
    REQUIRE_FALSE(depot.indices.empty());
    REQUIRE(depot.colors.size() == depot.positions.size());
    CHECK(MeshesBitIdentical(depot, depot_repeat));

    // Bounded instancing budget without enforcing an arbitrary minimum triangle count.
    const size_t triangle_count = depot.indices.size() / 3u;
    CHECK(triangle_count <= 1500u);

    for (size_t i = 0; i < depot.positions.size(); ++i) {
        const Vec3f& p = depot.positions[i];
        const Vec3f& n = depot.normals[i];
        const Vec2f& uv = depot.uvs[i];
        const Vec3f& c = depot.colors[i];
        REQUIRE(std::isfinite(p.x));
        REQUIRE(std::isfinite(p.y));
        REQUIRE(std::isfinite(p.z));
        REQUIRE(std::isfinite(n.x));
        REQUIRE(std::isfinite(n.y));
        REQUIRE(std::isfinite(n.z));
        REQUIRE(std::isfinite(uv.x));
        REQUIRE(std::isfinite(uv.y));
        REQUIRE(std::isfinite(c.x));
        REQUIRE(std::isfinite(c.y));
        REQUIRE(std::isfinite(c.z));
        CHECK(n.Length() == Approx(1.0f).margin(1e-3f));
        CHECK(c.x >= 0.0f);
        CHECK(c.x <= 1.0f);
        CHECK(c.y >= 0.0f);
        CHECK(c.y <= 1.0f);
        CHECK(c.z >= 0.0f);
        CHECK(c.z <= 1.0f);
    }

    // Verify UE5 left-handed Z-up front-facing winding against vertex normals on every triangle.
    size_t winding_mismatches = 0u;
    for (size_t i = 0; i + 2 < depot.indices.size(); i += 3) {
        const uint32_t i0 = depot.indices[i];
        const uint32_t i1 = depot.indices[i + 1];
        const uint32_t i2 = depot.indices[i + 2];
        const Vec3f& a = depot.positions[i0];
        const Vec3f& b = depot.positions[i1];
        const Vec3f& c = depot.positions[i2];
        const Vec3f geom_n = Vec3f::Cross(c - a, b - a);
        const Vec3f avg_n = (depot.normals[i0] + depot.normals[i1] + depot.normals[i2]).Normalized();
        if (geom_n.LengthSquared() <= 1e-6f || Dot3(geom_n, avg_n) <= 0.0f) {
            ++winding_mismatches;
        }
    }
    CHECK(winding_mismatches == 0u);

    // Stay comfortably within a single 1600x1600 cm native tile and grounded at Z = 0.
    const WorldScaleConfig cfg{};
    const float half_tile = cfg.tile_size_cm * 0.5f;
    const Bounds3D bounds = ComputeBounds(depot);
    CHECK(bounds.min_x > -half_tile + 100.0f);
    CHECK(bounds.max_x <  half_tile - 100.0f);
    CHECK(bounds.min_y > -half_tile + 100.0f);
    CHECK(bounds.max_y <  half_tile - 100.0f);
    CHECK(bounds.min_z == Approx(0.0f).margin(1e-2f));
    CHECK(bounds.max_z > 500.0f);
    CHECK(bounds.max_z < 750.0f);
}

TEST_CASE("Rail depot open aperture clears all scaled locomotives, wagons, and underlying track", "[presentation_3d][rail_depot][clearance]") {
    const MeshData depot = ProceduralModels::BuildDepotMesh();
    const ScaledTrainEnvelope train_env = MeasureNativeTrainEnvelope();

    // Sanity check measured native vehicle envelope (electric pantograph is tallest).
    REQUIRE(train_env.max_half_width_y > 100.0f);
    REQUIRE(train_env.max_z > 350.0f);

    const WorldScaleConfig cfg{};
    const float half_tile = cfg.tile_size_cm * 0.5f;

    // Conservative swept passage envelope: widest vehicle + lateral clearance,
    // ground level (preserving ballast/sleepers/rails) up through tallest vehicle + headroom,
    // extending from interior bay out past the +X tile boundary.
    constexpr float kLateralMarginCm = 30.0f;
    constexpr float kVerticalMarginCm = 12.0f;
    const float clear_half_y = std::max(train_env.max_half_width_y + kLateralMarginCm, 150.0f);
    const float clear_max_z = train_env.max_z + kVerticalMarginCm;
    const float interior_min_x = -train_env.max_half_length_x;

    const size_t passage_obstructions = CountTrianglesOverlappingBox(
        depot,
        {interior_min_x, -clear_half_y, 0.0f},
        {half_tile,       clear_half_y, clear_max_z});
    CHECK(passage_obstructions == 0u);

    // Underlying track surface (ballast, sleepers, rails) must remain unoccluded through the bay.
    const size_t track_bed_obstructions = CountTrianglesOverlappingBox(
        depot,
        {interior_min_x, -150.0f, 0.0f},
        {half_tile,       150.0f, 65.0f});
    CHECK(track_bed_obstructions == 0u);

    // Closed -X rear wall behind the interior bay must block the rear of the shed.
    const Bounds3D depot_bounds = ComputeBounds(depot);
    const size_t rear_wall_tris = CountTrianglesOverlappingBox(
        depot,
        {depot_bounds.min_x, -clear_half_y, 20.0f},
        {interior_min_x - 30.0f, clear_half_y, clear_max_z});
    CHECK(rear_wall_tris > 0u);
}

TEST_CASE("Rail depot displays locomotive workshop architecture and framing around the open portal", "[presentation_3d][rail_depot][details]") {
    const MeshData depot = ProceduralModels::BuildDepotMesh();
    const ScaledTrainEnvelope train_env = MeasureNativeTrainEnvelope();
    const Bounds3D bounds = ComputeBounds(depot);

    // Visible portal framing at +X: flanking jambs/piers on both -Y and +Y sides and header lintel above.
    const float portal_min_x = bounds.max_x - 120.0f;
    const float clear_half_y = std::max(train_env.max_half_width_y + 30.0f, 150.0f);
    const float clear_max_z = train_env.max_z + 12.0f;

    CHECK(CountTrianglesOverlappingBox(depot, {portal_min_x, -bounds.max_y, 20.0f}, {bounds.max_x, -clear_half_y, clear_max_z}) > 0u);
    CHECK(CountTrianglesOverlappingBox(depot, {portal_min_x,  clear_half_y, 20.0f}, {bounds.max_x,  bounds.max_y, clear_max_z}) > 0u);
    CHECK(CountTrianglesOverlappingBox(depot, {portal_min_x, -clear_half_y, clear_max_z}, {bounds.max_x, clear_half_y, clear_max_z + 70.0f}) > 0u);

    // Architectural indicators measured semantically across vertices:
    // - pitched roof slopes on both -Y and +Y sides
    // - roof monitor / ventilation structures rising above the main pitched eaves
    // - workshop window glazing on both -Y and +Y side walls
    bool has_neg_y_roof_slope = false;
    bool has_pos_y_roof_slope = false;
    bool has_neg_y_glazing = false;
    bool has_pos_y_glazing = false;
    bool has_roof_clerestory_glazing = false;
    bool has_exterior_yard_detail = false;

    for (size_t i = 0; i < depot.positions.size(); ++i) {
        const Vec3f& p = depot.positions[i];
        const Vec3f& n = depot.normals[i];
        const Vec3f& c = depot.colors[i];

        if (p.z > clear_max_z && n.z > 0.25f) {
            if (n.y < -0.25f) has_neg_y_roof_slope = true;
            if (n.y >  0.25f) has_pos_y_roof_slope = true;
        }
        const bool is_glazing = (c.z > c.x + 0.15f) && (c.z > 0.55f);
        if (is_glazing) {
            if (p.z > 100.0f && p.z < clear_max_z) {
                if (p.y < -200.0f) has_neg_y_glazing = true;
                if (p.y >  200.0f) has_pos_y_glazing = true;
            }
            if (p.z > clear_max_z + 100.0f && std::abs(p.y) < 120.0f) {
                has_roof_clerestory_glazing = true;
            }
        }
        if (p.z > 10.0f && p.z < 160.0f && p.y < -275.0f) {
            has_exterior_yard_detail = true;
        }
    }

    CHECK(has_neg_y_roof_slope);
    CHECK(has_pos_y_roof_slope);
    CHECK(has_neg_y_glazing);
    CHECK(has_pos_y_glazing);
    CHECK(has_roof_clerestory_glazing);
    CHECK(has_exterior_yard_detail);
}

TEST_CASE("Rail depot open aperture aligns with all four native DiagDirections", "[presentation_3d][rail_depot][orientation]") {
    const MeshData depot = ProceduralModels::BuildDepotMesh();
    const ScaledTrainEnvelope train_env = MeasureNativeTrainEnvelope();
    const float clear_half_y = std::max(train_env.max_half_width_y + 30.0f, 150.0f);
    const float clear_max_z = train_env.max_z + 12.0f;

    constexpr std::array<uint8_t, 4> dirs = {
        kNativeDiagDirNE, kNativeDiagDirSE, kNativeDiagDirSW, kNativeDiagDirNW,
    };

    for (uint8_t dir : dirs) {
        const float yaw_deg = NativeDiagDirectionToUnrealYawDegrees(dir);
        const NativeDirectionDelta delta = NativeDiagDirectionToTileDelta(dir);
        const Vec2f exit_axis{static_cast<float>(delta.dx), static_cast<float>(delta.dy)};

        // Rotate the depot mesh into world-aligned orientation around its tile center.
        MeshData rotated = depot;
        for (Vec3f& p : rotated.positions) {
            p = RotateUnrealYawXYZ(p, yaw_deg);
        }

        // Build an axis-aligned passage box along the neighbor exit axis from tile center out to +800 cm.
        const float min_x = (delta.dx > 0) ? 0.0f : (delta.dx < 0 ? -800.0f : -clear_half_y);
        const float max_x = (delta.dx > 0) ? 800.0f : (delta.dx < 0 ? 0.0f : clear_half_y);
        const float min_y = (delta.dy > 0) ? 0.0f : (delta.dy < 0 ? -800.0f : -clear_half_y);
        const float max_y = (delta.dy > 0) ? 800.0f : (delta.dy < 0 ? 0.0f : clear_half_y);

        CHECK(CountTrianglesOverlappingBox(rotated, {min_x, min_y, 0.0f}, {max_x, max_y, clear_max_z}) == 0u);

        // Rear wall sits on the opposite side of the tile center along -exit_axis.
        const float rmin_x = (delta.dx > 0) ? -500.0f : (delta.dx < 0 ? 350.0f : -clear_half_y);
        const float rmax_x = (delta.dx > 0) ? -350.0f : (delta.dx < 0 ? 500.0f : clear_half_y);
        const float rmin_y = (delta.dy > 0) ? -500.0f : (delta.dy < 0 ? 350.0f : -clear_half_y);
        const float rmax_y = (delta.dy > 0) ? -350.0f : (delta.dy < 0 ? 500.0f : clear_half_y);

        CHECK(CountTrianglesOverlappingBox(rotated, {rmin_x, rmin_y, 20.0f}, {rmax_x, rmax_y, clear_max_z}) > 0u);

        // Exiting train forward vector matches exit_axis.
        const uint8_t exit_dir = NativeDiagDirectionToDirection(dir);
        const Vec2f exit_fwd = RotateUnrealYawXY({1.0f, 0.0f}, NativeDirectionToUnrealYawDegrees(exit_dir));
        CHECK(exit_fwd.x == Approx(exit_axis.x).margin(1e-5f));
        CHECK(exit_fwd.y == Approx(exit_axis.y).margin(1e-5f));
    }
}
