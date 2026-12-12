#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include "presentation_3d/TerrainMeshBuilder.hpp"
#include "presentation_3d/TrackMeshBuilder.hpp"
#include "sim_core/SimulationEngine.hpp"
#include "sim_core/WorldMap.hpp"

using Catch::Approx;
using namespace ttd3d::presentation;
using namespace ttd3d::sim;

namespace {

template <typename HeightFn, typename TerrainFn>
WorldMap MakeTerrainFixture(int32_t width, int32_t height, HeightFn corner_height, TerrainFn terrain_at) {
    std::vector<uint8_t> bytes;
    BinaryWriter writer(bytes);
    writer.WriteI32(width);
    writer.WriteI32(height);
    writer.WriteU64(1);
    writer.WriteU32(static_cast<uint32_t>(width * height));
    for (int32_t y = 0; y < height; ++y) {
        for (int32_t x = 0; x < width; ++x) {
            writer.WriteU8(corner_height(x, y));
            writer.WriteU8(static_cast<uint8_t>(terrain_at(x, y)));
        }
    }
    writer.WriteU32(static_cast<uint32_t>((width + 1) * (height + 1)));
    for (int32_t y = 0; y <= height; ++y) {
        for (int32_t x = 0; x <= width; ++x) writer.WriteU8(corner_height(x, y));
    }

    BinaryReader reader(bytes);
    WorldMap map;
    if (!map.Deserialize(reader)) throw std::runtime_error("Could not create the terrain mesh fixture");
    return map;
}

[[nodiscard]] bool NearlyEqual(const Vec3f& a, const Vec3f& b, float tolerance = 1e-4f) {
    return std::abs(a.x - b.x) <= tolerance && std::abs(a.y - b.y) <= tolerance &&
        std::abs(a.z - b.z) <= tolerance;
}

}  // namespace

TEST_CASE("WorldMap::Generate is deterministic and computes slopes/buildability", "[sim_core][world_map]") {
    WorldMap m1;
    WorldMap m2;
    m1.Generate(42ULL, 32, 32);
    m2.Generate(42ULL, 32, 32);

    REQUIRE(m1.Width() == 32);
    REQUIRE(m1.Height() == 32);
    CHECK(m1.Tiles() == m2.Tiles());

    CHECK_FALSE(m1.IsInBounds({-1, 0, 0}));
    CHECK_FALSE(m1.IsInBounds({32, 0, 0}));
    CHECK_FALSE(m1.IsBuildable({-1, 0, 0}));

    m1.SetTile({5, 5, 0}, TileData{1, TerrainType::Grass});
    m1.SetTile({6, 5, 0}, TileData{2, TerrainType::Hill});
    m1.SetTile({7, 5, 0}, TileData{0, TerrainType::Water});

    CHECK(m1.IsBuildable({5, 5, 0}));
    CHECK(m1.IsBuildable({6, 5, 0}));
    CHECK_FALSE(m1.IsBuildable({7, 5, 0}));
    CHECK(m1.ComputeSlope({5, 5, 0}, {6, 5, 0}) == SlopeType::Up);
    CHECK(m1.ComputeSlope({6, 5, 0}, {5, 5, 0}) == SlopeType::Down);
    CHECK(m1.ComputeSlope({5, 5, 0}, {5, 5, 0}) == SlopeType::Flat);
}

TEST_CASE("PopulateStarterWorld creates towns, industries, starter rail line, and earns revenue", "[sim_core][world_map]") {
    SimulationEngine engine(1337ULL);
    PopulateStarterWorld(engine, 1337ULL, 48, 48, true);

    REQUIRE(engine.Map().Width() == 48);
    REQUIRE(engine.Companies().size() == 1);
    REQUIRE(engine.Towns().size() == 5);
    REQUIRE(engine.Industries().size() == 6);
    REQUIRE(engine.Stations().StationCount() == 2);
    REQUIRE(engine.Trains().size() == 1);
    REQUIRE(engine.Track().EdgeCount() > 0);

    const int64_t initial_cash = engine.Companies()[0].cash;
    for (int i = 0; i < 4000; ++i) {
        engine.StepTick();
    }

    RenderSnapshot snap{};
    engine.BuildRenderSnapshot(snap, 0.0);
    CHECK(snap.towns.size() == 5);
    CHECK(snap.industries.size() == 6);
    CHECK(snap.companies.size() == 1);
    CHECK(engine.Companies()[0].cash != initial_cash);
    INFO("train0 edge=" << engine.Trains()[0].current_edge.value
         << " order=" << engine.Trains()[0].current_order_index
         << " car0_amt=" << engine.Trains()[0].cars[0].cargo_amount
         << " mine_wait=" << engine.Stations().GetStation(StationId{0}).waiting_cargo[1]
         << " cash=" << engine.Companies()[0].cash);
    CHECK(engine.Companies()[0].total_delivered_units > 0);
}

