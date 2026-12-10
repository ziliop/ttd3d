#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/TownBuildingModels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>
#include <utility>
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

void VerifyMeshIntegrity(const MeshData& mesh) {
    REQUIRE(mesh.IsValid());
    REQUIRE(mesh.positions.size() >= 300u);
    REQUIRE(mesh.indices.size() >= 300u);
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

float MaxHalfSpanAboveZ(const MeshData& mesh, float z_threshold) {
    float max_span = 0.0f;
    for (const Vec3f& p : mesh.positions) {
        if (p.z >= z_threshold) {
            max_span = std::max(max_span, std::max(std::abs(p.x), std::abs(p.y)));
        }
    }
    return max_span;
}

}  // namespace

TEST_CASE("TownBuildingModels generates valid, finite, deterministic meshes for all six archetypes",
          "[presentation_3d][town_buildings]") {
    for (const TownBuildingArchetype archetype : kAllTownBuildingArchetypes) {
        const MeshData first = TownBuildingModels::BuildMesh(archetype);
        const MeshData second = TownBuildingModels::BuildMesh(archetype);

        VerifyMeshIntegrity(first);
        VerifyMeshesBitIdentical(first, second);

        const TownBuildingBounds bounds = TownBuildingModels::ComputeBounds(first);
        const Vec3f size = bounds.Size();

        // Grounded cleanly on Z = 0 and centered closely around the tile origin.
        CHECK(bounds.min_point.z == Approx(0.0f).margin(1e-3f));
        CHECK(std::abs(bounds.min_point.x + bounds.max_point.x) * 0.5f < 80.0f);
        CHECK(std::abs(bounds.min_point.y + bounds.max_point.y) * 0.5f < 80.0f);

        // Reasonable 1x1 native tile proportions without exceeding tile margins.
        CHECK(size.x >= 800.0f);
        CHECK(size.x <= 1340.0f);
        CHECK(size.y >= 720.0f);
        CHECK(size.y <= 1160.0f);
        CHECK(size.z >= 480.0f);
        CHECK(size.z <= 1040.0f);

        // No fake green grass display slab at ground level (Z <= 30 cm).
        for (size_t i = 0; i < first.positions.size(); ++i) {
            if (first.positions[i].z <= 30.0f) {
                const Vec3f& c = first.colors[i];
                const bool looks_like_lawn_slab = (c.y > 0.42f && c.y > c.x * 1.4f && c.y > c.z * 1.4f);
                CHECK_FALSE(looks_like_lawn_slab);
            }
        }
    }
}

