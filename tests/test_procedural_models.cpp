#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/ProceduralModels.hpp"
#include "presentation_3d/TerrainMeshBuilder.hpp"
#include "presentation_3d/TrackMeshBuilder.hpp"
#include "sim_core/SimulationEngine.hpp"
#include "sim_core/WorldMap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

using Catch::Approx;
using namespace ttd3d::presentation;
using namespace ttd3d::sim;

TEST_CASE("WorldMap corner-height terraforming propagates max +-1 slope constraints", "[sim_core][world_map]") {
    WorldMap map;
    map.Generate(123ULL, 16, 16);
    for (int32_t y = 0; y < 16; ++y) {
        for (int32_t x = 0; x < 16; ++x) {
            map.SetTile({x, y, 0}, TileData{1, TerrainType::Grass});
        }
    }

    REQUIRE(map.RaiseTile({8, 8, 0}));
    REQUIRE(map.RaiseTile({8, 8, 0}));
    CHECK(map.GetHeight({8, 8, 0}) == 3);
    // Adjacent corner difference must be <= 1
    for (int32_t cy = 0; cy <= 16; ++cy) {
        for (int32_t cx = 0; cx <= 16; ++cx) {
            if (cx < 16) {
                CHECK(std::abs(static_cast<int>(map.GetCornerHeight(cx, cy)) -
                               static_cast<int>(map.GetCornerHeight(cx + 1, cy))) <= 1);
            }
            if (cy < 16) {
                CHECK(std::abs(static_cast<int>(map.GetCornerHeight(cx, cy)) -
                               static_cast<int>(map.GetCornerHeight(cx, cy + 1))) <= 1);
            }
        }
    }

    CHECK(map.PlantTree({4, 4, 0}));
    CHECK(map.GetTile({4, 4, 0}).terrain == TerrainType::Forest);
    CHECK(map.ClearTileTerrain({4, 4, 0}));
    CHECK(map.GetTile({4, 4, 0}).terrain == TerrainType::Grass);

    const int32_t leveled = map.LevelArea({6, 6, 0}, {10, 10, 0});
    CHECK(leveled > 0);
}

TEST_CASE("SimulationEngine handles depots, terraforming, attach wagon, money events, and Save/Load", "[sim_core][commands]") {
    SimulationEngine engine(42ULL);
    PopulateStarterWorld(engine, 42ULL, 32, 32, true);

    REQUIRE(engine.Depots().size() == 1);
    const int64_t cash0 = engine.Companies()[0].cash;

    SimCommand depot_cmd{};
    depot_cmd.execute_tick = 0;
    depot_cmd.company = CompanyId{0};
    depot_cmd.type = CommandType::BuildDepot;
    depot_cmd.tile_a = {5, 5, 0};
    engine.EnqueueCommand(depot_cmd);

    SimCommand raise_cmd{};
    raise_cmd.execute_tick = 0;
    raise_cmd.company = CompanyId{0};
    raise_cmd.type = CommandType::RaiseLand;
    raise_cmd.tile_a = {10, 10, 0};
    engine.EnqueueCommand(raise_cmd);

    SimCommand wagon_cmd{};
    wagon_cmd.execute_tick = 0;
    wagon_cmd.company = CompanyId{0};
    wagon_cmd.type = CommandType::AttachWagon;
    wagon_cmd.train_id = TrainId{0};
    wagon_cmd.cargo_type = CargoTypeId{1};
    wagon_cmd.car_capacity = 40;
    engine.EnqueueCommand(wagon_cmd);

    engine.StepTick();

    CHECK(engine.Depots().size() == 2);
    CHECK(engine.Trains()[0].cars.size() == 4);
    CHECK(engine.Companies()[0].cash == cash0 - kCostDepot - kCostTerraform - kCostTrainPerCar);
    CHECK(engine.RecentMoneyEvents().size() >= 3);

    std::vector<uint8_t> saved;
    engine.SaveState(saved);
    const uint64_t h1 = engine.ComputeStateHash();

    SimulationEngine loaded(1ULL);
    REQUIRE(loaded.LoadState(saved));
    CHECK(loaded.ComputeStateHash() == h1);
    CHECK(loaded.Depots().size() == 2);
}

