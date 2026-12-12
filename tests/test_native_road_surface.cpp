#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeRoadSurface.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

using Catch::Approx;
using namespace ttd3d::presentation;

namespace {

void CheckMeshValidityAndBounds(const MeshData& mesh, const NativeRoadTileInput& tile) {
    REQUIRE(mesh.IsValid());
    REQUIRE(!mesh.positions.empty());
    REQUIRE(!mesh.indices.empty());
    REQUIRE(mesh.colors.size() == mesh.positions.size());

    const float min_x = static_cast<float>(tile.tile_x) * tile.tile_size_cm - 1e-2f;
    const float max_x = static_cast<float>(tile.tile_x + 1) * tile.tile_size_cm + 1e-2f;
    const float min_y = static_cast<float>(tile.tile_y) * tile.tile_size_cm - 1e-2f;
    const float max_y = static_cast<float>(tile.tile_y + 1) * tile.tile_size_cm + 1e-2f;

    for (size_t i = 0; i < mesh.positions.size(); ++i) {
        const Vec3f& p = mesh.positions[i];
        const Vec3f& n = mesh.normals[i];
        const Vec2f& uv = mesh.uvs[i];
        const Vec3f& c = mesh.colors[i];

        CHECK(std::isfinite(p.x));
        CHECK(std::isfinite(p.y));
        CHECK(std::isfinite(p.z));
        CHECK(std::isfinite(n.x));
        CHECK(std::isfinite(n.y));
        CHECK(std::isfinite(n.z));
        CHECK(std::isfinite(uv.x));
        CHECK(std::isfinite(uv.y));
        CHECK(std::isfinite(c.x));
        CHECK(std::isfinite(c.y));
        CHECK(std::isfinite(c.z));

        CHECK(p.x >= min_x);
        CHECK(p.x <= max_x);
        CHECK(p.y >= min_y);
        CHECK(p.y <= max_y);

        CHECK(n.Length() == Approx(1.0f).margin(1e-3f));
        CHECK(n.z > 0.0f);

        CHECK(c.x >= 0.0f);
        CHECK(c.x <= 1.0f);
        CHECK(c.y >= 0.0f);
        CHECK(c.y <= 1.0f);
        CHECK(c.z >= 0.0f);
        CHECK(c.z <= 1.0f);

        // Every road vertex must stay strictly above the underlying terrain surface.
        const float u = std::clamp((p.x - static_cast<float>(tile.tile_x) * tile.tile_size_cm) / tile.tile_size_cm, 0.0f, 1.0f);
        const float v = std::clamp((p.y - static_cast<float>(tile.tile_y) * tile.tile_size_cm) / tile.tile_size_cm, 0.0f, 1.0f);
        const float terrain_z = SampleNativeTileTerrainZ(u, v, tile.z_north, tile.z_east, tile.z_south, tile.z_west);
        CHECK(p.z >= terrain_z + 2.5f);
    }

    // Verify all triangles are non-degenerate and follow Unreal front-face winding.
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const Vec3f& a = mesh.positions[mesh.indices[i]];
        const Vec3f& b = mesh.positions[mesh.indices[i + 1]];
        const Vec3f& c = mesh.positions[mesh.indices[i + 2]];
        // Indices are stored as {base, base+2, base+1}, so Cross(c - a, b - a) points +Z.
        const Vec3f cross = Vec3f::Cross(c - a, b - a);
        CHECK(cross.Length() > 1e-2f);
        CHECK(cross.z > 0.0f);
    }
}

bool HasVertexOnEdge(const MeshData& mesh, float coord, bool is_x_edge) {
    for (const Vec3f& p : mesh.positions) {
        const float val = is_x_edge ? p.x : p.y;
        if (std::abs(val - coord) < 0.5f) {
            return true;
        }
    }
    return false;
}

