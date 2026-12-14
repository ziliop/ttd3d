#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/FacilityModels.hpp"
#include "presentation_3d/ProceduralModels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using Catch::Approx;
using namespace ttd3d::presentation;

namespace {

bool IsFiniteVec2(const Vec2f& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y);
}

bool IsFiniteVec3(const Vec3f& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

float DotVec3(const Vec3f& a, const Vec3f& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/// Applies Unreal Z-yaw (FRotator(0, yaw_deg, 0)) to a local XY vector.
Vec2f RotateUnrealYawXY(const Vec2f& v, float yaw_deg) noexcept {
    const float rad = yaw_deg * (kPi / 180.0f);
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}

/// Applies Unreal FTransform(FRotator(0, yaw_deg, 0), center, scale) in XY.
Vec2f TransformPointXY(const Vec3f& local_p, const Vec3f& center, float yaw_deg, const Vec3f& scale) noexcept {
    const Vec2f scaled{local_p.x * scale.x, local_p.y * scale.y};
    const Vec2f rotated = RotateUnrealYawXY(scaled, yaw_deg);
    return {center.x + rotated.x, center.y + rotated.y};
}

void VerifyMeshIntegrity(const MeshData& mesh) {
    REQUIRE(mesh.IsValid());
    REQUIRE(mesh.positions.size() >= 100u);
    REQUIRE(mesh.indices.size() >= 100u);
    REQUIRE(mesh.colors.size() == mesh.positions.size());

    for (size_t i = 0; i < mesh.positions.size(); ++i) {
        REQUIRE(IsFiniteVec3(mesh.positions[i]));
        REQUIRE(IsFiniteVec3(mesh.normals[i]));
        REQUIRE(IsFiniteVec2(mesh.uvs[i]));
        REQUIRE(IsFiniteVec3(mesh.colors[i]));
        CHECK(mesh.normals[i].Length() == Approx(1.0f).margin(1e-3f));
        CHECK(mesh.colors[i].x >= 0.0f);
        CHECK(mesh.colors[i].x <= 1.0f);
        CHECK(mesh.colors[i].y >= 0.0f);
        CHECK(mesh.colors[i].y <= 1.0f);
        CHECK(mesh.colors[i].z >= 0.0f);
        CHECK(mesh.colors[i].z <= 1.0f);
    }

    // Verify UE5 left-handed front-facing triangle winding against outward normals.
    for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const uint32_t i0 = mesh.indices[t + 0];
        const uint32_t i1 = mesh.indices[t + 1];
        const uint32_t i2 = mesh.indices[t + 2];
        const Vec3f& a = mesh.positions[i0];
        const Vec3f& b = mesh.positions[i1];
        const Vec3f& c = mesh.positions[i2];
        const Vec3f face_cross = Vec3f::Cross(c - a, b - a);
        const Vec3f avg_n = (mesh.normals[i0] + mesh.normals[i1] + mesh.normals[i2]).Normalized();
        CHECK(DotVec3(face_cross, avg_n) >= -1e-2f);
    }
}

void VerifyMeshesBitIdentical(const MeshData& a, const MeshData& b) {
    REQUIRE(a.positions.size() == b.positions.size());
    REQUIRE(a.normals.size() == b.normals.size());
    REQUIRE(a.uvs.size() == b.uvs.size());
    REQUIRE(a.colors.size() == b.colors.size());
    REQUIRE(a.indices == b.indices);

    for (size_t i = 0; i < a.positions.size(); ++i) {
        CHECK(a.positions[i].x == b.positions[i].x);
        CHECK(a.positions[i].y == b.positions[i].y);
        CHECK(a.positions[i].z == b.positions[i].z);
        CHECK(a.normals[i].x == b.normals[i].x);
        CHECK(a.normals[i].y == b.normals[i].y);
        CHECK(a.normals[i].z == b.normals[i].z);
        CHECK(a.uvs[i].x == b.uvs[i].x);
        CHECK(a.uvs[i].y == b.uvs[i].y);
        CHECK(a.colors[i].x == b.colors[i].x);
        CHECK(a.colors[i].y == b.colors[i].y);
        CHECK(a.colors[i].z == b.colors[i].z);
    }
}

/// Checks whether a mesh contains low-elevation dark-asphalt runway geometry
/// spanning horizontally across a significant portion of a given Y sign band.
bool HasAsphaltRunwayBand(const MeshData& mesh, float min_y, float max_y, float min_x_span) {
    float found_min_x = 1e9f;
    float found_max_x = -1e9f;
    bool found = false;
    for (size_t i = 0; i < mesh.positions.size(); ++i) {
        const Vec3f& p = mesh.positions[i];
        const Vec3f& c = mesh.colors[i];
        const bool dark_asphalt = (c.x < 0.24f && c.y < 0.25f && c.z < 0.26f);
        const bool low_surface = (p.z >= 20.0f && p.z <= 80.0f);
        if (dark_asphalt && low_surface && p.y >= min_y && p.y <= max_y) {
            found_min_x = std::min(found_min_x, p.x);
            found_max_x = std::max(found_max_x, p.x);
            found = true;
        }
    }
    return found && (found_max_x - found_min_x) >= min_x_span;
}

/// OpenTTD Airport::GetRotatedTileFromOffset reference formula (station_base.h:422).
TileOffset2D OpenTtdRotatedTileOffset(int32_t x, int32_t y, uint8_t rotation, uint8_t size_x, uint8_t size_y) noexcept {
    switch (rotation) {
        case 0u: return {x, y};
        case 2u: return {y, static_cast<int32_t>(size_x) - 1 - x};
        case 4u: return {static_cast<int32_t>(size_x) - 1 - x, static_cast<int32_t>(size_y) - 1 - y};
        case 6u: return {static_cast<int32_t>(size_y) - 1 - y, x};
        default: return {x, y};
    }
}

}  // namespace