TEST_CASE("Rail vehicle procedural models are valid, distinct, deterministic, and bounded", "[presentation_3d][models][rail]") {
    auto verify_mesh = [](const MeshData& m) {
        REQUIRE(m.IsValid());
        REQUIRE_FALSE(m.positions.empty());
        REQUIRE_FALSE(m.indices.empty());
        REQUIRE(m.colors.size() == m.positions.size());
        for (size_t i = 0; i < m.positions.size(); ++i) {
            CHECK(std::isfinite(m.positions[i].x));
            CHECK(std::isfinite(m.positions[i].y));
            CHECK(std::isfinite(m.positions[i].z));
            CHECK(m.normals[i].Length() == Approx(1.0f).margin(1e-3f));
            CHECK(m.colors[i].x >= 0.0f);
            CHECK(m.colors[i].x <= 1.0f);
            CHECK(m.colors[i].y >= 0.0f);
            CHECK(m.colors[i].y <= 1.0f);
            CHECK(m.colors[i].z >= 0.0f);
            CHECK(m.colors[i].z <= 1.0f);
        }
        // Reasonable bounds for a rail vehicle at world scale
        for (const auto& p : m.positions) {
            CHECK(std::abs(p.x) < 800.0f);
            CHECK(std::abs(p.y) < 400.0f);
            CHECK(p.z > -50.0f);
            CHECK(p.z < 500.0f);
        }
    };

    auto max_z = [](const MeshData& mesh) {
        return std::max_element(mesh.positions.begin(), mesh.positions.end(),
            [](const Vec3f& a, const Vec3f& b) { return a.z < b.z; })->z;
    };

    // Locomotives 0-4
    std::vector<MeshData> locos;
    for (uint8_t id = 0; id < 5; ++id) {
        MeshData loco = ProceduralModels::BuildLocomotiveMesh(id);
        verify_mesh(loco);
        // Deterministic
        MeshData loco2 = ProceduralModels::BuildLocomotiveMesh(id);
        REQUIRE(loco.positions.size() == loco2.positions.size());
        for (size_t i = 0; i < loco.positions.size(); ++i) {
            CHECK(loco.positions[i].x == Approx(loco2.positions[i].x).margin(1e-4f));
            CHECK(loco.positions[i].y == Approx(loco2.positions[i].y).margin(1e-4f));
            CHECK(loco.positions[i].z == Approx(loco2.positions[i].z).margin(1e-4f));
        }
        locos.push_back(std::move(loco));
    }

    // Distinct silhouettes (tolerant of reasonable geometry revisions)
    CHECK(max_z(locos[0]) > max_z(locos[2]));          // steam taller than diesel
    CHECK(max_z(locos[1]) > max_z(locos[2]) + 30.0f);  // electric pantograph highest
    CHECK(max_z(locos[4]) < max_z(locos[2]) - 50.0f);  // maglev lowest profile
    CHECK(max_z(locos[3]) > 200.0f);                   // monorail elevated

    // Wagons for key cargo slots
    for (uint8_t cargo : {uint8_t{0}, uint8_t{1}, uint8_t{3}, uint8_t{5}, uint8_t{7}, uint8_t{8}}) {
        MeshData wagon = ProceduralModels::BuildWagonMesh(cargo);
        verify_mesh(wagon);
        MeshData wagon2 = ProceduralModels::BuildWagonMesh(cargo);
        REQUIRE(wagon.positions.size() == wagon2.positions.size());
    }

    // Distinct wagon features (tolerant)
    const MeshData passenger = ProceduralModels::BuildWagonMesh(0);
    const MeshData tank = ProceduralModels::BuildWagonMesh(3);
    const MeshData wood = ProceduralModels::BuildWagonMesh(7);
    const MeshData open = ProceduralModels::BuildWagonMesh(1);
    CHECK(passenger.positions.size() > 2000);
    CHECK(tank.positions.size() > 2000);
    CHECK(max_z(wood) > max_z(open));  // stacked logs at least as tall
}