TEST_CASE("CommandQueue deducts construction costs and rejects insufficient funds", "[sim_core][economy]") {
    SimulationEngine engine(99ULL);
    engine.SetEconomyCostsEnabled(true);
    engine.Map().Generate(99ULL, 16, 16);
    for (int32_t x = 0; x < 16; ++x) {
        for (int32_t y = 0; y < 16; ++y) {
            engine.Map().SetTile({x, y, 0}, TileData{1, TerrainType::Grass});
        }
    }

    const CompanyId comp = engine.AddCompany(4000, 0, 50000);

    // BuildStation costs 3500 -> succeeds, leaving 500 cash.
    SimCommand st_cmd{};
    st_cmd.execute_tick = 0;
    st_cmd.company = comp;
    st_cmd.type = CommandType::BuildStation;
    st_cmd.tile_a = {4, 4, 1};
    engine.EnqueueCommand(st_cmd);
    engine.StepTick();

    REQUIRE(engine.Stations().StationCount() == 1);
    CHECK(engine.Companies()[0].cash == 4000 - kCostStation);

    // Bidirectional track edge costs 2 * 600 = 1200 > 500 -> rejected cleanly.
    SimCommand track_cmd{};
    track_cmd.execute_tick = 1;
    track_cmd.company = comp;
    track_cmd.type = CommandType::BuildTrackEdge;
    track_cmd.tile_a = {4, 4, 1};
    track_cmd.tile_b = {5, 4, 1};
    track_cmd.direction = Direction::E;
    track_cmd.flag = true;
    engine.EnqueueCommand(track_cmd);
    engine.StepTick();

    CHECK(engine.Track().EdgeCount() == 0);
    CHECK(engine.Companies()[0].cash == 4000 - kCostStation);
}

TEST_CASE("TerrainMeshBuilder generates valid colored terrain and terrain-elevated tracks", "[presentation_3d][terrain]") {
    WorldMap map;
    map.Generate(777ULL, 16, 16);

    TerrainMeshBuilder terrain_builder{};
    MeshData terrain_mesh;
    WorldScaleConfig cfg{};
    terrain_builder.BuildTerrainMesh(map, terrain_mesh, cfg);

    REQUIRE(terrain_mesh.IsValid());
    REQUIRE_FALSE(terrain_mesh.positions.empty());
    REQUIRE(terrain_mesh.colors.size() == terrain_mesh.positions.size());
    for (const Vec3f& n : terrain_mesh.normals) {
        CHECK(n.Length() == Approx(1.0f).margin(1e-4f));
    }

    TrackNetwork net;
    map.SetTile({2, 2, 0}, TileData{2, TerrainType::Grass});
    map.SetTile({3, 2, 0}, TileData{3, TerrainType::Hill});
    const NodeId n0 = net.AddNode({2, 2, 2}, {2 * 16 + 8, 2 * 16 + 8, 2 * 8});
    const NodeId n1 = net.AddNode({3, 2, 3}, {3 * 16 + 8, 2 * 16 + 8, 3 * 8});
    net.AddDirectedEdge(n0, n1, Direction::E, SlopeType::Up);

    TrackMeshBuilder track_builder{};
    MeshData track_mesh;
    track_builder.BuildTrackMesh(net, map, track_mesh, cfg);
    REQUIRE(track_mesh.IsValid());
    float max_z = 0.0f;
    for (const Vec3f& p : track_mesh.positions) {
        max_z = std::max(max_z, p.z);
    }
    CHECK(max_z >= 3.0f * cfg.height_step_cm);
}

