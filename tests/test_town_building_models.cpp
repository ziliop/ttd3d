#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/TownBuildingModels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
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
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(0u, false, false) == NativeTownVisualKind::Building);
    CHECK(TownBuildingModels::SelectNativeTownVisualKind(39u, false, false) == NativeTownVisualKind::Building);

    // Leveled foundation elevation matches OpenTTD GetTileMaxZ on flat and sloped tiles.
    CHECK(TownBuildingModels::ComputeLeveledFoundationZ(400.0f, 400.0f, 400.0f, 400.0f) == Approx(400.0f));
    CHECK(TownBuildingModels::ComputeLeveledFoundationZ(200.0f, 400.0f, 200.0f, 200.0f) == Approx(400.0f));
    CHECK(TownBuildingModels::ComputeLeveledFoundationZ(200.0f, 200.0f, 600.0f, 400.0f) == Approx(600.0f));
}
