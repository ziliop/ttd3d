#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/ProceduralModels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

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
    MeshBounds b{};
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

void VerifyIndustryMeshIntegrity(const MeshData& mesh) {
    REQUIRE(mesh.IsValid());
    REQUIRE_FALSE(mesh.positions.empty());
    REQUIRE_FALSE(mesh.indices.empty());
    REQUIRE((mesh.indices.size() % 3u) == 0u);
    REQUIRE(mesh.colors.size() == mesh.positions.size());
    REQUIRE(mesh.uvs.size() == mesh.positions.size());

    // Keep triangle budgets modest for instanced static meshes.
    const size_t tri_count = mesh.indices.size() / 3u;
    CHECK(tri_count < 3000u);

    for (size_t i = 0; i < mesh.positions.size(); ++i) {
        const Vec3f& p = mesh.positions[i];
        const Vec3f& n = mesh.normals[i];
        const Vec2f& uv = mesh.uvs[i];
        const Vec3f& c = mesh.colors[i];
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

    // Verify every triangle is non-degenerate and front-facing in UE5 left-handed Z-up.
    for (size_t i = 0; i < mesh.indices.size(); i += 3u) {
        const uint32_t i0 = mesh.indices[i + 0u];
        const uint32_t i1 = mesh.indices[i + 1u];
        const uint32_t i2 = mesh.indices[i + 2u];
        const Vec3f& a = mesh.positions[i0];
        const Vec3f& b = mesh.positions[i1];
        const Vec3f& c = mesh.positions[i2];
        const Vec3f cross = Vec3f::Cross(c - a, b - a);
        const float area_twice = cross.Length();
        REQUIRE(area_twice > 1e-4f);

        const Vec3f avg_n = (mesh.normals[i0] + mesh.normals[i1] + mesh.normals[i2]).Normalized();
        const float dot = cross.x * avg_n.x + cross.y * avg_n.y + cross.z * avg_n.z;
        CHECK(dot > 0.0f);
    }

    // Bounded footprint and deterministic ground contact.
    const MeshBounds bounds = ComputeBounds(mesh);
    CHECK(bounds.min_z == Approx(0.0f).margin(1e-3f));
    CHECK(bounds.max_z > 300.0f);
    CHECK(bounds.max_z < 850.0f);
    CHECK(bounds.min_x > -600.0f);
    CHECK(bounds.max_x < 600.0f);
    CHECK(bounds.min_y > -450.0f);
    CHECK(bounds.max_y < 520.0f);
}

void VerifyDeterministic(uint8_t cargo_slot) {
    const MeshData a = ProceduralModels::BuildIndustryMesh(cargo_slot);
    const MeshData b = ProceduralModels::BuildIndustryMesh(cargo_slot);
    REQUIRE(a.positions.size() == b.positions.size());
    REQUIRE(a.indices.size() == b.indices.size());
    for (size_t i = 0; i < a.positions.size(); ++i) {
        REQUIRE(a.positions[i].x == b.positions[i].x);
        REQUIRE(a.positions[i].y == b.positions[i].y);
        REQUIRE(a.positions[i].z == b.positions[i].z);
        REQUIRE(a.normals[i].x == b.normals[i].x);
        REQUIRE(a.normals[i].y == b.normals[i].y);
        REQUIRE(a.normals[i].z == b.normals[i].z);
        REQUIRE(a.colors[i].x == b.colors[i].x);
        REQUIRE(a.colors[i].y == b.colors[i].y);
        REQUIRE(a.colors[i].z == b.colors[i].z);
    }
    for (size_t i = 0; i < a.indices.size(); ++i) {
        REQUIRE(a.indices[i] == b.indices[i]);
    }
}

}  // namespace

TEST_CASE("All six vanilla industry families have valid, wound, grounded, bounded, deterministic geometry",
          "[presentation_3d][models][industry][vanilla_industry]") {
    constexpr std::array<uint8_t, 7> kSelectors = {1u, 8u, 7u, 6u, 9u, 2u, 5u};
    for (uint8_t selector : kSelectors) {
        const MeshData mesh = ProceduralModels::BuildIndustryMesh(selector);
        VerifyIndustryMeshIntegrity(mesh);
        VerifyDeterministic(selector);
    }

    // Legacy fallback semantics: unmapped selectors fall through to the factory family (5).
    const MeshData factory = ProceduralModels::BuildIndustryMesh(5u);
    const MeshData fallback = ProceduralModels::BuildIndustryMesh(42u);
    REQUIRE(factory.positions.size() == fallback.positions.size());
    REQUIRE(factory.indices.size() == fallback.indices.size());
}