TEST_CASE("FacilityModels builds valid, finite, UE5-wound, deterministic meshes for dock and all airport archetypes",
          "[presentation_3d][facilities]") {
    const MeshData dock_a = FacilityModels::BuildDockMesh();
    const MeshData dock_b = FacilityModels::BuildDockMesh();
    VerifyMeshIntegrity(dock_a);
    VerifyMeshesBitIdentical(dock_a, dock_b);
    VerifyMeshesBitIdentical(dock_a, ProceduralModels::BuildDockMesh());

    for (const AirportArchetype archetype : kAllAirportArchetypes) {
        const MeshData first = FacilityModels::BuildAirportMesh(archetype);
        const MeshData second = FacilityModels::BuildAirportMesh(archetype);
        VerifyMeshIntegrity(first);
        VerifyMeshesBitIdentical(first, second);

        const AirportArchetypeSpec spec = FacilityModels::GetAirportArchetypeSpec(archetype);
        const FacilityBounds bounds = FacilityModels::ComputeBounds(first);
        const Vec3f size = bounds.Size();
        const float expected_x = static_cast<float>(spec.ref_size_x) * FacilityModels::kReferenceTileSizeCm;
        const float expected_y = static_cast<float>(spec.ref_size_y) * FacilityModels::kReferenceTileSizeCm;

        // Grounded cleanly on Z = 0 and centered within its authored reference tile footprint.
        CHECK(bounds.min_point.z == Approx(0.0f).margin(1e-3f));
        CHECK(bounds.min_point.x >= -expected_x * 0.5f);
        CHECK(bounds.max_point.x <= expected_x * 0.5f);
        CHECK(bounds.min_point.y >= -expected_y * 0.5f);
        CHECK(bounds.max_point.y <= expected_y * 0.5f);
        CHECK(size.x >= expected_x * 0.85f);
        CHECK(size.y >= expected_y * 0.85f);
    }

    VerifyMeshesBitIdentical(
        FacilityModels::BuildAirportMesh(AirportArchetype::SmallAirfield),
        ProceduralModels::BuildAirportMesh());
}

TEST_CASE("FacilityModels heliport archetypes have no runway geometry and fit native footprints",
          "[presentation_3d][facilities][airport]") {
    const MeshData heliport = FacilityModels::BuildAirportMesh(AirportArchetype::Heliport);
    const MeshData helidepot = FacilityModels::BuildAirportMesh(AirportArchetype::Helidepot);
    const MeshData helistation = FacilityModels::BuildAirportMesh(AirportArchetype::Helistation);

    CHECK_FALSE(FacilityModels::GetAirportArchetypeSpec(AirportArchetype::Heliport).has_runway);
    CHECK_FALSE(FacilityModels::GetAirportArchetypeSpec(AirportArchetype::Helidepot).has_runway);
    CHECK_FALSE(FacilityModels::GetAirportArchetypeSpec(AirportArchetype::Helistation).has_runway);

    CHECK_FALSE(HasAsphaltRunwayBand(heliport, -800.0f, 800.0f, 800.0f));
    CHECK_FALSE(HasAsphaltRunwayBand(helidepot, -1600.0f, 1600.0f, 1600.0f));
    CHECK_FALSE(HasAsphaltRunwayBand(helistation, -1600.0f, 1600.0f, 2400.0f));

    // Heliport (1x1) is an elevated tower pad matching OpenTTD delta_z = 60 (1500 cm).
    const FacilityBounds hp_bounds = FacilityModels::ComputeBounds(heliport);
    CHECK(hp_bounds.Size().x <= FacilityModels::kReferenceTileSizeCm);
    CHECK(hp_bounds.Size().y <= FacilityModels::kReferenceTileSizeCm);
    CHECK(hp_bounds.max_point.z >= 1480.0f);
    CHECK(hp_bounds.max_point.z <= 1560.0f);

    // Helistation (4x2) is wider along X than Y (2:1 aspect) without distortion.
    const FacilityBounds hs_bounds = FacilityModels::ComputeBounds(helistation);
    CHECK(hs_bounds.Size().x > hs_bounds.Size().y * 1.8f);
    CHECK(hs_bounds.Size().x <= 4.0f * FacilityModels::kReferenceTileSizeCm);
    CHECK(hs_bounds.Size().y <= 2.0f * FacilityModels::kReferenceTileSizeCm);
}