TEST_CASE("TownBuildingModels archetypes have clearly distinct silhouettes and architectural features",
          "[presentation_3d][town_buildings]") {
    std::array<MeshData, kTownBuildingArchetypeCount> meshes{};
    std::array<TownBuildingBounds, kTownBuildingArchetypeCount> bounds{};
    for (size_t i = 0; i < kTownBuildingArchetypeCount; ++i) {
        meshes[i] = TownBuildingModels::BuildMesh(kAllTownBuildingArchetypes[i]);
        bounds[i] = TownBuildingModels::ComputeBounds(meshes[i]);
    }

    const auto& detached = meshes[static_cast<size_t>(TownBuildingArchetype::DetachedHome)];
    const auto& terrace = meshes[static_cast<size_t>(TownBuildingArchetype::Terrace)];
    const auto& manor = meshes[static_cast<size_t>(TownBuildingArchetype::Manor)];
    const auto& shop = meshes[static_cast<size_t>(TownBuildingArchetype::Shop)];
    const auto& apartment = meshes[static_cast<size_t>(TownBuildingArchetype::WalkUpApartment)];
    const auto& commercial = meshes[static_cast<size_t>(TownBuildingArchetype::GlazedLowRiseCommercial)];

    const Vec3f detached_sz = bounds[static_cast<size_t>(TownBuildingArchetype::DetachedHome)].Size();
    const Vec3f terrace_sz = bounds[static_cast<size_t>(TownBuildingArchetype::Terrace)].Size();
    const Vec3f manor_sz = bounds[static_cast<size_t>(TownBuildingArchetype::Manor)].Size();
    const Vec3f shop_sz = bounds[static_cast<size_t>(TownBuildingArchetype::Shop)].Size();
    const Vec3f apartment_sz = bounds[static_cast<size_t>(TownBuildingArchetype::WalkUpApartment)].Size();
    const Vec3f commercial_sz = bounds[static_cast<size_t>(TownBuildingArchetype::GlazedLowRiseCommercial)].Size();

    // Clear vertical silhouette hierarchy across residential, retail, mid-rise, and commercial classes.
    CHECK(detached_sz.z < shop_sz.z - 50.0f);
    CHECK(shop_sz.z < manor_sz.z - 80.0f);
    CHECK(terrace_sz.z < manor_sz.z - 60.0f);
    CHECK(manor_sz.z < apartment_sz.z - 50.0f);
    CHECK(apartment_sz.z < commercial_sz.z - 80.0f);

    // Terrace has the widest rowhouse frontage across X.
    CHECK(terrace_sz.x > detached_sz.x + 240.0f);
    CHECK(terrace_sz.x > shop_sz.x + 120.0f);

    // Every pair of archetypes has distinct bounding geometry (no duplicate silhouettes).
    for (size_t i = 0; i < kTownBuildingArchetypeCount; ++i) {
        for (size_t j = i + 1; j < kTownBuildingArchetypeCount; ++j) {
            const Vec3f si = bounds[i].Size();
            const Vec3f sj = bounds[j].Size();
            const float diff = std::abs(si.x - sj.x) + std::abs(si.y - sj.y) + std::abs(si.z - sj.z);
            CHECK(diff > 100.0f);
        }
    }

    // Detached home: cross-gabled roof has sloped upward normals along both X and Y axes.
    bool detached_slope_x = false;
    bool detached_slope_y = false;
    for (size_t i = 0; i < detached.positions.size(); ++i) {
        if (detached.positions[i].z < 336.0f) continue;
        const Vec3f& n = detached.normals[i];
        if (n.z > 0.25f && n.z < 0.95f) {
            if (std::abs(n.x) > 0.25f) detached_slope_x = true;
            if (std::abs(n.y) > 0.25f) detached_slope_y = true;
        }
    }
    CHECK(detached_slope_x);
    CHECK(detached_slope_y);

    // Manor: 4-sided mansard roof has sloped normals facing all four cardinal quadrants and a narrow cupola crest.
    bool manor_pos_x = false, manor_neg_x = false, manor_pos_y = false, manor_neg_y = false;
    for (size_t i = 0; i < manor.positions.size(); ++i) {
        if (manor.positions[i].z < 488.0f) continue;
        const Vec3f& n = manor.normals[i];
        if (n.z > 0.15f && n.z < 0.95f) {
            if (n.x > 0.25f) manor_pos_x = true;
            if (n.x < -0.25f) manor_neg_x = true;
            if (n.y > 0.25f) manor_pos_y = true;
            if (n.y < -0.25f) manor_neg_y = true;
        }
    }
    CHECK(manor_pos_x);
    CHECK(manor_neg_x);
    CHECK(manor_pos_y);
    CHECK(manor_neg_y);
    CHECK(MaxHalfSpanAboveZ(manor, 730.0f) < 120.0f);

    // Shop: projecting sloped awning extends beyond upper wall plane on +Y and +X.
    bool shop_front_awning = false;
    bool shop_side_awning = false;
    for (size_t i = 0; i < shop.positions.size(); ++i) {
        const Vec3f& p = shop.positions[i];
        const Vec3f& n = shop.normals[i];
        if (p.z >= 190.0f && p.z <= 255.0f && n.z > 0.5f && n.z < 0.98f) {
            if (p.y > 420.0f) shop_front_awning = true;
            if (p.x > 520.0f) shop_side_awning = true;
        }
    }
    CHECK(shop_front_awning);
    CHECK(shop_side_awning);

    // Walk-up apartment: multi-floor projecting balconies + recessed rooftop structures & central stair bulkhead.
    CHECK(MaxHalfSpanAboveZ(apartment, 740.0f) > 580.0f);
    CHECK(MaxHalfSpanAboveZ(apartment, 810.0f) < 470.0f);
    const bool has_central_stair_bulkhead = std::any_of(apartment.positions.begin(), apartment.positions.end(),
        [](const Vec3f& p) { return p.z > 860.0f && std::abs(p.x) <= 180.0f && std::abs(p.y) <= 160.0f; });
    CHECK(has_central_stair_bulkhead);
    const bool has_upper_balcony = std::any_of(apartment.positions.begin(), apartment.positions.end(),
        [](const Vec3f& p) { return p.z > 500.0f && p.z < 640.0f && p.y > 480.0f; });
    CHECK(has_upper_balcony);

    // Glazed low-rise commercial: stepped-back penthouse is visibly narrower than main curtain-wall floors.
    const float commercial_mid_span = MaxHalfSpanAboveZ(commercial, 400.0f);
    const float commercial_top_span = MaxHalfSpanAboveZ(commercial, 840.0f);
    CHECK(commercial_mid_span > 560.0f);
    CHECK(commercial_top_span < commercial_mid_span - 80.0f);

    // Terrace: has pitched slate slopes and party-wall/dormer relief above main eaves.
    const bool terrace_pitched = std::any_of(terrace.normals.begin(), terrace.normals.end(),
        [](const Vec3f& n) { return n.z > 0.35f && n.z < 0.95f && std::abs(n.y) > 0.25f; });
    CHECK(terrace_pitched);
}

TEST_CASE("native snow cover follows only exposed upper faces of vanilla town roofs",
          "[presentation_3d][town_buildings][climate]") {
    for (const TownBuildingArchetype archetype : kAllTownBuildingArchetypes) {
        const MeshData building = TownBuildingModels::BuildMesh(archetype);
        const MeshData snow = TownBuildingModels::BuildSnowCover(building);
        const MeshData repeat = TownBuildingModels::BuildSnowCover(building);

        REQUIRE(building.IsValid());
        REQUIRE(snow.IsValid());
        CHECK(snow.indices.size() < building.indices.size());
        VerifyMeshesBitIdentical(snow, repeat);

        float building_min_z = std::numeric_limits<float>::max();
        float building_max_z = std::numeric_limits<float>::lowest();
        for (const Vec3f& point : building.positions) {
            building_min_z = std::min(building_min_z, point.z);
            building_max_z = std::max(building_max_z, point.z);
        }
        const float roof_region_min_z = building_min_z + (building_max_z - building_min_z) * 0.40f;
        bool has_flat_or_sloped_roof = false;
        for (size_t i = 0; i < snow.positions.size(); ++i) {
            CHECK(IsFiniteVec3(snow.positions[i]));
            CHECK(IsFiniteVec3(snow.normals[i]));
            CHECK(IsFiniteVec2(snow.uvs[i]));
            CHECK(snow.normals[i].z >= 0.34f);
            CHECK(snow.colors[i].x >= 0.85f);
            CHECK(snow.colors[i].y >= 0.88f);
            CHECK(snow.colors[i].z >= 0.91f);
            has_flat_or_sloped_roof = has_flat_or_sloped_roof || snow.normals[i].z >= 0.34f;
        }
        for (size_t triangle = 0; triangle + 2u < snow.indices.size(); triangle += 3u) {
            const Vec3f& p0 = snow.positions[snow.indices[triangle]];
            const Vec3f& p1 = snow.positions[snow.indices[triangle + 1u]];
            const Vec3f& p2 = snow.positions[snow.indices[triangle + 2u]];
            CHECK((p0.z + p1.z + p2.z) / 3.0f >= roof_region_min_z + 2.49f);
        }
        CHECK(has_flat_or_sloped_roof);
        CHECK(TownBuildingModels::ComputeBounds(snow).max_point.z == Approx(building_max_z + 2.5f).margin(1e-3f));
    }
}