TEST_CASE("Vanilla industry families exhibit distinctive structural silhouettes",
          "[presentation_3d][models][industry][vanilla_industry]") {
    SECTION("Mine family (1 coal / 8 ore) has open braced headframe, elevated wheel, grounded conveyor, and ore color distinction") {
        const MeshData coal = ProceduralModels::BuildIndustryMesh(1u);
        const MeshData ore = ProceduralModels::BuildIndustryMesh(8u);
        const MeshBounds b = ComputeBounds(coal);
        CHECK(b.max_z > 740.0f);

        // Diagonal bracing / inclined backstay normals exist in the headframe region.
        size_t diagonal_verts = 0u;
        for (size_t i = 0; i < coal.positions.size(); ++i) {
            const Vec3f& p = coal.positions[i];
            const Vec3f& n = coal.normals[i];
            if (p.x > 0.0f && p.x < 260.0f && p.y < -60.0f && p.z > 200.0f && p.z < 670.0f &&
                std::abs(n.z) > 0.25f && std::abs(n.z) < 0.90f) {
                ++diagonal_verts;
            }
        }
        CHECK(diagonal_verts > 40u);

        // Conveyor trestle supports reach ground level around x in [250, 520], y near -10.
        const bool has_grounded_conveyor_support = std::any_of(
            coal.positions.begin(), coal.positions.end(),
            [](const Vec3f& p) { return p.x > 260.0f && p.x < 520.0f && std::abs(p.y + 10.0f) < 50.0f && p.z < 1.0f; });
        CHECK(has_grounded_conveyor_support);

        // Coal (1) and iron ore (8) share geometry layout but differ in stockpile coloration.
        REQUIRE(coal.positions.size() == ore.positions.size());
        size_t color_diffs = 0u;
        for (size_t i = 0; i < coal.colors.size(); ++i) {
            if (std::abs(coal.colors[i].x - ore.colors[i].x) > 0.1f) {
                ++color_diffs;
            }
        }
        CHECK(color_diffs > 50u);
    }

    SECTION("Power station (2) has actual waisted hyperboloid cooling towers and grounded substation gantry") {
        const MeshData power = ProceduralModels::BuildIndustryMesh(2u);

        // Measure outer radius of the cooling tower centered at (200, 150) at base, waist, and top rim.
        auto max_radius_in_band = [&](float z_min, float z_max) {
            float max_r = 0.0f;
            for (const Vec3f& p : power.positions) {
                if (p.z >= z_min && p.z <= z_max && p.x > 40.0f && p.y > 0.0f) {
                    const float dx = p.x - 200.0f;
                    const float dy = p.y - 150.0f;
                    max_r = std::max(max_r, std::sqrt(dx * dx + dy * dy));
                }
            }
            return max_r;
        };
        const float r_base = max_radius_in_band(0.0f, 30.0f);
        const float r_waist = max_radius_in_band(295.0f, 320.0f);
        const float r_top = max_radius_in_band(435.0f, 455.0f);
        CHECK(r_base > 130.0f);
        CHECK(r_waist < r_base - 45.0f);
        CHECK(r_top > r_waist + 15.0f);

        // Substation gantry masts at y near 300 are grounded at z == 0.
        const bool has_grounded_gantry = std::any_of(
            power.positions.begin(), power.positions.end(),
            [](const Vec3f& p) { return p.x < -100.0f && p.y > 290.0f && p.z < 1.0f; });
        CHECK(has_grounded_gantry);
    }

    SECTION("Farm (6) has two-slope gambrel barn roof, domed silo, and implement shed") {
        const MeshData farm = ProceduralModels::BuildIndustryMesh(6u);
        const MeshBounds b = ComputeBounds(farm);
        CHECK(b.max_z > 540.0f);

        // Verify two distinct pitched roof slope angles on the barn (-420 < x < 100, z > 280).
        bool has_steep_lower_slope = false;
        bool has_shallow_upper_slope = false;
        for (size_t i = 0; i < farm.positions.size(); ++i) {
            const Vec3f& p = farm.positions[i];
            const Vec3f& n = farm.normals[i];
            if (p.x > -420.0f && p.x < 100.0f && p.z > 280.0f && p.z < 430.0f && std::abs(n.x) < 0.05f && n.z > 0.1f) {
                if (std::abs(n.y) > 0.65f) {
                    has_steep_lower_slope = true;
                } else if (std::abs(n.y) > 0.25f && std::abs(n.y) < 0.60f) {
                    has_shallow_upper_slope = true;
                }
            }
        }
        CHECK(has_steep_lower_slope);
        CHECK(has_shallow_upper_slope);
    }

    SECTION("Sawmill (7) has grounded lumber yard on +Y, log yard on -Y, and sawdust burner") {
        const MeshData sawmill = ProceduralModels::BuildIndustryMesh(7u);
        const bool has_grounded_lumber_skids = std::any_of(
            sawmill.positions.begin(), sawmill.positions.end(),
            [](const Vec3f& p) { return p.x < 100.0f && p.y > 170.0f && p.z < 1.0f; });
        const bool has_grounded_log_skids = std::any_of(
            sawmill.positions.begin(), sawmill.positions.end(),
            [](const Vec3f& p) { return p.x > 180.0f && p.y < -100.0f && p.z < 1.0f; });
        CHECK(has_grounded_lumber_skids);
        CHECK(has_grounded_log_skids);
    }

    SECTION("Steel mill (9) has sculpted blast furnace bosh/shaft, domed stoves, and monitor-roofed rolling hall") {
        const MeshData steel = ProceduralModels::BuildIndustryMesh(9u);
        const MeshBounds b = ComputeBounds(steel);
        CHECK(b.max_z > 540.0f);

        // Blast furnace around (220, -120) tapers from bosh (z ~ 125) to upper shaft (z ~ 415).
        auto max_furnace_r = [&](float z_min, float z_max) {
            float max_r = 0.0f;
            for (const Vec3f& p : steel.positions) {
                if (p.z >= z_min && p.z <= z_max && p.x > 90.0f && p.y < 10.0f) {
                    const float dx = p.x - 220.0f;
                    const float dy = p.y + 120.0f;
                    const float r = std::sqrt(dx * dx + dy * dy);
                    if (r < 130.0f) {
                        max_r = std::max(max_r, r);
                    }
                }
            }
            return max_r;
        };
        CHECK(max_furnace_r(110.0f, 140.0f) > max_furnace_r(400.0f, 430.0f) + 25.0f);
    }

    SECTION("Factory (5) has grounded clerestory rooflight monitors, loading dock, and service pipe rack") {
        const MeshData factory = ProceduralModels::BuildIndustryMesh(5u);
        const MeshBounds b = ComputeBounds(factory);
        CHECK(b.max_z > 700.0f);

        // Rooflight monitor superstructure bridges between main roof (z ~ 450) and skylight top (z ~ 557).
        const bool has_monitor_curb = std::any_of(
            factory.positions.begin(), factory.positions.end(),
            [](const Vec3f& p) { return std::abs(p.x + 240.0f) < 40.0f && std::abs(p.y) < 155.0f && p.z > 460.0f && p.z < 535.0f; });
        CHECK(has_monitor_curb);

        // Grounded exterior service pipe-rack stanchions on +Y side.
        const bool has_grounded_pipe_rack = std::any_of(
            factory.positions.begin(), factory.positions.end(),
            [](const Vec3f& p) { return p.y > 265.0f && p.z < 1.0f; });
        CHECK(has_grounded_pipe_rack);
    }
}