TEST_CASE("FacilityModels AT_OILRIG builds a 2x3 offshore rig with 1x1 helipad on (0,0) at delta_z=54 and deduplicates chunk-clipped station/industry paths",
          "[presentation_3d][facilities][airport][oilrig]") {
    constexpr float kTile = FacilityModels::kReferenceTileSizeCm;
    constexpr float kHeightStep = FacilityModels::kReferenceHeightStepCm;
    constexpr int32_t kAnchorX = 30;
    constexpr int32_t kAnchorY = 45;

    // 1. Explicitly distinguish 1x1 AirportSpec (AT_OILRIG) from 2x3 industry structure (IT_OIL_RIG).
    const TileSpan2D native_oilrig_airport_span =
        FacilityModels::VanillaAirportUnrotatedTiles(FacilityModels::kOpenTtdAirportTypeOilRig);
    CHECK(native_oilrig_airport_span.size_x == 1u);
    CHECK(native_oilrig_airport_span.size_y == 1u);
    CHECK(FacilityModels::SelectAirportArchetype(FacilityModels::kOpenTtdAirportTypeOilRig, {1u, 1u}) ==
          AirportArchetype::OilRig);
    CHECK(FacilityModels::SelectAirportArchetype(2u, {1u, 1u}) == AirportArchetype::Heliport);

    const AirportArchetypeSpec rig_spec = FacilityModels::GetAirportArchetypeSpec(AirportArchetype::OilRig);
    CHECK_FALSE(rig_spec.has_runway);
    CHECK(rig_spec.ref_size_x == 2u);
    CHECK(rig_spec.ref_size_y == 3u);

    // Direct ComputeAirportPlacement for AT_OILRIG retains 1x1 placed airport tiles while centering
    // the 2x3 offshore structure at native 1:1 world scale so (0,0) aligns on the anchor tile.
    AirportPlacementInput rig_ap_in{};
    rig_ap_in.native_airport_type = FacilityModels::kOpenTtdAirportTypeOilRig;
    rig_ap_in.native_rotation = 0u;
    rig_ap_in.catalog_size_x = 1u;
    rig_ap_in.catalog_size_y = 1u;
    rig_ap_in.observed = {kAnchorX, kAnchorY, kAnchorX, kAnchorY, 0.0f};
    rig_ap_in.tile_size_cm = kTile;

    const AirportPlacement rig_ap = FacilityModels::ComputeAirportPlacement(rig_ap_in);
    CHECK(rig_ap.archetype == AirportArchetype::OilRig);
    CHECK(rig_ap.unrotated_tiles.size_x == 1u);
    CHECK(rig_ap.unrotated_tiles.size_y == 1u);
    CHECK(rig_ap.placed_tiles.size_x == 1u);
    CHECK(rig_ap.placed_tiles.size_y == 1u);
    CHECK(rig_ap.world_center.x == Approx((static_cast<float>(kAnchorX) + 1.0f) * kTile));
    CHECK(rig_ap.world_center.y == Approx((static_cast<float>(kAnchorY) + 1.5f) * kTile));
    CHECK(rig_ap.scale.x == Approx(1.0f));
    CHECK(rig_ap.scale.y == Approx(1.0f));
    CHECK(rig_ap.scale.z == Approx(1.0f));

    // 2. Verify 2x3 offshore OilRig geometry, world bounds, derrick height, and (0,0) delta_z=54 helipad alignment.
    const OilRigPlacement rig_place =
        FacilityModels::BuildOilRigPlacementFromAnchor(kAnchorX, kAnchorY, 0.0f, kTile, kHeightStep);
    CHECK(rig_place.anchor_tile_x == kAnchorX);
    CHECK(rig_place.anchor_tile_y == kAnchorY);
    CHECK(rig_place.helipad_tiles.size_x == 1u);
    CHECK(rig_place.helipad_tiles.size_y == 1u);
    CHECK(rig_place.structure_tiles.size_x == 2u);
    CHECK(rig_place.structure_tiles.size_y == 3u);
    CHECK(rig_place.world_center.x == Approx((static_cast<float>(kAnchorX) + 1.0f) * kTile));
    CHECK(rig_place.world_center.y == Approx((static_cast<float>(kAnchorY) + 1.5f) * kTile));
    CHECK(rig_place.helipad_world_center.x == Approx((static_cast<float>(kAnchorX) + 0.5f) * kTile));
    CHECK(rig_place.helipad_world_center.y == Approx((static_cast<float>(kAnchorY) + 0.5f) * kTile));
    CHECK(rig_place.helipad_world_center.z == Approx(1350.0f)); // OpenTTD delta_z = 54 * (200 / 8)

    const MeshData rig_mesh = FacilityModels::BuildAirportMesh(AirportArchetype::OilRig);
    const MeshData heli_mesh = FacilityModels::BuildAirportMesh(AirportArchetype::Heliport);
    const FacilityBounds rig_bounds = FacilityModels::ComputeBounds(rig_mesh);
    const FacilityBounds heli_bounds = FacilityModels::ComputeBounds(heli_mesh);

    CHECK_FALSE(HasAsphaltRunwayBand(rig_mesh, -2400.0f, 2400.0f, 2000.0f));
    CHECK(rig_bounds.min_point.z == Approx(0.0f).margin(1e-3f));
    CHECK(rig_bounds.Size().x >= 2.0f * kTile * 0.94f);
    CHECK(rig_bounds.Size().x <= 2.0f * kTile);
    CHECK(rig_bounds.Size().y >= 3.0f * kTile * 0.94f);
    CHECK(rig_bounds.Size().y <= 3.0f * kTile);
    CHECK(rig_bounds.max_point.z >= 2200.0f);
    CHECK(rig_bounds.max_point.z > heli_bounds.max_point.z + 600.0f);
    CHECK(rig_mesh.positions.size() != heli_mesh.positions.size());

    // Verify transformed 2x3 world bounds fit strictly inside [kAnchorX, kAnchorX+2] x [kAnchorY, kAnchorY+3].
    float world_min_x = 1e9f, world_max_x = -1e9f, world_min_y = 1e9f, world_max_y = -1e9f;
    float pad_sum_x = 0.0f, pad_sum_y = 0.0f;
    float pad_min_x = 1e9f, pad_max_x = -1e9f, pad_min_y = 1e9f, pad_max_y = -1e9f;
    float pad_deck_z = 0.0f;
    int32_t pad_marking_count = 0;
    for (size_t i = 0; i < rig_mesh.positions.size(); ++i) {
        const Vec3f& p = rig_mesh.positions[i];
        const Vec2f wp = TransformPointXY(p, rig_place.world_center, rig_place.yaw_deg, rig_place.scale);
        world_min_x = std::min(world_min_x, wp.x);
        world_max_x = std::max(world_max_x, wp.x);
        world_min_y = std::min(world_min_y, wp.y);
        world_max_y = std::max(world_max_y, wp.y);

        // Identify the painted yellow/white H & ring helipad markings at z = 1350..1362 cm.
        const Vec3f& c = rig_mesh.colors[i];
        const bool is_helipad_marking = (c.x > 0.85f && c.y > 0.70f && p.z >= 1348.0f && p.z <= 1365.0f);
        if (is_helipad_marking) {
            pad_sum_x += wp.x;
            pad_sum_y += wp.y;
            pad_min_x = std::min(pad_min_x, wp.x);
            pad_max_x = std::max(pad_max_x, wp.x);
            pad_min_y = std::min(pad_min_y, wp.y);
            pad_max_y = std::max(pad_max_y, wp.y);
            if (pad_deck_z == 0.0f || p.z < pad_deck_z) {
                pad_deck_z = p.z;
            }
            ++pad_marking_count;
        }
    }
    CHECK(world_min_x >= static_cast<float>(kAnchorX) * kTile - 1e-2f);
    CHECK(world_max_x <= static_cast<float>(kAnchorX + 2) * kTile + 1e-2f);
    CHECK(world_min_y >= static_cast<float>(kAnchorY) * kTile - 1e-2f);
    CHECK(world_max_y <= static_cast<float>(kAnchorY + 3) * kTile + 1e-2f);
    CHECK(world_max_x - world_min_x >= 2.0f * kTile * 0.94f);
    CHECK(world_max_y - world_min_y >= 3.0f * kTile * 0.94f);

    // Helipad markings must be centered on the 1x1 (0,0) anchor tile at exact delta_z = 54 (1350 cm),
    // NOT centered on the overall 2x3 rig model.
    REQUIRE(pad_marking_count >= 24);
    const float pad_center_x = pad_sum_x / static_cast<float>(pad_marking_count);
    const float pad_center_y = pad_sum_y / static_cast<float>(pad_marking_count);
    CHECK(pad_center_x == Approx(rig_place.helipad_world_center.x).margin(5.0f));
    CHECK(pad_center_y == Approx(rig_place.helipad_world_center.y).margin(5.0f));
    CHECK(std::abs(pad_center_x - rig_place.world_center.x) > 700.0f);
    CHECK(std::abs(pad_center_y - rig_place.world_center.y) > 1500.0f);
    CHECK(pad_min_x >= static_cast<float>(kAnchorX) * kTile);
    CHECK(pad_max_x <= static_cast<float>(kAnchorX + 1) * kTile);
    CHECK(pad_min_y >= static_cast<float>(kAnchorY) * kTile);
    CHECK(pad_max_y <= static_cast<float>(kAnchorY + 1) * kTile);
    CHECK(pad_deck_z == Approx(1350.0f).margin(1e-2f));

    // Offshore rig sits on open steel jacket legs above water (no solid full-footprint street podium at z <= 50).
    bool rig_has_wide_ground_podium = false;
    bool heli_has_wide_ground_podium = false;
    for (const Vec3f& p : rig_mesh.positions) {
        if (p.z <= 50.0f && std::abs(p.x) > 1450.0f && std::abs(p.y) > 2250.0f) {
            rig_has_wide_ground_podium = true;
        }
    }
    for (const Vec3f& p : heli_mesh.positions) {
        if (p.z <= 50.0f && std::abs(p.x) > 650.0f && std::abs(p.y) > 650.0f) {
            heli_has_wide_ground_podium = true;
        }
    }
    CHECK_FALSE(rig_has_wide_ground_podium);
    CHECK(heli_has_wide_ground_podium);

    // 3. Verify station/industry deduplication and chunk clipping across all four edges.
    // Case A: Full rig (StationType::Oilrig at (0,0) + five IT_OIL_RIG tiles + IndustryEntity anchor).
    {
        OilRigIndustryInput ind{};
        ind.industry_id = 7u;
        ind.observed = {kAnchorX, kAnchorY, kAnchorX + 1, kAnchorY + 2, 0.0f};
        ind.has_industry_entity_anchor = true;
        ind.industry_entity_tile_x = kAnchorX;
        ind.industry_entity_tile_y = kAnchorY;
        OilRigStationInput st{12u, kAnchorX, kAnchorY, 0.0f, kTile, kHeightStep};

        const auto placements = FacilityModels::CollectOilRigPlacements({ind}, {st});
        REQUIRE(placements.size() == 1u);
        CHECK(placements[0].anchor_tile_x == kAnchorX);
        CHECK(placements[0].anchor_tile_y == kAnchorY);
    }

    // Case B: North-edge clip (row y = kAnchorY including StationType::Oilrig clipped out).
    {
        OilRigIndustryInput ind{};
        ind.industry_id = 7u;
        ind.observed = {kAnchorX, kAnchorY + 1, kAnchorX + 1, kAnchorY + 2, 0.0f};
        ind.has_industry_entity_anchor = true;
        ind.industry_entity_tile_x = kAnchorX;
        ind.industry_entity_tile_y = kAnchorY;

        const auto placements = FacilityModels::CollectOilRigPlacements({ind}, {});
        REQUIRE(placements.size() == 1u);
        CHECK(placements[0].anchor_tile_x == kAnchorX);
        CHECK(placements[0].anchor_tile_y == kAnchorY);
    }

    // Case C: West-edge clip (column x = kAnchorX including StationType::Oilrig clipped out).
    {
        OilRigIndustryInput ind{};
        ind.industry_id = 7u;
        ind.observed = {kAnchorX + 1, kAnchorY, kAnchorX + 1, kAnchorY + 2, 0.0f};
        ind.has_industry_entity_anchor = true;
        ind.industry_entity_tile_x = kAnchorX;
        ind.industry_entity_tile_y = kAnchorY;

        const auto placements = FacilityModels::CollectOilRigPlacements({ind}, {});
        REQUIRE(placements.size() == 1u);
        CHECK(placements[0].anchor_tile_x == kAnchorX);
        CHECK(placements[0].anchor_tile_y == kAnchorY);
    }

    // Case D: North-west corner clip (only single far-corner industry tile (1,2) visible).
    {
        OilRigIndustryInput ind{};
        ind.industry_id = 7u;
        ind.observed = {kAnchorX + 1, kAnchorY + 2, kAnchorX + 1, kAnchorY + 2, 0.0f};
        ind.has_industry_entity_anchor = true;
        ind.industry_entity_tile_x = kAnchorX;
        ind.industry_entity_tile_y = kAnchorY;

        const auto placements = FacilityModels::CollectOilRigPlacements({ind}, {});
        REQUIRE(placements.size() == 1u);
        CHECK(placements[0].anchor_tile_x == kAnchorX);
        CHECK(placements[0].anchor_tile_y == kAnchorY);
    }

    // Case E: East/South clip (only StationType::Oilrig tile (0,0) visible; all 5 industry tiles clipped out).
    {
        OilRigStationInput st{12u, kAnchorX, kAnchorY, 0.0f, kTile, kHeightStep};

        const auto placements = FacilityModels::CollectOilRigPlacements({}, {st});
        REQUIRE(placements.size() == 1u);
        CHECK(placements[0].anchor_tile_x == kAnchorX);
        CHECK(placements[0].anchor_tile_y == kAnchorY);
        CHECK(placements[0].world_center.x == Approx((static_cast<float>(kAnchorX) + 1.0f) * kTile));
        CHECK(placements[0].world_center.y == Approx((static_cast<float>(kAnchorY) + 1.5f) * kTile));
    }

    // Case F: Missing IndustryEntity anchor fallback recovers (0,0) from enclosing StationType::Oilrig and deduplicates.
    {
        OilRigIndustryInput ind{};
        ind.industry_id = 7u;
        ind.observed = {kAnchorX + 1, kAnchorY + 1, kAnchorX + 1, kAnchorY + 2, 0.0f};
        ind.has_industry_entity_anchor = false;
        OilRigStationInput st{12u, kAnchorX, kAnchorY, 0.0f, kTile, kHeightStep};

        const auto placements = FacilityModels::CollectOilRigPlacements({ind}, {st});
        REQUIRE(placements.size() == 1u);
        CHECK(placements[0].anchor_tile_x == kAnchorX);
        CHECK(placements[0].anchor_tile_y == kAnchorY);
    }

    // Case G: Two separate offshore rigs remain distinct.
    {
        OilRigIndustryInput rig_a{7u, {10, 10, 11, 12, 0.0f}, true, 10, 10, kTile, kHeightStep};
        OilRigStationInput st_a{12u, 10, 10, 0.0f, kTile, kHeightStep};
        OilRigIndustryInput rig_b{8u, {40, 20, 41, 22, 0.0f}, true, 40, 20, kTile, kHeightStep};
        OilRigStationInput st_b{13u, 40, 20, 0.0f, kTile, kHeightStep};

        const auto placements = FacilityModels::CollectOilRigPlacements({rig_a, rig_b}, {st_a, st_b});
        REQUIRE(placements.size() == 2u);
        CHECK(placements[0].anchor_tile_x == 10);
        CHECK(placements[1].anchor_tile_x == 40);
    }
}