TEST_CASE("TownBuildingModels native HouseID dispatch and footprint/stage scaling preserve OpenTTD placement",
          "[presentation_3d][town_buildings]") {
    // Semantic vanilla OpenTTD 16.0-RC2 house IDs map to matching architectural classes.
    CHECK(TownBuildingModels::SelectArchetypeForNativeHouseId(25u) == TownBuildingArchetype::DetachedHome);
    CHECK(TownBuildingModels::SelectArchetypeForNativeHouseId(6u) == TownBuildingArchetype::Terrace);
    CHECK(TownBuildingModels::SelectArchetypeForNativeHouseId(7u) == TownBuildingArchetype::Manor);
    CHECK(TownBuildingModels::SelectArchetypeForNativeHouseId(14u) == TownBuildingArchetype::Shop);
    CHECK(TownBuildingModels::SelectArchetypeForNativeHouseId(27u) == TownBuildingArchetype::WalkUpApartment);
    CHECK(TownBuildingModels::SelectArchetypeForNativeHouseId(0u) == TownBuildingArchetype::GlazedLowRiseCommercial);
    CHECK(TownBuildingModels::SelectArchetypeForNativeHouseId(17u) == TownBuildingArchetype::GlazedLowRiseCommercial);
    CHECK(TownBuildingModels::SelectArchetypeForNativeHouseId(39u) == TownBuildingArchetype::Shop);
    CHECK(TownBuildingModels::SelectArchetypeForNativeHouseId(84u) == TownBuildingArchetype::DetachedHome);
    CHECK(TownBuildingModels::SelectArchetypeForNativeHouseId(99u) == TownBuildingArchetype::DetachedHome);
    CHECK(TownBuildingModels::SelectArchetypeForNativeHouseId(100u) == TownBuildingArchetype::DetachedHome);

    // All six archetypes are reachable across vanilla OpenTTD house IDs (0..109) and custom fallback IDs.
    std::set<uint8_t> vanilla_seen;
    for (uint32_t id = 0; id < 110u; ++id) {
        const TownBuildingArchetype a = TownBuildingModels::SelectArchetypeForNativeHouseId(id);
        CHECK(a == TownBuildingModels::SelectArchetypeForNativeHouseId(id));
        vanilla_seen.insert(static_cast<uint8_t>(a));
    }
    CHECK(vanilla_seen.size() == kTownBuildingArchetypeCount);

    std::set<uint8_t> fallback_seen;
    for (uint32_t id = 200u; id < 206u; ++id) {
        fallback_seen.insert(static_cast<uint8_t>(TownBuildingModels::SelectArchetypeForNativeHouseId(id)));
    }
    CHECK(fallback_seen.size() == kTownBuildingArchetypeCount);

    // Footprint (1x1, 2x1, 1x2, 2x2) and construction stage (0..3) scaling compatibility.
    const float tile_cm = TownBuildingModels::kReferenceTileSizeCm;
    for (const TownBuildingArchetype archetype : kAllTownBuildingArchetypes) {
        const TownBuildingBounds bounds = TownBuildingModels::ComputeBounds(TownBuildingModels::BuildMesh(archetype));
        const Vec3f base_size = bounds.Size();

        for (uint8_t footprint = 0; footprint < 4u; ++footprint) {
            const float expected_tiles_x = (footprint & 0x01u) != 0u ? 2.0f : 1.0f;
            const float expected_tiles_y = (footprint & 0x02u) != 0u ? 2.0f : 1.0f;

            float prev_height = 0.0f;
            for (uint8_t stage = 0; stage < 4u; ++stage) {
                const Vec3f scale = TownBuildingModels::ComputeInstanceScale(footprint, stage, tile_cm);
                const float scaled_min_z = bounds.min_point.z * scale.z;
                const float scaled_x = base_size.x * scale.x;
                const float scaled_y = base_size.y * scale.y;
                const float scaled_z = base_size.z * scale.z;

                CHECK(scaled_min_z == Approx(0.0f).margin(1e-3f));
                CHECK(scaled_z > prev_height);
                prev_height = scaled_z;

                // Never overhangs its native footprint tiles at any stage.
                CHECK(scaled_x <= expected_tiles_x * tile_cm * 0.86f);
                CHECK(scaled_y <= expected_tiles_y * tile_cm * 0.86f);

                if (stage == 3u) {
                    // Complete buildings occupy a convincing town-scale share of their native plot.
                    CHECK(scaled_x >= expected_tiles_x * tile_cm * 0.50f);
                    CHECK(scaled_y >= expected_tiles_y * tile_cm * 0.45f);
                }
            }
        }
    }

    // Custom world tile size scales proportionally without breaking footprint/stage ratios.
    const Vec3f half_tile_scale = TownBuildingModels::ComputeInstanceScale(0x03u, 3u, 800.0f);
    CHECK(half_tile_scale.x == Approx(1.0f).margin(1e-4f));
    CHECK(half_tile_scale.y == Approx(1.0f).margin(1e-4f));
    CHECK(half_tile_scale.z == Approx(0.5f).margin(1e-4f));
}