TEST_CASE("Power station cooling tower outer rim and inner throat share continuous seam edges",
          "[presentation_3d][models][industry][vanilla_industry]") {
    const MeshData power = ProceduralModels::BuildIndustryMesh(2u);

    struct DirectedEdge {
        Vec3f a;
        Vec3f b;
    };

    auto near_pos = [](const Vec3f& u, const Vec3f& v) {
        const Vec3f d = u - v;
        return d.Length() < 1e-3f;
    };

    // Both twin cooling towers centered at (200, -150) and (200, +150) meet their inner throat
    // along the circular top rim (r = 88, z = 452). Verify matching tessellation and exact
    // 1-to-1 opposite-direction seam edge continuity with no mismatched chords or T-junctions.
    for (float ty : {-150.0f, 150.0f}) {
        auto radial_dist = [ty](const Vec3f& p) {
            const float dx = p.x - 200.0f;
            const float dy = p.y - ty;
            return std::sqrt(dx * dx + dy * dy);
        };
        auto on_rim_seam = [&](const Vec3f& p) {
            return std::abs(p.z - 452.0f) < 0.5f && std::abs(radial_dist(p) - 88.0f) < 0.5f;
        };

        std::vector<DirectedEdge> outer_rim_edges;
        std::vector<DirectedEdge> inner_throat_edges;

        for (size_t i = 0; i < power.indices.size(); i += 3u) {
            const std::array<Vec3f, 3> v = {
                power.positions[power.indices[i + 0u]],
                power.positions[power.indices[i + 1u]],
                power.positions[power.indices[i + 2u]],
            };
            for (int e = 0; e < 3; ++e) {
                const Vec3f& a = v[e];
                const Vec3f& b = v[(e + 1) % 3];
                const Vec3f& opp = v[(e + 2) % 3];
                if (!on_rim_seam(a) || !on_rim_seam(b) || (b - a).Length() < 1e-3f) {
                    continue;
                }
                const float opp_r = radial_dist(opp);
                if (opp_r > 89.0f) {
                    outer_rim_edges.push_back({a, b});
                } else if (opp_r < 87.0f && opp.z < 440.0f) {
                    inner_throat_edges.push_back({a, b});
                }
            }
        }

        REQUIRE(outer_rim_edges.size() >= 12u);
        REQUIRE(outer_rim_edges.size() == inner_throat_edges.size());

        std::vector<bool> matched_inner(inner_throat_edges.size(), false);
        for (const DirectedEdge& outer : outer_rim_edges) {
            bool found = false;
            for (size_t j = 0; j < inner_throat_edges.size(); ++j) {
                if (!matched_inner[j] &&
                    near_pos(outer.a, inner_throat_edges[j].b) &&
                    near_pos(outer.b, inner_throat_edges[j].a)) {
                    matched_inner[j] = true;
                    found = true;
                    break;
                }
            }
            CHECK(found);
        }
        for (bool matched : matched_inner) {
            CHECK(matched);
        }
    }
}