TEST_CASE("FacilityModels runway-bearing airport archetypes match OpenTTD Direction::N runway placement",
          "[presentation_3d][facilities][airport]") {
    const MeshData small = FacilityModels::BuildAirportMesh(AirportArchetype::SmallAirfield);
    const MeshData city = FacilityModels::BuildAirportMesh(AirportArchetype::CityAirport);
    const MeshData intl = FacilityModels::BuildAirportMesh(AirportArchetype::InternationalHub);
    const MeshData intercon = FacilityModels::BuildAirportMesh(AirportArchetype::IntercontinentalHub);

    // Country/Commuter and City have runway(s) on the +Y edge, buildings on -Y.
    CHECK(HasAsphaltRunwayBand(small, 800.0f, 2320.0f, 4500.0f));
    CHECK_FALSE(HasAsphaltRunwayBand(small, -2320.0f, -800.0f, 3000.0f));

    CHECK(HasAsphaltRunwayBand(city, 3000.0f, 4720.0f, 7500.0f));
    CHECK_FALSE(HasAsphaltRunwayBand(city, -4720.0f, -3000.0f, 5000.0f));

    // International and Intercontinental hubs have runways on BOTH -Y and +Y flanks.
    CHECK(HasAsphaltRunwayBand(intl, -5520.0f, -3800.0f, 9000.0f));
    CHECK(HasAsphaltRunwayBand(intl, 3800.0f, 5520.0f, 9000.0f));

    CHECK(HasAsphaltRunwayBand(intercon, -8720.0f, -5500.0f, 11000.0f));
    CHECK(HasAsphaltRunwayBand(intercon, 5500.0f, 8720.0f, 11000.0f));
}

