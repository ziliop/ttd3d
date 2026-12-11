#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeRailStationPresentation.hpp"
#include "presentation_3d/ProceduralModels.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

using Catch::Approx;
using namespace ttd3d::presentation;

namespace {

struct MeshBounds {
    float min_x = std::numeric_limits<float>::infinity();
    float max_x = -std::numeric_limits<float>::infinity();
    float min_y = std::numeric_limits<float>::infinity();
    float max_y = -std::numeric_limits<float>::infinity();
    float min_z = std::numeric_limits<float>::infinity();
    float max_z = -std::numeric_limits<float>::infinity();
};

MeshBounds ComputeBounds(const MeshData& mesh) {
    MeshBounds b;
    for (const Vec3f& p : mesh.positions) {
        b.min_x = std::min(b.min_x, p.x);
        b.max_x = std::max(b.max_x, p.x);
        b.min_y = std::min(b.min_y, p.y);
        b.max_y = std::max(b.max_y, p.y);
        b.min_z = std::min(b.min_z, p.z);
        b.max_z = std::max(b.max_z, p.z);
    }
    return b;
}

Vec3f RotateYawDeg(const Vec3f& p, float yaw_deg) {
    const float rad = yaw_deg * (kPi / 180.0f);
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    return {c * p.x - s * p.y, s * p.x + c * p.y, p.z};
}

}  // namespace

TEST_CASE("Native rail station yaw and legacy offset rules", "[presentation_3d][station]") {
    CHECK_FALSE(IsNativeRailStationYAxis(kNativeRailStationTrackBitX));
    CHECK(IsNativeRailStationYAxis(kNativeRailStationTrackBitY));
    CHECK_FALSE(IsNativeRailStationYAxis(0u));
    CHECK_FALSE(IsNativeRailStationYAxis(static_cast<uint8_t>(kNativeRailStationTrackBitX | kNativeRailStationTrackBitY)));

    // Native X-track (0x01) maps to yaw 0; Y-track (0x02) maps to yaw -90 matching waypoints.
    CHECK(NativeRailStationYawDegrees(kNativeRailStationTrackBitX) == Approx(0.0f));
    CHECK(NativeRailStationYawDegrees(kNativeRailStationTrackBitY) == Approx(-90.0f));
    CHECK(NativeRailStationYawDegrees(0u) == Approx(0.0f));

    // Legacy station placement is tile-centered (obsolete +340 cm Y offset removed)
    // and preserves its X-axis yaw of 0 degrees.
    const Vec3f legacy_offset = LegacyRailStationCenterOffsetCm();
    CHECK(legacy_offset.x == Approx(0.0f));
    CHECK(legacy_offset.y == Approx(0.0f));
    CHECK(legacy_offset.z == Approx(0.0f));
    CHECK(LegacyRailStationYawDegrees() == Approx(0.0f));
}