TEST_CASE("TownBuildingModels keeps all 19 Subarctic snow-line pairs consistent and dispatches special town visuals",
          "[presentation_3d][town_buildings]") {
    // Every vanilla OpenTTD Subarctic below-snow / above-snow house pair must select the same archetype.
    constexpr std::array<std::pair<uint32_t, uint32_t>, 19> kSubarcticSnowPairs = {{
        {4u, 5u},    // LARGE_OFFICE_BLOCK_1
        {37u, 38u},  // HOUSES_2 (<=1960, TownOutskirt|TownEdge)
        {44u, 45u},  // FLATS_1
        {46u, 47u},  // HOUSES_2 (pop 16)
        {48u, 49u},  // HOUSES_2 (pop 14)
        {50u, 51u},  // TALL_OFFICE_BLOCK_1 (pop 135)
        {52u, 53u},  // TALL_OFFICE_BLOCK_1 (pop 170)
        {54u, 55u},  // TALL_OFFICE_BLOCK_1 (pop 210)
        {56u, 57u},  // HOUSES_2 (pop 10)
        {58u, 59u},  // SHOPS_AND_OFFICES_1 (pop 25)
        {60u, 61u},  // CHURCH_1
        {62u, 63u},  // HOUSES_2 (pop 17)
        {64u, 65u},  // SHOPS_AND_OFFICES_1 (pop 90)
        {66u, 68u},  // HOTEL_1 1x2 north
        {67u, 69u},  // HOTEL_1 1x2 south
        {70u, 71u},  // SHOPS_AND_OFFICES_1 (pop 105)
        {72u, 73u},  // TALL_OFFICE_BLOCK_1 (pop 190)
        {74u, 76u},  // TALL_OFFICE_BLOCK_1 2x1 north
        {75u, 77u},  // TALL_OFFICE_BLOCK_1 2x1 south
    }};
    for (const auto& [below_snow, above_snow] : kSubarcticSnowPairs) {
        CHECK(TownBuildingModels::SelectArchetypeForNativeHouseId(below_snow) ==
              TownBuildingModels::SelectArchetypeForNativeHouseId(above_snow));
    }
    CHECK(TownBuildingModels::SelectArchetypeForNativeHouseId(37u) == TownBuildingArchetype::DetachedHome);
    CHECK(TownBuildingModels::SelectArchetypeForNativeHouseId(38u) == TownBuildingArchetype::DetachedHome);

    // Special town visual dispatch separates paved fountain (10) from grass parks (11, 12),
    // routes statues (9, 107), and honors OpenTTD stadium/church flags first.
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(20u, true, false) == NativeTownVisualKind::Stadium);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(32u, true, false) == NativeTownVisualKind::Stadium);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(3u, false, true) == NativeTownVisualKind::Church);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(61u, false, true) == NativeTownVisualKind::Church);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(83u, false, true) == NativeTownVisualKind::Church);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(91u, false, true) == NativeTownVisualKind::Church);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(9u, false, false) == NativeTownVisualKind::Statue);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(107u, false, false) == NativeTownVisualKind::Statue);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(10u, false, false) == NativeTownVisualKind::Fountain);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(11u, false, false) == NativeTownVisualKind::Park);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(12u, false, false) == NativeTownVisualKind::Park);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(0u, false, false) == NativeTownVisualKind::OfficeTower);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(1u, false, false) == NativeTownVisualKind::Building);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(2u, false, false) == NativeTownVisualKind::Building);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(27u, false, false) == NativeTownVisualKind::TallFlats);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(39u, false, false) == NativeTownVisualKind::Building);

    // Every Subarctic below-snow / above-snow pair also agrees on top-level visual kind.
    for (const auto& [below_snow, above_snow] : kSubarcticSnowPairs) {
        const bool is_church = (below_snow == 60u);
        CHECK(TownBuildingModels::SelectNativeTownVisualKind(below_snow, false, is_church) ==
              TownBuildingModels::SelectNativeTownVisualKind(above_snow, false, is_church));
    }

    // Leveled foundation elevation matches OpenTTD GetTileMaxZ on flat and sloped tiles.
    CHECK(TownBuildingModels::ComputeLeveledFoundationZ(400.0f, 400.0f, 400.0f, 400.0f) == Approx(400.0f));
    CHECK(TownBuildingModels::ComputeLeveledFoundationZ(200.0f, 400.0f, 200.0f, 200.0f) == Approx(400.0f));
    CHECK(TownBuildingModels::ComputeLeveledFoundationZ(200.0f, 200.0f, 600.0f, 400.0f) == Approx(600.0f));
}