bool HasCenterlineDashVertices(const MeshData& mesh, const NativeRoadTileInput& tile) {
    const float ox = static_cast<float>(tile.tile_x) * tile.tile_size_cm;
    const float oy = static_cast<float>(tile.tile_y) * tile.tile_size_cm;
    const float expected_z_offset = tile.base_z_offset_cm + kNativeRoadCenterDashZOffsetCm;
    for (size_t i = 0; i < mesh.positions.size(); ++i) {
        const Vec3f& p = mesh.positions[i];
        const Vec3f& c = mesh.colors[i];
        const float u = (p.x - ox) / tile.tile_size_cm;
        const float v = (p.y - oy) / tile.tile_size_cm;
        const float terrain_z = SampleNativeTileTerrainZ(u, v, tile.z_north, tile.z_east, tile.z_south, tile.z_west);
        // Centerline dashes use warm ivory (r,g > 0.64) at base_z + kNativeRoadCenterDashZOffsetCm.
        if (c.x > 0.64f && c.y > 0.64f && std::abs((p.z - terrain_z) - expected_z_offset) < 0.25f) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("OpenTTD 16.0-RC2 RoadBit edge resolution matches DiagDirection offsets and corner heights", "[presentation_3d][native_road][parity]") {
    constexpr float z_n = 100.0f;
    constexpr float z_e = 200.0f;
    constexpr float z_s = 400.0f;
    constexpr float z_w = 600.0f;

    // Bit 0: RoadBit::NW -> -Y edge (v=0), between North and West
    const NativeRoadEdgePoint nw = ResolveNativeRoadBitEdge(0u, z_n, z_e, z_s, z_w);
    CHECK(nw.local_uv.x == Approx(0.5f));
    CHECK(nw.local_uv.y == Approx(0.0f));
    CHECK(nw.dir_xy.x == Approx(0.0f));
    CHECK(nw.dir_xy.y == Approx(-1.0f));
    CHECK(nw.ground_z == Approx(0.5f * (z_n + z_w)));

    // Bit 1: RoadBit::SW -> +X edge (u=1), between West and South
    const NativeRoadEdgePoint sw = ResolveNativeRoadBitEdge(1u, z_n, z_e, z_s, z_w);
    CHECK(sw.local_uv.x == Approx(1.0f));
    CHECK(sw.local_uv.y == Approx(0.5f));
    CHECK(sw.dir_xy.x == Approx(1.0f));
    CHECK(sw.dir_xy.y == Approx(0.0f));
    CHECK(sw.ground_z == Approx(0.5f * (z_w + z_s)));

    // Bit 2: RoadBit::SE -> +Y edge (v=1), between East and South
    const NativeRoadEdgePoint se = ResolveNativeRoadBitEdge(2u, z_n, z_e, z_s, z_w);
    CHECK(se.local_uv.x == Approx(0.5f));
    CHECK(se.local_uv.y == Approx(1.0f));
    CHECK(se.dir_xy.x == Approx(0.0f));
    CHECK(se.dir_xy.y == Approx(1.0f));
    CHECK(se.ground_z == Approx(0.5f * (z_e + z_s)));

    // Bit 3: RoadBit::NE -> -X edge (u=0), between North and East
    const NativeRoadEdgePoint ne = ResolveNativeRoadBitEdge(3u, z_n, z_e, z_s, z_w);
    CHECK(ne.local_uv.x == Approx(0.0f));
    CHECK(ne.local_uv.y == Approx(0.5f));
    CHECK(ne.dir_xy.x == Approx(-1.0f));
    CHECK(ne.dir_xy.y == Approx(0.0f));
    CHECK(ne.ground_z == Approx(0.5f * (z_n + z_e)));
}

TEST_CASE("All 16 RoadBits combinations produce valid geometry touching only active edges", "[presentation_3d][native_road][topology]") {
    // Empty road_bits produces no geometry.
    {
        NativeRoadTileInput empty_tile{};
        MeshData mesh;
        AppendNativeRoadTileSurface(empty_tile, mesh);
        CHECK(mesh.positions.empty());
        CHECK(mesh.indices.empty());
        CHECK(mesh.IsValid());
    }

    for (uint8_t bits = 1u; bits <= kNativeRoadBitsAll; ++bits) {
        NativeRoadTileInput tile{};
        tile.tile_x = 3;
        tile.tile_y = 5;
        tile.road_bits = bits;

        MeshData mesh;
        AppendNativeRoadTileSurface(tile, mesh);
        CheckMeshValidityAndBounds(mesh, tile);

        const float x0 = static_cast<float>(tile.tile_x) * tile.tile_size_cm;
        const float x1 = x0 + tile.tile_size_cm;
        const float y0 = static_cast<float>(tile.tile_y) * tile.tile_size_cm;
        const float y1 = y0 + tile.tile_size_cm;

        CHECK(HasVertexOnEdge(mesh, y0, false) == ((bits & kNativeRoadBitNW) != 0u));
        CHECK(HasVertexOnEdge(mesh, x1, true) == ((bits & kNativeRoadBitSW) != 0u));
        CHECK(HasVertexOnEdge(mesh, y1, false) == ((bits & kNativeRoadBitSE) != 0u));
        CHECK(HasVertexOnEdge(mesh, x0, true) == ((bits & kNativeRoadBitNE) != 0u));

        const bool expect_centerline = IsNativeRoadStraightX(bits) || IsNativeRoadStraightY(bits);
        CHECK(HasCenterlineDashVertices(mesh, tile) == expect_centerline);
    }
}

TEST_CASE("Sloped tiles conform to rendered terrain triangulation and join seamlessly across neighbors", "[presentation_3d][native_road][slopes]") {
    struct SlopeCase {
        const char* name;
        float zn, ze, zs, zw;
    };
    const std::array<SlopeCase, 12> slopes = {{
        {"SLOPE_FLAT",     0.0f,   0.0f,   0.0f,   0.0f},
        {"SLOPE_NW",     200.0f,   0.0f,   0.0f, 200.0f},
        {"SLOPE_SE",       0.0f, 200.0f, 200.0f,   0.0f},
        {"SLOPE_SW",       0.0f,   0.0f, 200.0f, 200.0f},
        {"SLOPE_NE",     200.0f, 200.0f,   0.0f,   0.0f},
        {"SLOPE_N",      200.0f,   0.0f,   0.0f,   0.0f},
        {"SLOPE_S",        0.0f,   0.0f, 200.0f,   0.0f},
        {"SLOPE_E",        0.0f, 200.0f,   0.0f,   0.0f},
        {"SLOPE_W",        0.0f,   0.0f,   0.0f, 200.0f},
        {"SLOPE_NS",     200.0f,   0.0f, 200.0f,   0.0f},
        {"SLOPE_EW",       0.0f, 200.0f,   0.0f, 200.0f},
        {"SLOPE_STEEP_N",400.0f, 200.0f,   0.0f, 200.0f},
    }};

    for (const SlopeCase& s : slopes) {
        for (uint8_t bits : {kNativeRoadBitsX, kNativeRoadBitsY, static_cast<uint8_t>(kNativeRoadBitNW | kNativeRoadBitNE), kNativeRoadBitsAll}) {
            NativeRoadTileInput tile{};
            tile.z_north = s.zn;
            tile.z_east = s.ze;
            tile.z_south = s.zs;
            tile.z_west = s.zw;
            tile.road_bits = bits;

            MeshData mesh;
            AppendNativeRoadTileSurface(tile, mesh);
            CheckMeshValidityAndBounds(mesh, tile);
        }
    }

    // Verify exact cross-section join across X boundary (tile (4,7) SW -> tile (5,7) NE)
    // on a slope where ZE != ZW.
    {
        NativeRoadTileInput left{};
        left.tile_x = 4;
        left.tile_y = 7;
        left.z_north = 0.0f;
        left.z_east = 0.0f;
        left.z_west = 200.0f;
        left.z_south = 400.0f;
        left.road_bits = kNativeRoadBitSW | kNativeRoadBitNW;

        NativeRoadTileInput right{};
        right.tile_x = 5;
        right.tile_y = 7;
        right.z_north = left.z_west;   // shared (5, 7)
        right.z_east = left.z_south;   // shared (5, 8)
        right.z_west = 200.0f;
        right.z_south = 200.0f;
        right.road_bits = kNativeRoadBitNE | kNativeRoadBitSE;

        MeshData left_mesh;
        MeshData right_mesh;
        AppendNativeRoadTileSurface(left, left_mesh);
        AppendNativeRoadTileSurface(right, right_mesh);

        const float shared_x = 5.0f * left.tile_size_cm;
        std::vector<Vec3f> left_edge;
        std::vector<Vec3f> right_edge;
        for (const Vec3f& p : left_mesh.positions) {
            if (std::abs(p.x - shared_x) < 0.1f) left_edge.push_back(p);
        }
        for (const Vec3f& p : right_mesh.positions) {
            if (std::abs(p.x - shared_x) < 0.1f) right_edge.push_back(p);
        }
        REQUIRE(!left_edge.empty());
        REQUIRE(left_edge.size() == right_edge.size());

        for (const Vec3f& lp : left_edge) {
            bool matched = false;
            for (const Vec3f& rp : right_edge) {
                if (std::abs(lp.y - rp.y) < 0.25f && std::abs(lp.z - rp.z) < 0.25f) {
                    matched = true;
                    break;
                }
            }
            CHECK(matched);
        }
    }

    // Verify exact cross-section join across Y boundary (tile (2,3) SE -> tile (2,4) NW)
    // on a slope where ZE != ZW.
    {
        NativeRoadTileInput top{};
        top.tile_x = 2;
        top.tile_y = 3;
        top.z_north = 0.0f;
        top.z_west = 0.0f;
        top.z_east = 200.0f;
        top.z_south = 0.0f;
        top.road_bits = kNativeRoadBitSE;

        NativeRoadTileInput bottom{};
        bottom.tile_x = 2;
        bottom.tile_y = 4;
        bottom.z_north = top.z_east;   // shared (2, 4)
        bottom.z_west = top.z_south;   // shared (3, 4)
        bottom.z_east = 200.0f;
        bottom.z_south = 200.0f;
        bottom.road_bits = kNativeRoadBitNW;

        MeshData top_mesh;
        MeshData bottom_mesh;
        AppendNativeRoadTileSurface(top, top_mesh);
        AppendNativeRoadTileSurface(bottom, bottom_mesh);

        const float shared_y = 4.0f * top.tile_size_cm;
        std::vector<Vec3f> top_edge;
        std::vector<Vec3f> bottom_edge;
        for (const Vec3f& p : top_mesh.positions) {
            if (std::abs(p.y - shared_y) < 0.1f) top_edge.push_back(p);
        }
        for (const Vec3f& p : bottom_mesh.positions) {
            if (std::abs(p.y - shared_y) < 0.1f) bottom_edge.push_back(p);
        }
        REQUIRE(!top_edge.empty());
        REQUIRE(top_edge.size() == bottom_edge.size());

        for (const Vec3f& tp : top_edge) {
            bool matched = false;
            for (const Vec3f& bp : bottom_edge) {
                if (std::abs(tp.x - bp.x) < 0.25f && std::abs(tp.z - bp.z) < 0.25f) {
                    matched = true;
                    break;
                }
            }
            CHECK(matched);
        }
    }
}

TEST_CASE("Level crossings preserve rail visibility and omit centerlines over tracks", "[presentation_3d][native_road][crossing]") {
    for (bool road_along_x : {true, false}) {
        NativeRoadTileInput tile{};
        tile.tile_x = 1;
        tile.tile_y = 2;
        tile.road_bits = road_along_x ? kNativeRoadBitsX : kNativeRoadBitsY;
        tile.rail_track_bits = road_along_x ? 0x02u : 0x01u;
        tile.feature_flags = kNativeRoadFeatureCrossing;

        MeshData mesh;
        AppendNativeRoadTileSurface(tile, mesh);
        CheckMeshValidityAndBounds(mesh, tile);

        const float x0 = static_cast<float>(tile.tile_x) * tile.tile_size_cm;
        const float x1 = x0 + tile.tile_size_cm;
        const float y0 = static_cast<float>(tile.tile_y) * tile.tile_size_cm;
        const float y1 = y0 + tile.tile_size_cm;
        const float cx = x0 + tile.tile_size_cm * 0.5f;
        const float cy = y0 + tile.tile_size_cm * 0.5f;

        CHECK(HasVertexOnEdge(mesh, x0, true) == road_along_x);
        CHECK(HasVertexOnEdge(mesh, x1, true) == road_along_x);
        CHECK(HasVertexOnEdge(mesh, y0, false) == !road_along_x);
        CHECK(HasVertexOnEdge(mesh, y1, false) == !road_along_x);

        // No dashed centerline on level crossings.
        CHECK(!HasCenterlineDashVertices(mesh, tile));

        // Inside the rail corridor (within +-140 cm of tile center along road axis),
        // the crossing deck must sit above sleepers (+51 cm) and below rail tops (+63 cm).
        float corridor_max_z = -std::numeric_limits<float>::infinity();
        float corridor_deck_min_z = std::numeric_limits<float>::infinity();
        bool found_center_deck = false;
        for (const Vec3f& p : mesh.positions) {
            const float along_dist = road_along_x ? std::abs(p.x - cx) : std::abs(p.y - cy);
            const float across_dist = road_along_x ? std::abs(p.y - cy) : std::abs(p.x - cx);
            if (along_dist < 140.0f && across_dist < kNativeRoadHalfWidthCm - 1.0f) {
                found_center_deck = true;
                corridor_max_z = std::max(corridor_max_z, p.z);
                corridor_deck_min_z = std::min(corridor_deck_min_z, p.z);
            }
        }
        REQUIRE(found_center_deck);
        CHECK(corridor_deck_min_z > tile.base_z_offset_cm + 8.0f);   // above sleepers (+51 cm)
        CHECK(corridor_max_z < tile.base_z_offset_cm + 20.0f);       // below steel rail top (+63 cm)
    }
}

TEST_CASE("Road+Tram and Tram-Only tiles emit distinct beds and accurate tram rails", "[presentation_3d][native_road][tram]") {
    // 1. Road + Tram straight X: full asphalt road, no center dashes, twin tram rails to -X and +X.
    {
        NativeRoadTileInput tile{};
        tile.tile_x = 0;
        tile.tile_y = 0;
        tile.road_bits = kNativeRoadBitsX;
        tile.tram_bits = kNativeRoadBitsX;
        tile.road_type = 0u;
        tile.feature_flags = kNativeRoadFeatureTram;

        MeshData road_mesh;
        MeshData tram_mesh;
        AppendNativeRoadTileSurface(tile, road_mesh, &tram_mesh);
        CheckMeshValidityAndBounds(road_mesh, tile);
        CheckMeshValidityAndBounds(tram_mesh, tile);

        CHECK(!HasCenterlineDashVertices(road_mesh, tile));
        CHECK(HasVertexOnEdge(tram_mesh, 0.0f, true));
        CHECK(HasVertexOnEdge(tram_mesh, tile.tile_size_cm, true));
        CHECK(!HasVertexOnEdge(tram_mesh, 0.0f, false));
        CHECK(!HasVertexOnEdge(tram_mesh, tile.tile_size_cm, false));
    }

    // 2. Tram-Only SW dead-end (bit 1 -> +X edge): narrower bed, no road curbs, tram rails reach +X only.
    {
        NativeRoadTileInput tile{};
        tile.tile_x = 0;
        tile.tile_y = 0;
        tile.road_bits = kNativeRoadBitSW;
        tile.tram_bits = kNativeRoadBitSW;
        tile.road_type = kNativeInvalidRoadType;
        tile.feature_flags = kNativeRoadFeatureTram;

        MeshData road_mesh;
        MeshData tram_mesh;
        AppendNativeRoadTileSurface(tile, road_mesh, &tram_mesh);
        CheckMeshValidityAndBounds(road_mesh, tile);
        CheckMeshValidityAndBounds(tram_mesh, tile);

        CHECK(HasVertexOnEdge(road_mesh, tile.tile_size_cm, true));
        CHECK(!HasVertexOnEdge(road_mesh, 0.0f, true));
        CHECK(HasVertexOnEdge(tram_mesh, tile.tile_size_cm, true));
        CHECK(!HasVertexOnEdge(tram_mesh, 0.0f, true));

        // Tram-only bed should stay strictly narrower than a paved road with curbs
        // and must not raise curb height above base_z_offset_cm.
        float max_y_dist = 0.0f;
        float max_z = 0.0f;
        for (const Vec3f& p : road_mesh.positions) {
            max_y_dist = std::max(max_y_dist, std::abs(p.y - tile.tile_size_cm * 0.5f));
            max_z = std::max(max_z, p.z);
        }
        CHECK(max_y_dist < kNativeRoadHalfWidthCm);
        CHECK(max_z == Approx(tile.base_z_offset_cm).margin(0.25f));
    }
}