TEST_CASE("FacilityModels airport rotations swap dimensions on E/W and align exactly with OpenTTD tile transforms",
          "[presentation_3d][facilities][airport]") {
    constexpr float kTile = FacilityModels::kReferenceTileSizeCm;
    constexpr int32_t kAnchorX = 20;
    constexpr int32_t kAnchorY = 30;

    struct RotationCase {
        uint8_t native_rotation;
        bool expect_swap;
        float expect_yaw_deg;
    };
    const std::array<RotationCase, 4> cases = {{
        {0u, false, 0.0f},   // Direction::N
        {2u, true,  270.0f}, // Direction::E
        {4u, false, 180.0f}, // Direction::S
        {6u, true,  90.0f},  // Direction::W
    }};

    // Non-square airports: Country (4x3), Helistation (4x2), Intercontinental (9x11).
    struct AirportCase {
        uint8_t native_type;
        uint8_t size_x;
        uint8_t size_y;
        AirportArchetype expected_archetype;
        int32_t sample_tile_x;
        int32_t sample_tile_y;
    };
    const std::array<AirportCase, 3> airports = {{
        {0u, 4u, 3u, AirportArchetype::SmallAirfield, 3, 0},       // Country hangar at (3,0)
        {8u, 4u, 2u, AirportArchetype::Helistation, 0, 0},         // Helistation hangar at (0,0)
        {7u, 9u, 11u, AirportArchetype::IntercontinentalHub, 8, 4} // Intercontinental hangar at (8,4)
    }};

    for (const AirportCase& ap : airports) {
        const MeshData mesh = FacilityModels::BuildAirportMesh(ap.expected_archetype);
        for (const RotationCase& rc : cases) {
            CHECK(FacilityModels::DoesAirportRotationSwapDimensions(rc.native_rotation) == rc.expect_swap);
            CHECK(FacilityModels::AirportRotationToUnrealYawDeg(rc.native_rotation) == Approx(rc.expect_yaw_deg));

            const uint8_t placed_w = rc.expect_swap ? ap.size_y : ap.size_x;
            const uint8_t placed_h = rc.expect_swap ? ap.size_x : ap.size_y;

            AirportPlacementInput input{};
            input.native_airport_type = ap.native_type;
            input.native_rotation = rc.native_rotation;
            input.catalog_size_x = ap.size_x;
            input.catalog_size_y = ap.size_y;
            input.observed.min_tile_x = kAnchorX;
            input.observed.min_tile_y = kAnchorY;
            input.observed.max_tile_x = kAnchorX + static_cast<int32_t>(placed_w) - 1;
            input.observed.max_tile_y = kAnchorY + static_cast<int32_t>(placed_h) - 1;
            input.observed.ground_z_cm = 400.0f;
            input.tile_size_cm = kTile;

            const AirportPlacement placement = FacilityModels::ComputeAirportPlacement(input);
            CHECK(placement.archetype == ap.expected_archetype);
            CHECK(placement.anchor_tile_x == kAnchorX);
            CHECK(placement.anchor_tile_y == kAnchorY);
            CHECK(placement.placed_tiles.size_x == placed_w);
            CHECK(placement.placed_tiles.size_y == placed_h);
            CHECK(placement.yaw_deg == Approx(rc.expect_yaw_deg));
            CHECK(placement.scale.x == Approx(1.0f));
            CHECK(placement.scale.y == Approx(1.0f));
            CHECK(placement.scale.z == Approx(1.0f));
            CHECK(placement.world_center.x == Approx((static_cast<float>(kAnchorX) + placed_w * 0.5f) * kTile));
            CHECK(placement.world_center.y == Approx((static_cast<float>(kAnchorY) + placed_h * 0.5f) * kTile));
            CHECK(placement.world_center.z == Approx(400.0f));

            // Verify OpenTTD's GetRotatedTileFromOffset matches our Unreal transform for sample tile.
            const Vec3f local_sample{
                (static_cast<float>(ap.sample_tile_x) + 0.5f - static_cast<float>(ap.size_x) * 0.5f) * kTile,
                (static_cast<float>(ap.sample_tile_y) + 0.5f - static_cast<float>(ap.size_y) * 0.5f) * kTile,
                0.0f,
            };
            const Vec2f world_sample = TransformPointXY(
                local_sample, placement.world_center, placement.yaw_deg, placement.scale);
            const TileOffset2D expected_tile = OpenTtdRotatedTileOffset(
                ap.sample_tile_x, ap.sample_tile_y, rc.native_rotation, ap.size_x, ap.size_y);
            CHECK(world_sample.x == Approx((static_cast<float>(kAnchorX + expected_tile.dx) + 0.5f) * kTile).margin(1e-2f));
            CHECK(world_sample.y == Approx((static_cast<float>(kAnchorY + expected_tile.dy) + 0.5f) * kTile).margin(1e-2f));

            // Verify every transformed mesh vertex stays strictly within the placed OpenTTD footprint.
            const float min_world_x = static_cast<float>(kAnchorX) * kTile;
            const float max_world_x = static_cast<float>(kAnchorX + placed_w) * kTile;
            const float min_world_y = static_cast<float>(kAnchorY) * kTile;
            const float max_world_y = static_cast<float>(kAnchorY + placed_h) * kTile;
            for (const Vec3f& p : mesh.positions) {
                const Vec2f wp = TransformPointXY(p, placement.world_center, placement.yaw_deg, placement.scale);
                CHECK(wp.x >= min_world_x - 1e-2f);
                CHECK(wp.x <= max_world_x + 1e-2f);
                CHECK(wp.y >= min_world_y - 1e-2f);
                CHECK(wp.y <= max_world_y + 1e-2f);
            }
        }
    }
}