TEST_CASE("Town slope foundations stay inside the house footprint and use subdued stone tint",
          "[presentation_3d][town_buildings][foundations]") {
    const std::array<TownFoundationTileCorners, 1> flat_tiles = {{
        {{{320.0f, 320.0f, 320.0f, 320.0f}}},
    }};
    const TownSlopeFoundation flat = TownBuildingModels::ComputeSlopeFoundation(0u, 320.0f, flat_tiles);
    CHECK(flat.size_z == 0.0f);

    const std::array<TownFoundationTileCorners, 1> slope_tile = {{
        {{{200.0f, 400.0f, 200.0f, 200.0f}}},
    }};
    const TownSlopeFoundation slope = TownBuildingModels::ComputeSlopeFoundation(0u, 400.0f, slope_tile);
    CHECK(slope.size_x == Approx(1248.0f));
    CHECK(slope.size_y == Approx(1248.0f));
    CHECK(slope.size_x < TownBuildingModels::kReferenceTileSizeCm);
    CHECK(slope.size_y < TownBuildingModels::kReferenceTileSizeCm);
    CHECK(slope.center_z == Approx(290.0f));
    CHECK(slope.size_z == Approx(220.0f));
    CHECK(slope.center_z + slope.size_z * 0.5f == Approx(400.0f));
    CHECK(slope.color.x < 0.50f);
    CHECK(slope.color.y < 0.50f);
    CHECK(slope.color.z < 0.50f);

    const std::array<TownFoundationTileCorners, 2> two_by_one_tiles = {{
        {{{100.0f, 200.0f, 100.0f, 100.0f}}},
        {{{150.0f, 190.0f, 150.0f, 150.0f}}},
    }};
    const TownSlopeFoundation two_by_one = TownBuildingModels::ComputeSlopeFoundation(
        0x01u, 200.0f, two_by_one_tiles);
    const TownSlopeFoundation two_by_one_repeat = TownBuildingModels::ComputeSlopeFoundation(
        0x01u, 200.0f, two_by_one_tiles);
    CHECK(two_by_one.size_x == Approx(2496.0f));
    CHECK(two_by_one.size_y == Approx(1248.0f));
    CHECK(two_by_one.center_z == Approx(140.0f));
    CHECK(two_by_one.size_z == Approx(120.0f));
    CHECK(two_by_one.center_z + two_by_one.size_z * 0.5f == Approx(200.0f));
    CHECK(two_by_one.center_z == two_by_one_repeat.center_z);
    CHECK(two_by_one.size_x == two_by_one_repeat.size_x);
    CHECK(two_by_one.size_z == two_by_one_repeat.size_z);

    const std::array<TownFoundationTileCorners, 2> two_by_one_with_high_continuation = {{
        {{{100.0f, 200.0f, 100.0f, 100.0f}}},
        {{{150.0f, 250.0f, 150.0f, 150.0f}}},
    }};
    CHECK(TownBuildingModels::ComputeSlopeFoundation(0x01u, 200.0f,
        two_by_one_with_high_continuation).size_z == 0.0f);

    const std::array<TownFoundationTileCorners, 4> two_by_two_tiles = {{
        {{{300.0f, 350.0f, 300.0f, 300.0f}}},
        {{{250.0f, 325.0f, 250.0f, 300.0f}}},
        {{{200.0f, 300.0f, 180.0f, 250.0f}}},
        {{{150.0f, 300.0f, 150.0f, 180.0f}}},
    }};
    const TownSlopeFoundation two_by_two = TownBuildingModels::ComputeSlopeFoundation(
        0x03u, 350.0f, two_by_two_tiles);
    CHECK(two_by_two.size_x == Approx(2496.0f));
    CHECK(two_by_two.size_y == Approx(2496.0f));
    CHECK(two_by_two.center_z == Approx(240.0f));
    CHECK(two_by_two.size_z == Approx(220.0f));
    CHECK(two_by_two.center_z + two_by_two.size_z * 0.5f == Approx(350.0f));

    const std::array<TownFoundationTileCorners, 4> two_by_two_high_continuation = {{
        {{{300.0f, 350.0f, 300.0f, 300.0f}}},
        {{{250.0f, 351.0f, 250.0f, 300.0f}}},
        {{{200.0f, 300.0f, 180.0f, 250.0f}}},
        {{{150.0f, 300.0f, 150.0f, 180.0f}}},
    }};
    CHECK(TownBuildingModels::ComputeSlopeFoundation(0x03u, 350.0f,
        two_by_two_high_continuation).size_z == 0.0f);

    // Missing native footprint tiles suppress the skirt instead of emitting a partial box.
    CHECK(TownBuildingModels::ComputeSlopeFoundation(0x03u, 350.0f,
        std::span<const TownFoundationTileCorners>(two_by_two_tiles.data(), 3u)).size_z == 0.0f);

    const TownSlopeFoundation scaled = TownBuildingModels::ComputeSlopeFoundation(
        0u, 400.0f, slope_tile, 800.0f);
    CHECK(scaled.size_x == Approx(624.0f));
    CHECK(scaled.size_y == Approx(624.0f));
}