TEST_CASE("BuildStationMesh provides open-track platforms with valid ground split and clearances", "[presentation_3d][station]") {
    const MeshData combined = ProceduralModels::BuildStationMesh();
    MeshData ground;
    const MeshData above = ProceduralModels::BuildStationMesh(&ground);

    REQUIRE(combined.IsValid());
    REQUIRE(ground.IsValid());
    REQUIRE(above.IsValid());
    REQUIRE_FALSE(ground.positions.empty());
    REQUIRE_FALSE(above.positions.empty());

    // Split-ground transparency contract: combined == ground + above.
    CHECK(ground.indices.size() + above.indices.size() == combined.indices.size());
    CHECK(ground.positions.size() + above.positions.size() == combined.positions.size());

    auto check_mesh_quality = [](const MeshData& mesh) {
        REQUIRE(mesh.colors.size() == mesh.positions.size());
        for (size_t i = 0; i < mesh.positions.size(); ++i) {
            CHECK(mesh.normals[i].Length() == Approx(1.0f).margin(1e-3f));
            CHECK(mesh.colors[i].x >= 0.0f);
            CHECK(mesh.colors[i].x <= 1.0f);
            CHECK(mesh.colors[i].y >= 0.0f);
            CHECK(mesh.colors[i].y <= 1.0f);
            CHECK(mesh.colors[i].z >= 0.0f);
            CHECK(mesh.colors[i].z <= 1.0f);
        }
    };
    check_mesh_quality(ground);
    check_mesh_quality(above);

    const MeshBounds gb = ComputeBounds(ground);
    const MeshBounds ab = ComputeBounds(above);

    // Strictly within +-800 cm tile footprint.
    CHECK(gb.min_x >= -kNativeRailStationTileHalfSpanCm);
    CHECK(gb.max_x <= kNativeRailStationTileHalfSpanCm);
    CHECK(gb.min_y >= -kNativeRailStationTileHalfSpanCm);
    CHECK(gb.max_y <= kNativeRailStationTileHalfSpanCm);
    CHECK(ab.min_x >= -kNativeRailStationTileHalfSpanCm);
    CHECK(ab.max_x <= kNativeRailStationTileHalfSpanCm);
    CHECK(ab.min_y >= -kNativeRailStationTileHalfSpanCm);
    CHECK(ab.max_y <= kNativeRailStationTileHalfSpanCm);

    // Ground platform sits directly on z = 0; above-ground supports rest on the
    // platform deck (no floating gap) and stay below the 560 cm overhead catenary.
    CHECK(gb.min_z == Approx(0.0f).margin(1e-3f));
    CHECK(gb.max_z >= 80.0f);
    CHECK(ab.min_z >= 0.0f);
    CHECK(ab.min_z <= gb.max_z);
    CHECK(ab.max_z >= 350.0f);
    CHECK(ab.max_z < kNativeRailStationCatenaryHeightCm);

    // Neither ground nor above-ground geometry enters or bridges across the
    // central ballast/train corridor (|y| <= 150 cm, train width 109 cm).
    auto check_corridor_clear = [](const MeshData& mesh) {
        bool has_neg_side = false;
        bool has_pos_side = false;
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            const Vec3f& a = mesh.positions[mesh.indices[i]];
            const Vec3f& b = mesh.positions[mesh.indices[i + 1]];
            const Vec3f& c = mesh.positions[mesh.indices[i + 2]];
            const bool all_pos = (a.y > kNativeRailStationBallastHalfWidthCm) &&
                                 (b.y > kNativeRailStationBallastHalfWidthCm) &&
                                 (c.y > kNativeRailStationBallastHalfWidthCm);
            const bool all_neg = (a.y < -kNativeRailStationBallastHalfWidthCm) &&
                                 (b.y < -kNativeRailStationBallastHalfWidthCm) &&
                                 (c.y < -kNativeRailStationBallastHalfWidthCm);
            REQUIRE((all_pos || all_neg));
            has_pos_side = has_pos_side || all_pos;
            has_neg_side = has_neg_side || all_neg;
        }
        CHECK(has_pos_side);
        CHECK(has_neg_side);
    };
    check_corridor_clear(ground);
    check_corridor_clear(above);

    // Under Y-axis native placement (yaw -90 deg), both ground and above-ground
    // sections keep the Y-axis track corridor (|x| <= 150 cm) completely clear
    // and stay within the +-800 cm tile.
    const float y_axis_yaw = NativeRailStationYawDegrees(kNativeRailStationTrackBitY);
    const MeshData* const parts[2] = {&ground, &above};
    for (const MeshData* part : parts) {
        for (const Vec3f& p : part->positions) {
            const Vec3f rotated = RotateYawDeg(p, y_axis_yaw);
            CHECK(std::abs(rotated.x) > kNativeRailStationBallastHalfWidthCm);
            CHECK(std::abs(rotated.x) <= kNativeRailStationTileHalfSpanCm);
            CHECK(std::abs(rotated.y) <= kNativeRailStationTileHalfSpanCm);
        }
    }
}