TEST_CASE("FacilityModels resolves vanilla, joined-station, chunk-clipped, and NewGRF airport footprints without distortion",
          "[presentation_3d][facilities][airport]") {
    constexpr float kTile = FacilityModels::kReferenceTileSizeCm;

    // 1. All 10 OpenTTD vanilla types map cleanly with uniform XY scale.
    struct VanillaExpectation {
        uint8_t type;
        uint8_t sx;
        uint8_t sy;
        AirportArchetype archetype;
        float expected_xy_scale;
    };
    const std::array<VanillaExpectation, 10> vanilla = {{
        {0u, 4u, 3u,  AirportArchetype::SmallAirfield,       1.0f},
        {1u, 6u, 6u,  AirportArchetype::CityAirport,         1.0f},
        {2u, 1u, 1u,  AirportArchetype::Heliport,            1.0f},
        {3u, 6u, 6u,  AirportArchetype::CityAirport,         1.0f},
        {4u, 7u, 7u,  AirportArchetype::InternationalHub,    1.0f},
        {5u, 5u, 4u,  AirportArchetype::SmallAirfield,       1.25f},
        {6u, 2u, 2u,  AirportArchetype::Helidepot,           1.0f},
        {7u, 9u, 11u, AirportArchetype::IntercontinentalHub, 1.0f},
        {8u, 4u, 2u,  AirportArchetype::Helistation,         1.0f},
        {9u, 1u, 1u,  AirportArchetype::OilRig,              1.0f},
    }};
    for (const auto& v : vanilla) {
        const TileSpan2D span = FacilityModels::VanillaAirportUnrotatedTiles(v.type);
        CHECK(span.size_x == v.sx);
        CHECK(span.size_y == v.sy);
        const AirportArchetype arch = FacilityModels::SelectAirportArchetype(v.type, span);
        CHECK(arch == v.archetype);
        const Vec3f scale = FacilityModels::ComputeAirportInstanceScale(arch, span, kTile);
        CHECK(scale.x == Approx(v.expected_xy_scale));
        CHECK(scale.y == Approx(v.expected_xy_scale)); // Zero aspect distortion
    }

    // 2. Multi-facility joined station: station->xy is on a distant rail platform; anchor must stay on airport tiles.
    AirportPlacementInput joined{};
    joined.native_airport_type = 2u; // 1x1 Heliport
    joined.native_rotation = 0u;
    joined.catalog_size_x = 1u;
    joined.catalog_size_y = 1u;
    joined.observed = {40, 50, 40, 50, 200.0f};
    joined.has_station_entity_tile = true;
    joined.station_entity_tile_x = 32; // Distant train station tile
    joined.station_entity_tile_y = 50;
    const AirportPlacement joined_out = FacilityModels::ComputeAirportPlacement(joined);
    CHECK(joined_out.archetype == AirportArchetype::Heliport);
    CHECK(joined_out.anchor_tile_x == 40);
    CHECK(joined_out.anchor_tile_y == 50);
    CHECK(joined_out.world_center.x == Approx(40.5f * kTile));
    CHECK(joined_out.world_center.y == Approx(50.5f * kTile));

    // 3. Chunk-clipped airport: north-west tiles clipped out, station->xy validly encloses observed tiles.
    AirportPlacementInput clipped{};
    clipped.native_airport_type = 1u; // 6x6 City
    clipped.native_rotation = 0u;
    clipped.catalog_size_x = 6u;
    clipped.catalog_size_y = 6u;
    clipped.observed = {64, 10, 67, 15, 0.0f}; // Only east 4 columns visible in this chunk
    clipped.has_station_entity_tile = true;
    clipped.station_entity_tile_x = 62;
    clipped.station_entity_tile_y = 10;
    const AirportPlacement clipped_out = FacilityModels::ComputeAirportPlacement(clipped);
    CHECK(clipped_out.anchor_tile_x == 62);
    CHECK(clipped_out.anchor_tile_y == 10);
    CHECK(clipped_out.world_center.x == Approx(65.0f * kTile));
    CHECK(clipped_out.world_center.y == Approx(13.0f * kTile));

    // 4. NewGRF custom airport (type >= 10, unusual aspect 8x4, rotated E -> 4x8): uniform scale, zero overflow.
    AirportPlacementInput newgrf{};
    newgrf.native_airport_type = 14u;
    newgrf.native_rotation = 2u; // Direction::E -> swaps 8x4 to 4x8
    newgrf.catalog_size_x = 8u;
    newgrf.catalog_size_y = 4u;
    newgrf.observed = {10, 12, 13, 19, 0.0f};
    const AirportPlacement newgrf_out = FacilityModels::ComputeAirportPlacement(newgrf);
    CHECK(newgrf_out.placed_tiles.size_x == 4u);
    CHECK(newgrf_out.placed_tiles.size_y == 8u);
    CHECK(newgrf_out.yaw_deg == Approx(270.0f));
    CHECK(newgrf_out.scale.x == Approx(newgrf_out.scale.y)); // Undistorted
    const MeshData newgrf_mesh = FacilityModels::BuildAirportMesh(newgrf_out.archetype);
    for (const Vec3f& p : newgrf_mesh.positions) {
        const Vec2f wp = TransformPointXY(p, newgrf_out.world_center, newgrf_out.yaw_deg, newgrf_out.scale);
        CHECK(wp.x >= 10.0f * kTile - 1e-2f);
        CHECK(wp.x <= 14.0f * kTile + 1e-2f);
        CHECK(wp.y >= 12.0f * kTile - 1e-2f);
        CHECK(wp.y <= 20.0f * kTile + 1e-2f);
    }

    // 5. Missing catalog fallback for NewGRF airport derives unrotated size from observed tiles.
    AirportPlacementInput no_catalog{};
    no_catalog.native_airport_type = 22u;
    no_catalog.native_rotation = 6u; // Direction::W -> swaps back when unrotating
    no_catalog.catalog_size_x = 0u;
    no_catalog.catalog_size_y = 0u;
    no_catalog.observed = {5, 7, 7, 11, 0.0f}; // Observed placed 3x5 -> unrotated 5x3
    const AirportPlacement no_catalog_out = FacilityModels::ComputeAirportPlacement(no_catalog);
    CHECK(no_catalog_out.unrotated_tiles.size_x == 5u);
    CHECK(no_catalog_out.unrotated_tiles.size_y == 3u);
    CHECK(no_catalog_out.placed_tiles.size_x == 3u);
    CHECK(no_catalog_out.placed_tiles.size_y == 5u);
    CHECK(no_catalog_out.yaw_deg == Approx(90.0f));
}