TEST_CASE("Every original vanilla OpenTTD HouseID 0..109 dispatches to its expected visual category",
          "[presentation_3d][town_buildings]") {
    using K = NativeTownVisualKind;
    using A = TownBuildingArchetype;
    struct ExpectedVanillaHouseDispatch {
        uint32_t house_id;
        bool is_stadium;
        bool is_church;
        NativeTownVisualKind kind;
        TownBuildingArchetype archetype;
    };

    // Exhaustive table for _original_house_specs[0..109] (third_party/openttd/src/table/town_land.h).
    constexpr std::array<ExpectedVanillaHouseDispatch, 110> kExpected = {{
        {  0u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 (Temperate)
        {  1u, false, false, K::Building,    A::GlazedLowRiseCommercial}, // OFFICE_BLOCK_1 (Temperate)
        {  2u, false, false, K::Building,    A::WalkUpApartment},         // SMALL_BLOCK_OF_FLATS_1 (Temperate)
        {  3u, false, true,  K::Church,      A::Manor},                   // CHURCH_1 (Temperate)
        {  4u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // LARGE_OFFICE_BLOCK_1 (Below snow)
        {  5u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // LARGE_OFFICE_BLOCK_1 (Above snow)
        {  6u, false, false, K::Building,    A::Terrace},                 // TOWN_HOUSES_1
        {  7u, false, false, K::Building,    A::Manor},                   // HOTEL_1 1x2 north
        {  8u, false, false, K::Building,    A::Manor},                   // HOTEL_1 1x2 south
        {  9u, false, false, K::Statue,      A::Manor},                   // STATUE_1
        { 10u, false, false, K::Fountain,    A::Manor},                   // FOUNTAIN_1
        { 11u, false, false, K::Park,        A::Manor},                   // PARK_1 (pond)
        { 12u, false, false, K::Park,        A::Manor},                   // PARK_1 (alley)
        { 13u, false, false, K::Building,    A::GlazedLowRiseCommercial}, // OFFICE_BLOCK_2
        { 14u, false, false, K::Building,    A::Shop},                    // SHOPS_AND_OFFICES_1
        { 15u, false, false, K::Building,    A::Shop},                    // SHOPS_AND_OFFICES_1
        { 16u, false, false, K::Building,    A::Shop},                    // SHOPS_AND_OFFICES_1
        { 17u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // MODERN_OFFICE_BUILDING_1
        { 18u, false, false, K::Building,    A::Shop},                    // WAREHOUSE_1
        { 19u, false, false, K::Building,    A::GlazedLowRiseCommercial}, // OFFICE_BLOCK_3
        { 20u, true,  false, K::Stadium,     A::GlazedLowRiseCommercial}, // STADIUM_1 2x2 north
        { 21u, false, false, K::Building,    A::GlazedLowRiseCommercial}, // STADIUM_1 cont
        { 22u, false, false, K::Building,    A::GlazedLowRiseCommercial}, // STADIUM_1 cont
        { 23u, false, false, K::Building,    A::GlazedLowRiseCommercial}, // STADIUM_1 cont
        { 24u, false, false, K::Building,    A::Terrace},                 // OLD_HOUSES_1
        { 25u, false, false, K::Building,    A::DetachedHome},            // COTTAGES_1
        { 26u, false, false, K::Building,    A::DetachedHome},            // HOUSES_1
        { 27u, false, false, K::TallFlats,   A::WalkUpApartment},         // FLATS_1 (Temperate, pop 100)
        { 28u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_2
        { 29u, false, false, K::Building,    A::Shop},                    // SHOPS_AND_OFFICES_2
        { 30u, false, false, K::Building,    A::Shop},                    // SHOPS_AND_OFFICES_3
        { 31u, false, false, K::Building,    A::Manor},                   // THEATER_1
        { 32u, true,  false, K::Stadium,     A::GlazedLowRiseCommercial}, // STADIUM_2 2x2 north
        { 33u, false, false, K::Building,    A::GlazedLowRiseCommercial}, // STADIUM_2 cont
        { 34u, false, false, K::Building,    A::GlazedLowRiseCommercial}, // STADIUM_2 cont
        { 35u, false, false, K::Building,    A::GlazedLowRiseCommercial}, // STADIUM_2 cont
        { 36u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // OFFICES_1 (2000+, sz 100)
        { 37u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 (Subarctic below snow)
        { 38u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 (Subarctic above snow)
        { 39u, false, false, K::Building,    A::Shop},                    // CINEMA_1
        { 40u, false, false, K::Building,    A::Shop},                    // SHOPPING_MALL_1 2x2 north
        { 41u, false, false, K::Building,    A::Shop},                    // SHOPPING_MALL_1 cont
        { 42u, false, false, K::Building,    A::Shop},                    // SHOPPING_MALL_1 cont
        { 43u, false, false, K::Building,    A::Shop},                    // SHOPPING_MALL_1 cont
        { 44u, false, false, K::TallFlats,   A::WalkUpApartment},         // FLATS_1 (Subarctic below snow, pop 80)
        { 45u, false, false, K::TallFlats,   A::WalkUpApartment},         // FLATS_1 (Subarctic above snow, pop 80)
        { 46u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 (Subarctic below snow)
        { 47u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 (Subarctic above snow)
        { 48u, false, false, K::Building,    A::Terrace},                 // HOUSES_2 (Subarctic below snow)
        { 49u, false, false, K::Building,    A::Terrace},                 // HOUSES_2 (Subarctic above snow)
        { 50u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 (Subarctic below/Subtropic)
        { 51u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 (Subarctic above)
        { 52u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 (Subarctic below)
        { 53u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 (Subarctic above)
        { 54u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 (Subarctic below/Subtropic)
        { 55u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 (Subarctic above)
        { 56u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 (Subarctic below)
        { 57u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 (Subarctic above)
        { 58u, false, false, K::Building,    A::Shop},                    // SHOPS_AND_OFFICES_1 (Subarctic below)
        { 59u, false, false, K::Building,    A::Shop},                    // SHOPS_AND_OFFICES_1 (Subarctic above)
        { 60u, false, true,  K::Church,      A::Manor},                   // CHURCH_1 (Subarctic below)
        { 61u, false, true,  K::Church,      A::Manor},                   // CHURCH_1 (Subarctic above)
        { 62u, false, false, K::Building,    A::Terrace},                 // HOUSES_2 (Subarctic below)
        { 63u, false, false, K::Building,    A::Terrace},                 // HOUSES_2 (Subarctic above)
        { 64u, false, false, K::Building,    A::Shop},                    // SHOPS_AND_OFFICES_1 (Subarctic below)
        { 65u, false, false, K::Building,    A::Shop},                    // SHOPS_AND_OFFICES_1 (Subarctic above)
        { 66u, false, false, K::Building,    A::Manor},                   // HOTEL_1 1x2 north (Subarctic below)
        { 67u, false, false, K::Building,    A::Manor},                   // HOTEL_1 1x2 south (Subarctic below)
        { 68u, false, false, K::Building,    A::Manor},                   // HOTEL_1 1x2 north (Subarctic above)
        { 69u, false, false, K::Building,    A::Manor},                   // HOTEL_1 1x2 south (Subarctic above)
        { 70u, false, false, K::Building,    A::Shop},                    // SHOPS_AND_OFFICES_1 (Subarctic below/Subtropic)
        { 71u, false, false, K::Building,    A::Shop},                    // SHOPS_AND_OFFICES_1 (Subarctic above)
        { 72u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 (Subarctic below)
        { 73u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 (Subarctic above)
        { 74u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 2x1 north (Subarctic below)
        { 75u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 2x1 south (Subarctic below)
        { 76u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 2x1 north (Subarctic above)
        { 77u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 2x1 south (Subarctic above)
        { 78u, false, false, K::Building,    A::Terrace},                 // HOUSES_2 (Subtropic)
        { 79u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 (Subtropic)
        { 80u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 (Subtropic)
        { 81u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 (Subtropic)
        { 82u, false, false, K::Building,    A::WalkUpApartment},         // FLATS_1 (Subtropic, pop 45)
        { 83u, false, true,  K::Church,      A::Manor},                   // CHURCH_1 (Subtropic)
        { 84u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 (Subtropic)
        { 85u, false, false, K::TallFlats,   A::WalkUpApartment},         // FLATS_1 (Subtropic, pop 90)
        { 86u, false, false, K::TallFlats,   A::WalkUpApartment},         // FLATS_1 (Subtropic, pop 120)
        { 87u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 2x1 north (Subtropic)
        { 88u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 2x1 south (Subtropic)
        { 89u, false, false, K::TallFlats,   A::WalkUpApartment},         // FLATS_1 (Subtropic, pop 80)
        { 90u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 (Subtropic)
        { 91u, false, true,  K::Church,      A::Manor},                   // CHURCH_1 (Toyland)
        { 92u, false, false, K::Building,    A::Terrace},                 // HOUSES_2 (Toyland)
        { 93u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 (Toyland)
        { 94u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 (Toyland)
        { 95u, false, false, K::Building,    A::Terrace},                 // HOUSES_2 (Toyland)
        { 96u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 (Toyland)
        { 97u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 (Toyland)
        { 98u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 (Toyland)
        { 99u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 1x2 north (Toyland)
        {100u, false, false, K::Building,    A::DetachedHome},            // HOUSES_2 1x2 south (Toyland)
        {101u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 (Toyland)
        {102u, false, false, K::Building,    A::DetachedHome},            // IGLOO_1 (Toyland)
        {103u, false, false, K::Building,    A::DetachedHome},            // TEPEES_1 (Toyland)
        {104u, false, false, K::Building,    A::Shop},                    // SHOPS_AND_OFFICES_1 (Toyland)
        {105u, false, false, K::Building,    A::Shop},                    // SHOPS_AND_OFFICES_1 (Toyland)
        {106u, false, false, K::OfficeTower, A::GlazedLowRiseCommercial}, // TALL_OFFICE_BLOCK_1 (Toyland)
        {107u, false, false, K::Statue,      A::Manor},                   // STATUE_1 (Toyland)
        {108u, false, false, K::Building,    A::DetachedHome},            // TEAPOT_HOUSE_1 (Toyland)
        {109u, false, false, K::Building,    A::DetachedHome},            // PIGGY_BANK_1 (Toyland)
    }};

    std::set<uint8_t> kinds_seen;
    std::set<uint8_t> building_archetypes_seen;
    for (uint32_t id = 0; id < 110u; ++id) {
        const auto& exp = kExpected[id];
        REQUIRE(exp.house_id == id);
        const NativeTownVisualKind kind =
            TownBuildingModels::SelectNativeTownVisualKind(id, exp.is_stadium, exp.is_church);
        const TownBuildingArchetype arch =
            TownBuildingModels::SelectArchetypeForNativeHouseId(id);
        INFO("HouseID=" << id);
        CHECK(kind == exp.kind);
        CHECK(arch == exp.archetype);
        kinds_seen.insert(static_cast<uint8_t>(kind));
        if (kind == K::Building) {
            building_archetypes_seen.insert(static_cast<uint8_t>(arch));
        }
    }

    // All 8 top-level visual kinds and all 6 general building archetypes are reachable.
    CHECK(kinds_seen.size() == 8u);
    CHECK(building_archetypes_seen.size() == kTownBuildingArchetypeCount);

    // Custom / NewGRF IDs (>= 110) still respect stadium/church flags and otherwise fall back to Building.
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(110u, true, false) == K::Stadium);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(110u, false, true) == K::Church);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(110u, false, false) == K::Building);
}

TEST_CASE("TownBuildingModels matches OpenTTD _town_draw_tile_data building visibility across all 110 HouseIDs, 4 stages, and 4 tile variants",
          "[presentation_3d][town_buildings]") {
    // Bit (variant * 4 + stage) is 1 iff _town_draw_tile_data[id << 4 | variant << 2 | stage].building.sprite != 0
    // in third_party/openttd/src/table/town_land.h (OpenTTD 16.0-RC2).
    constexpr std::array<uint16_t, 110> kExpectedVisibleMask = {
        0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xCCCCu, //   0..  9
        0xCCCCu, 0xEEEEu, 0xEEEEu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, //  10.. 19
        0xEEEEu, 0xEEEEu, 0xEEEEu, 0xEEEEu, 0xFFFFu, 0xEEEEu, 0xFFFCu, 0xFFEEu, 0xFFFFu, 0xEEEEu, //  20.. 29
        0xFFFFu, 0xEEEEu, 0xEEEEu, 0xEEEEu, 0xEEEEu, 0xEEEEu, 0xEEEEu, 0xEEEEu, 0xEEEEu, 0xEEEEu, //  30.. 39
        0xFFFFu, 0xCCCCu, 0xCCCCu, 0x0000u, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, //  40.. 49
        0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xEEEEu, 0xEEEEu, //  50.. 59
        0xEEEEu, 0xEEEEu, 0xFFFFu, 0xFFFFu, 0xEEEEu, 0xEEEEu, 0xEEEEu, 0xEEEEu, 0xEEEEu, 0xEEEEu, //  60.. 69
        0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, //  70.. 79
        0xFFFFu, 0xEEEEu, 0xFFFFu, 0xEEEEu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, //  80.. 89
        0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, //  90.. 99
        0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xEEEEu, 0xFFFFu, 0xEEEEu, // 100..109
    };

    size_t stage0_always_absent = 0u;
    size_t stage1_always_absent = 0u;
    size_t stage2_always_absent = 0u;
    size_t stage3_always_absent = 0u;

    for (uint32_t id = 0u; id < 110u; ++id) {
        const uint16_t mask = kExpectedVisibleMask[id];
        for (uint8_t stage = 0u; stage < 4u; ++stage) {
            bool any_variant_visible = false;
            for (uint8_t variant = 0u; variant < 4u; ++variant) {
                const bool expected = ((mask >> (variant * 4u + stage)) & 0x01u) != 0u;
                any_variant_visible = any_variant_visible || expected;
                INFO("HouseID=" << id << " stage=" << static_cast<int>(stage) << " variant=" << static_cast<int>(variant));
                CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(id, stage, variant) == expected);
            }
            INFO("HouseID=" << id << " stage=" << static_cast<int>(stage) << " (any-variant)");
            CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(id, stage) == any_variant_visible);
            if (!any_variant_visible) {
                if (stage == 0u) ++stage0_always_absent;
                else if (stage == 1u) ++stage1_always_absent;
                else if (stage == 2u) ++stage2_always_absent;
                else ++stage3_always_absent;
            }
        }
    }

    // Verified counts of unconditionally absent building sprites across all 4 variants.
    CHECK(stage0_always_absent == 36u);
    CHECK(stage1_always_absent == 5u);
    CHECK(stage2_always_absent == 1u);
    CHECK(stage3_always_absent == 1u);

    // Explicit absent-sprite regression checks for special town objects and notable buildings.
    // Statue (9) and Fountain (10): absent at stages 0 and 1, visible at stages 2 and 3.
    CHECK_FALSE(TownBuildingModels::HasVisibleBuildingGeometryAtStage(9u, 0u));
    CHECK_FALSE(TownBuildingModels::HasVisibleBuildingGeometryAtStage(9u, 1u));
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(9u, 2u));
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(9u, 3u));
    CHECK_FALSE(TownBuildingModels::HasVisibleBuildingGeometryAtStage(10u, 0u));
    CHECK_FALSE(TownBuildingModels::HasVisibleBuildingGeometryAtStage(10u, 1u));
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(10u, 2u));
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(10u, 3u));

    // Parks (11, 12), Stadiums (20, 32), Toyland Statue (107), and Subarctic/Subtropic Churches (60, 61, 83): absent at stage 0 only.
    for (const uint32_t id : {11u, 12u, 20u, 32u, 60u, 61u, 83u, 107u}) {
        CHECK_FALSE(TownBuildingModels::HasVisibleBuildingGeometryAtStage(id, 0u));
        CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(id, 1u));
        CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(id, 3u));
    }
    // Temperate Church (3) and Toyland Church (91) have visible sprites even at stage 0.
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(3u, 0u));
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(91u, 0u));

    // Variant-dependent absent-sprite cases: ID 26 (HOUSES_1) and ID 27 (FLATS_1).
    CHECK_FALSE(TownBuildingModels::HasVisibleBuildingGeometryAtStage(26u, 0u, 0u));
    CHECK_FALSE(TownBuildingModels::HasVisibleBuildingGeometryAtStage(26u, 1u, 0u));
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(26u, 2u, 0u));
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(26u, 0u, 1u));
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(26u, 1u, 2u));
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(26u, 0u));

    CHECK_FALSE(TownBuildingModels::HasVisibleBuildingGeometryAtStage(27u, 0u, 0u));
    CHECK_FALSE(TownBuildingModels::HasVisibleBuildingGeometryAtStage(27u, 0u, 1u));
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(27u, 0u, 2u));
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(27u, 0u, 3u));
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(27u, 1u, 0u));
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(27u, 0u));

    // Shopping Mall north tile (40) is visible at all stages; continuation tiles 41/42 absent at 0..1; SE tile 43 absent at 0..3.
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(40u, 0u));
    CHECK_FALSE(TownBuildingModels::HasVisibleBuildingGeometryAtStage(41u, 1u));
    CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(41u, 2u));
    CHECK_FALSE(TownBuildingModels::HasVisibleBuildingGeometryAtStage(43u, 3u));

    // OpenTTD TileHash2Bit parity spot checks.
    CHECK(TownBuildingModels::ComputeNativeTileVariant2Bit(0u, 0u) == 0u);
    CHECK(TownBuildingModels::ComputeNativeTileVariant2Bit(1u, 0u) == 1u);
    CHECK(TownBuildingModels::ComputeNativeTileVariant2Bit(4u, 0u) == 1u);
    CHECK(TownBuildingModels::ComputeNativeTileVariant2Bit(0u, 4u) == 3u);

    // Custom / NewGRF IDs (>= 110) deterministically remain visible at every stage and variant.
    for (const uint32_t custom_id : {110u, 111u, 255u, 4095u}) {
        for (uint8_t stage = 0u; stage < 4u; ++stage) {
            CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(custom_id, stage));
            for (uint8_t variant = 0u; variant < 4u; ++variant) {
                CHECK(TownBuildingModels::HasVisibleBuildingGeometryAtStage(custom_id, stage, variant));
            }
        }
    }
}