TEST_CASE("TerrainMeshBuilder shades continuous land across shared native corners", "[presentation_3d][terrain]") {
    TerrainMeshBuilder builder;
    MeshData mesh;
    WorldScaleConfig scale;
    scale.tile_size_cm = 1000.0f;
    scale.height_step_cm = 200.0f;

    SECTION("flat land retains upward normals") {
        const WorldMap map = MakeTerrainFixture(4, 4,
            [](int32_t, int32_t) { return uint8_t{2}; },
            [](int32_t, int32_t) { return TerrainType::Grass; });
        builder.BuildTerrainMesh(map, mesh, scale);
        REQUIRE(mesh.IsValid());
        for (const Vec3f& normal : mesh.normals) CHECK(NearlyEqual(normal, {0.0f, 0.0f, 1.0f}));
    }

    SECTION("a planar ramp matches its analytic normal and stays continuous at tile seams") {
        constexpr int32_t width = 6;
        const WorldMap map = MakeTerrainFixture(width, 4,
            [](int32_t x, int32_t) { return static_cast<uint8_t>(1 + x); },
            [](int32_t, int32_t) { return TerrainType::Grass; });
        builder.BuildTerrainMesh(map, mesh, scale);
        REQUIRE(mesh.IsValid());

        const Vec3f expected{-0.2f, 0.0f, 1.0f};
        const Vec3f expected_unit = expected.Normalized();
        for (size_t index = 0; index < mesh.normals.size(); ++index) {
            CHECK(NearlyEqual(mesh.normals[index], expected_unit));
            const Vec3f& position = mesh.positions[index];
            if (std::abs(position.x - 3.0f * scale.tile_size_cm) > 1e-3f ||
                std::abs(position.y - 2.0f * scale.tile_size_cm) > 1e-3f) continue;
            CHECK(NearlyEqual(mesh.normals[index], expected_unit));
        }
    }

    SECTION("a gradual ridge shares one normal through a change in slope") {
        const WorldMap map = MakeTerrainFixture(6, 4,
            [](int32_t x, int32_t) { return static_cast<uint8_t>(x <= 3 ? 1 + x : 7 - x); },
            [](int32_t, int32_t) { return TerrainType::Grass; });
        builder.BuildTerrainMesh(map, mesh, scale);
        REQUIRE(mesh.IsValid());

        bool found_ridge_vertex = false;
        Vec3f ridge_normal{};
        const Vec3f ridge_position{3.0f * scale.tile_size_cm, 2.0f * scale.tile_size_cm, 800.0f};
        for (size_t index = 0; index < mesh.positions.size(); ++index) {
            if (!NearlyEqual(mesh.positions[index], ridge_position)) continue;
            if (!found_ridge_vertex) {
                ridge_normal = mesh.normals[index];
                found_ridge_vertex = true;
            } else {
                CHECK(NearlyEqual(mesh.normals[index], ridge_normal));
            }
        }
        CHECK(found_ridge_vertex);
        CHECK(ridge_normal.z > 0.99f);
    }

    SECTION("steep faces keep their hard geometric normals") {
        const WorldMap map = MakeTerrainFixture(1, 1,
            [](int32_t x, int32_t) { return static_cast<uint8_t>(5 * x); },
            [](int32_t, int32_t) { return TerrainType::Grass; });
        builder.BuildTerrainMesh(map, mesh, scale);
        REQUIRE(mesh.IsValid());

        const Vec3f expected_steep = Vec3f{-1.0f, 0.0f, 1.0f}.Normalized();
        REQUIRE(mesh.normals.size() == 6);
        for (const Vec3f& normal : mesh.normals) CHECK(NearlyEqual(normal, expected_steep));
    }

    SECTION("coastal water does not flatten adjacent land normals") {
        const WorldMap map = MakeTerrainFixture(3, 2,
            [](int32_t x, int32_t) {
                constexpr uint8_t heights[] = {0, 0, 1, 2};
                return heights[x];
            },
            [](int32_t x, int32_t) { return x == 0 ? TerrainType::Water : TerrainType::Grass; });
        builder.BuildTerrainMesh(map, mesh, scale);
        REQUIRE(mesh.IsValid());

        const Vec3f expected_land = Vec3f{-0.2f, 0.0f, 1.0f}.Normalized();
        bool found_water = false;
        bool found_coastal_land = false;
        for (size_t index = 0; index < mesh.positions.size(); ++index) {
            const Vec3f& position = mesh.positions[index];
            if (NearlyEqual(position, {0.0f, 0.0f, 0.0f}, 1e-3f)) {
                found_water = true;
                CHECK(NearlyEqual(mesh.normals[index], {0.0f, 0.0f, 1.0f}));
            }
            if (NearlyEqual(position, {1000.0f, 1000.0f, 0.0f}, 1e-3f)) {
                if (NearlyEqual(mesh.normals[index], expected_land)) found_coastal_land = true;
                if (NearlyEqual(mesh.normals[index], {0.0f, 0.0f, 1.0f})) found_water = true;
            }
        }
        CHECK(found_water);
        CHECK(found_coastal_land);
    }
}