TEST_CASE("FacilityModels dock placement renders land anchor once and aligns pier toward water for all 4 DiagDirections",
          "[presentation_3d][facilities][dock]") {
    constexpr float kTile = FacilityModels::kReferenceTileSizeCm;
    constexpr float kHeightStep = FacilityModels::kReferenceHeightStepCm;
    constexpr int32_t kLandX = 15;
    constexpr int32_t kLandY = 22;
    const MeshData dock_mesh = FacilityModels::BuildDockMesh();

    // Flat water part of a dock (slope == 0) must NOT emit a second/misoriented dock instance.
    DockPlacementInput water_tile{};
    water_tile.tile_x = kLandX + 1;
    water_tile.tile_y = kLandY;
    water_tile.slope = 0x00u; // SLOPE_FLAT
    water_tile.native_direction = 0u;
    const DockPlacement water_out = FacilityModels::ComputeDockPlacement(water_tile);
    CHECK_FALSE(water_out.should_render);
    CHECK_FALSE(FacilityModels::IsDockLandTileSlope(0x00u));
    CHECK_FALSE(FacilityModels::IsDockLandTileSlope(0x01u)); // Single corner slope invalid for docks

    // Verify all 4 OpenTTD DiagDirection values against CmdBuildDock slope & water tile semantics.
    struct DockCase {
        uint8_t diag_dir;
        uint8_t land_slope;
        int32_t water_dx;
        int32_t water_dy;
        float expected_yaw_deg;
        uint8_t cn;
        uint8_t ce;
        uint8_t cs;
        uint8_t cw;
    };
    const std::array<DockCase, 4> cases = {{
        // NE (0): water at (-1, 0), slope SLOPE_SW (0x03: W & S raised, N & E at water level 2)
        {0u, 0x03u, -1,  0, 180.0f, 2, 2, 3, 3},
        // SE (1): water at ( 0,+1), slope SLOPE_NW (0x09: N & W raised, E & S at water level 2)
        {1u, 0x09u,  0,  1,  90.0f, 3, 2, 2, 3},
        // SW (2): water at (+1, 0), slope SLOPE_NE (0x0C: N & E raised, W & S at water level 2)
        {2u, 0x0Cu,  1,  0,   0.0f, 3, 3, 2, 2},
        // NW (3): water at ( 0,-1), slope SLOPE_SE (0x06: E & S raised, N & W at water level 2)
        {3u, 0x06u,  0, -1, 270.0f, 2, 3, 3, 2},
    }};

    for (const DockCase& dc : cases) {
        CHECK(FacilityModels::IsDockLandTileSlope(dc.land_slope));
        CHECK(FacilityModels::DockDirectionToUnrealYawDeg(dc.diag_dir) == Approx(dc.expected_yaw_deg));
        const TileOffset2D offs = FacilityModels::DockDirectionTileOffset(dc.diag_dir);
        CHECK(offs.dx == dc.water_dx);
        CHECK(offs.dy == dc.water_dy);

        DockPlacementInput input{};
        input.tile_x = kLandX;
        input.tile_y = kLandY;
        input.slope = dc.land_slope;
        input.native_direction = dc.diag_dir;
        input.corner_north_height = dc.cn;
        input.corner_east_height = dc.ce;
        input.corner_south_height = dc.cs;
        input.corner_west_height = dc.cw;
        input.tile_size_cm = kTile;
        input.height_step_cm = kHeightStep;

        const DockPlacement placement = FacilityModels::ComputeDockPlacement(input);
        REQUIRE(placement.should_render);
        CHECK(placement.diag_direction == dc.diag_dir);
        CHECK(placement.water_tile_x == kLandX + dc.water_dx);
        CHECK(placement.water_tile_y == kLandY + dc.water_dy);
        CHECK(placement.yaw_deg == Approx(dc.expected_yaw_deg));
        CHECK(placement.world_origin.x == Approx((static_cast<float>(kLandX) + 0.5f) * kTile));
        CHECK(placement.world_origin.y == Approx((static_cast<float>(kLandY) + 0.5f) * kTile));
        // Origin Z sits at water level (min corner height = 2 -> 400 cm).
        CHECK(placement.world_origin.z == Approx(2.0f * kHeightStep));
        CHECK(placement.scale.x == Approx(1.0f));
        CHECK(placement.scale.y == Approx(1.0f));
        CHECK(placement.scale.z == Approx(1.0f));

        // Verify landward warehouse projects inside the land tile, and waterward pier projects
        // directly into the adjacent water tile without spilling into surrounding docking tiles.
        const Vec2f warehouse_world = TransformPointXY(
            {-410.0f, 0.0f, 300.0f}, placement.world_origin, placement.yaw_deg, placement.scale);
        CHECK(static_cast<int32_t>(std::floor(warehouse_world.x / kTile)) == kLandX);
        CHECK(static_cast<int32_t>(std::floor(warehouse_world.y / kTile)) == kLandY);

        const Vec2f pier_world = TransformPointXY(
            {1500.0f, 0.0f, 96.0f}, placement.world_origin, placement.yaw_deg, placement.scale);
        CHECK(static_cast<int32_t>(std::floor(pier_world.x / kTile)) == placement.water_tile_x);
        CHECK(static_cast<int32_t>(std::floor(pier_world.y / kTile)) == placement.water_tile_y);

        // Every vertex of the 2-tile dock must stay within the union of the land tile and water tile.
        const float min_x = static_cast<float>(std::min(kLandX, placement.water_tile_x)) * kTile;
        const float max_x = static_cast<float>(std::max(kLandX, placement.water_tile_x) + 1) * kTile;
        const float min_y = static_cast<float>(std::min(kLandY, placement.water_tile_y)) * kTile;
        const float max_y = static_cast<float>(std::max(kLandY, placement.water_tile_y) + 1) * kTile;
        for (const Vec3f& p : dock_mesh.positions) {
            const Vec2f wp = TransformPointXY(p, placement.world_origin, placement.yaw_deg, placement.scale);
            CHECK(wp.x >= min_x - 1e-2f);
            CHECK(wp.x <= max_x + 1e-2f);
            CHECK(wp.y >= min_y - 1e-2f);
            CHECK(wp.y <= max_y + 1e-2f);
        }
    }

    // Pilings extend below waterline (z < 0) and crane/warehouse rise clearly above bank (z > 450).
    const FacilityBounds dock_bounds = FacilityModels::ComputeBounds(dock_mesh);
    CHECK(dock_bounds.min_point.z < 0.0f);
    CHECK(dock_bounds.max_point.z >= 500.0f);
}

TEST_CASE("FacilityModels BuildShipDepotMesh builds a valid floating drydock module with open center slipway",
          "[presentation_3d][facilities][ship_depot]") {
    const MeshData mesh = FacilityModels::BuildShipDepotMesh();
    const MeshData mesh2 = FacilityModels::BuildShipDepotMesh();
    REQUIRE(mesh.positions.size() > 100);
    REQUIRE(mesh.indices.size() == mesh2.indices.size());
    CHECK(mesh.indices.size() % 3 == 0);
    const FacilityBounds b = FacilityModels::ComputeBounds(mesh);
    CHECK(b.min_point.z < 0.0f);    // Pilings extend below water level
    CHECK(b.max_point.z >= 540.0f); // Covered boathouse roof + skylight
    CHECK(b.Size().x <= FacilityModels::kReferenceTileSizeCm);
    CHECK(b.Size().y <= FacilityModels::kReferenceTileSizeCm);
}