TEST_CASE("ProceduralModels generators produce valid unit-normal vertex-colored meshes", "[presentation_3d][models]") {
    auto verify_mesh = [](const MeshData& m) {
        REQUIRE(m.IsValid());
        REQUIRE_FALSE(m.positions.empty());
        REQUIRE_FALSE(m.indices.empty());
        REQUIRE(m.colors.size() == m.positions.size());
        for (size_t i = 0; i < m.positions.size(); ++i) {
            CHECK(m.normals[i].Length() == Approx(1.0f).margin(1e-3f));
            CHECK(m.colors[i].x >= 0.0f);
            CHECK(m.colors[i].x <= 1.0f);
            CHECK(m.colors[i].y >= 0.0f);
            CHECK(m.colors[i].y <= 1.0f);
            CHECK(m.colors[i].z >= 0.0f);
            CHECK(m.colors[i].z <= 1.0f);
        }
    };

    for (uint8_t id = 0; id < 5; ++id) {
        verify_mesh(ProceduralModels::BuildLocomotiveMesh(id));
    }
    for (uint8_t cargo : {uint8_t{0}, uint8_t{1}, uint8_t{3}, uint8_t{5}, uint8_t{7}}) {
        verify_mesh(ProceduralModels::BuildWagonMesh(cargo));
        verify_mesh(ProceduralModels::BuildIndustryMesh(cargo));
    }
    verify_mesh(ProceduralModels::BuildDepotMesh());
    verify_mesh(ProceduralModels::BuildStationMesh());
    verify_mesh(ProceduralModels::BuildWaypointMarkerMesh());
    verify_mesh(ProceduralModels::BuildSignalPostMesh(true));
    verify_mesh(ProceduralModels::BuildSignalPostMesh(false));
    const MeshData semaphore_clear = ProceduralModels::BuildSemaphoreSignalMesh(true);
    const MeshData semaphore_stop = ProceduralModels::BuildSemaphoreSignalMesh(false);
    verify_mesh(semaphore_clear);
    verify_mesh(semaphore_stop);
    const auto max_z = [](const MeshData& mesh) {
        return std::max_element(mesh.positions.begin(), mesh.positions.end(),
            [](const Vec3f& a, const Vec3f& b) { return a.z < b.z; })->z;
    };
    CHECK(max_z(semaphore_clear) > max_z(semaphore_stop) + 30.0f);
    for (uint32_t v = 0; v < 6; ++v) {
        const MeshData house = ProceduralModels::BuildTownHouseMesh(v);
        verify_mesh(house);
        CHECK(house.positions.size() > 100);
        CHECK(std::none_of(house.colors.begin(), house.colors.end(), [](const Vec3f& color) {
            return color.x == Approx(0.26f) && color.y == Approx(0.50f) && color.z == Approx(0.20f);
        }));
    }
    CHECK(max_z(ProceduralModels::BuildTownHouseMesh(5)) > max_z(ProceduralModels::BuildTownHouseMesh(0)));
    const MeshData evergreen = ProceduralModels::BuildTreeMesh();
    verify_mesh(evergreen);
    bool foundSmoothCanopyPole = false;
    for (size_t vertex = 0; vertex < evergreen.positions.size(); ++vertex) {
        const Vec3f& p = evergreen.positions[vertex];
        if (std::abs(p.x) < 0.001f && std::abs(p.y) < 0.001f && std::abs(p.z - 49.0f) < 0.001f) {
            foundSmoothCanopyPole = true;
            CHECK(evergreen.normals[vertex].z < -0.999f);
        }
    }
    CHECK(foundSmoothCanopyPole);
    verify_mesh(ProceduralModels::BuildConiferTreeMesh());
    verify_mesh(ProceduralModels::BuildPalmTreeMesh());
    verify_mesh(ProceduralModels::BuildCactusTreeMesh());
    verify_mesh(ProceduralModels::BuildBusMesh());
    verify_mesh(ProceduralModels::BuildTruckMesh(1));
    verify_mesh(ProceduralModels::BuildRoadDepotMesh());
    verify_mesh(ProceduralModels::BuildHQMesh());

    TrackMeshBuilder tmb;
    MeshData road_mesh;
    tmb.BuildRoadMesh({RoadRenderInfo{{2, 2, 1}}, RoadRenderInfo{{3, 2, 1}}}, WorldMap{}, road_mesh);
    REQUIRE(road_mesh.IsValid());
    REQUIRE_FALSE(road_mesh.positions.empty());
}

TEST_CASE("SimulationEngine handles BuildHQ, BuildRoad, BuildRoadDepot, and BuyRoadVehicle", "[sim_core][roads][hq]") {
    SimulationEngine engine(77ULL);
    PopulateStarterWorld(engine, 77ULL, 32, 32, true);

    CHECK(engine.Roads().size() > 0);
    CHECK(engine.RoadDepots().size() == 1);
    CHECK(engine.RoadVehicles().size() == 2);

    SimCommand hq_cmd{};
    hq_cmd.execute_tick = 0;
    hq_cmd.company = CompanyId{0};
    hq_cmd.type = CommandType::BuildHQ;
    hq_cmd.tile_a = {6, 6, 0};
    engine.EnqueueCommand(hq_cmd);

    SimCommand road_cmd{};
    road_cmd.execute_tick = 0;
    road_cmd.company = CompanyId{0};
    road_cmd.type = CommandType::BuildRoad;
    road_cmd.tile_a = {7, 6, 0};
    engine.EnqueueCommand(road_cmd);

    SimCommand bus_cmd{};
    bus_cmd.execute_tick = 0;
    bus_cmd.company = CompanyId{0};
    bus_cmd.type = CommandType::BuyRoadVehicle;
    bus_cmd.tile_a = {7, 6, 0};
    bus_cmd.param1 = 0;  // Bus
    bus_cmd.cargo_type = CargoTypeId{0};
    engine.EnqueueCommand(bus_cmd);

    engine.StepTick();
    CHECK(engine.Companies()[0].has_hq);
    CHECK(engine.RoadVehicles().size() == 3);
}
