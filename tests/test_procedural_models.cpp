#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeDiagDirection.hpp"
#include "presentation_3d/NativeRoadStopPresentation.hpp"
#include "presentation_3d/ProceduralModels.hpp"
#include "ttd3d_bridge_protocol.h"
#include "presentation_3d/TerrainMeshBuilder.hpp"
#include "presentation_3d/TrackMeshBuilder.hpp"
#include "sim_core/SimulationEngine.hpp"
#include "sim_core/WorldMap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <unordered_map>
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

    for (uint8_t id = 0; id < 4; ++id) {
        verify_mesh(ProceduralModels::BuildLocomotiveMesh(id));
    }
    const MeshData steam_locomotive = ProceduralModels::BuildLocomotiveMesh(0);
    const auto has_steam_rod_vertex = [&steam_locomotive](float y) {
        return std::any_of(steam_locomotive.positions.begin(), steam_locomotive.positions.end(),
            [y](const Vec3f& p) {
                return p.x > -135.1f && p.x < 185.1f && std::abs(std::abs(p.y) - y) < 0.01f &&
                    (std::abs(p.z - 76.0f) < 0.01f || std::abs(p.z - 88.0f) < 0.01f);
            });
    };
    CHECK(has_steam_rod_vertex(99.0f));
    CHECK(std::any_of(steam_locomotive.positions.begin(), steam_locomotive.positions.end(),
        [](const Vec3f& p) {
            return std::abs(p.x + 292.5f) < 0.01f && std::abs(p.y) < 0.01f &&
                std::abs(p.z - 296.0f) < 0.01f;
        }));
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
    float evergreenGreenMin = 1.0f;
    float evergreenGreenMax = 0.0f;
    size_t smoothCanopyVerts = 0u;
    for (size_t vertex = 0; vertex < evergreen.positions.size(); ++vertex) {
        if (evergreen.positions[vertex].z < 185.0f) continue;
        evergreenGreenMin = std::min(evergreenGreenMin, evergreen.colors[vertex].y);
        evergreenGreenMax = std::max(evergreenGreenMax, evergreen.colors[vertex].y);
        const Vec3f& n = evergreen.normals[vertex];
        if (std::abs(n.x) > 0.15f && std::abs(n.y) > 0.15f && std::abs(n.z) > 0.15f) {
            ++smoothCanopyVerts;
        }
    }
    CHECK(evergreenGreenMax - evergreenGreenMin > 0.025f);
    CHECK(smoothCanopyVerts > 100u);
    verify_mesh(ProceduralModels::BuildConiferTreeMesh());
    const MeshData broadleaf = ProceduralModels::BuildBroadleafTreeMesh();
    verify_mesh(broadleaf);
    float broadleafGreenMin = 1.0f;
    float broadleafGreenMax = 0.0f;
    for (size_t vertex = 0; vertex < broadleaf.positions.size(); ++vertex) {
        if (broadleaf.positions[vertex].z < 195.0f) continue;
        broadleafGreenMin = std::min(broadleafGreenMin, broadleaf.colors[vertex].y);
        broadleafGreenMax = std::max(broadleafGreenMax, broadleaf.colors[vertex].y);
    }
    CHECK(broadleafGreenMax - broadleafGreenMin > 0.025f);
    verify_mesh(ProceduralModels::BuildPalmTreeMesh());
    verify_mesh(ProceduralModels::BuildCactusTreeMesh());
    verify_mesh(ProceduralModels::BuildBusMesh());
    verify_mesh(ProceduralModels::BuildTruckMesh(1));
    verify_mesh(ProceduralModels::BuildShipMesh());
    verify_mesh(ProceduralModels::BuildAircraftMesh());
    verify_mesh(ProceduralModels::BuildRoadDepotMesh());
    verify_mesh(ProceduralModels::BuildHQMesh());

    TrackMeshBuilder tmb;
    MeshData road_mesh;
    tmb.BuildRoadMesh({RoadRenderInfo{{2, 2, 1}}, RoadRenderInfo{{3, 2, 1}}}, WorldMap{}, road_mesh);
    REQUIRE(road_mesh.IsValid());
    REQUIRE_FALSE(road_mesh.positions.empty());
}

TEST_CASE("ProceduralModels ship and aircraft meshes have realistic tapered silhouettes and detail", "[presentation_3d][models]") {
    auto verify_detailed_mesh = [](const MeshData& m) {
        REQUIRE(m.IsValid());
        REQUIRE_FALSE(m.positions.empty());
        REQUIRE_FALSE(m.indices.empty());
        REQUIRE((m.indices.size() % 3u) == 0u);
        REQUIRE(m.colors.size() == m.positions.size());
        REQUIRE(m.uvs.size() == m.positions.size());

        for (size_t i = 0; i < m.positions.size(); ++i) {
            const Vec3f& p = m.positions[i];
            const Vec3f& n = m.normals[i];
            const Vec2f& uv = m.uvs[i];
            const Vec3f& c = m.colors[i];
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

        for (size_t t = 0; t + 2u < m.indices.size(); t += 3u) {
            const uint32_t i0 = m.indices[t + 0u];
            const uint32_t i1 = m.indices[t + 1u];
            const uint32_t i2 = m.indices[t + 2u];
            const Vec3f& p0 = m.positions[i0];
            const Vec3f& p1 = m.positions[i1];
            const Vec3f& p2 = m.positions[i2];
            const Vec3f face_cross = Vec3f::Cross(p2 - p0, p1 - p0);
            CHECK(face_cross.LengthSquared() > 1e-6f);
            const Vec3f avg_n = m.normals[i0] + m.normals[i1] + m.normals[i2];
            const float winding_dot = face_cross.x * avg_n.x + face_cross.y * avg_n.y + face_cross.z * avg_n.z;
            CHECK(winding_dot > 0.0f);
        }
    };

    struct Bounds {
        float min_x = 1e9f, max_x = -1e9f;
        float min_y = 1e9f, max_y = -1e9f;
        float min_z = 1e9f, max_z = -1e9f;
    };
    auto compute_bounds = [](const MeshData& m) {
        Bounds b;
        for (const Vec3f& p : m.positions) {
            b.min_x = std::min(b.min_x, p.x);
            b.max_x = std::max(b.max_x, p.x);
            b.min_y = std::min(b.min_y, p.y);
            b.max_y = std::max(b.max_y, p.y);
            b.min_z = std::min(b.min_z, p.z);
            b.max_z = std::max(b.max_z, p.z);
        }
        return b;
    };

    SECTION("Ship mesh has tapered flared hull, bridge superstructure, and deck equipment") {
        const MeshData ship = ProceduralModels::BuildShipMesh();
        const MeshData ship_repeat = ProceduralModels::BuildShipMesh();
        verify_detailed_mesh(ship);
        REQUIRE(ship.positions.size() == ship_repeat.positions.size());
        REQUIRE(ship.indices.size() == ship_repeat.indices.size());
        CHECK(ship.positions.size() > 600u);

        const Bounds b = compute_bounds(ship);
        CHECK((b.max_x - b.min_x) > 580.0f);
        CHECK((b.max_x - b.min_x) < 740.0f);
        CHECK((b.max_y - b.min_y) > 150.0f);
        CHECK((b.max_y - b.min_y) < 210.0f);
        CHECK(std::abs(b.min_y + b.max_y) < 1.0f);
        CHECK(b.min_z >= 20.0f);
        CHECK(b.min_z <= 35.0f);
        CHECK(b.max_z >= 245.0f);
        CHECK(b.max_z <= 300.0f);

        // Hull tapers cleanly at bow (+X) and stern (-X), with bow flare and raked stem.
        float midship_half_beam = 0.0f;
        float bow_entry_half_beam = 0.0f;
        float stern_half_beam = 0.0f;
        float bow_waterline_half_beam = 0.0f;
        float bow_deck_half_beam = 0.0f;
        float bow_tip_z = 0.0f;
        bool has_bridge_glazing = false;
        bool has_midship_crane_jib = false;
        bool has_lifeboat_accent = false;

        for (size_t i = 0; i < ship.positions.size(); ++i) {
            const Vec3f& p = ship.positions[i];
            const Vec3f& c = ship.colors[i];
            const float ay = std::abs(p.y);

            if (p.x >= -85.0f && p.x <= 75.0f && p.z <= 96.0f) {
                midship_half_beam = std::max(midship_half_beam, ay);
            }
            if (p.x >= 300.0f) {
                bow_entry_half_beam = std::max(bow_entry_half_beam, ay);
            }
            if (p.x <= -285.0f && p.z <= 102.0f) {
                stern_half_beam = std::max(stern_half_beam, ay);
            }
            if (p.x >= 265.0f && p.x <= 285.0f) {
                if (p.z <= 60.0f) {
                    bow_waterline_half_beam = std::max(bow_waterline_half_beam, ay);
                }
                if (p.z >= 96.0f) {
                    bow_deck_half_beam = std::max(bow_deck_half_beam, ay);
                }
            }
            if (p.x >= b.max_x - 1.0f) {
                bow_tip_z = std::max(bow_tip_z, p.z);
            }
            if (p.x < -90.0f && p.x > -170.0f && p.z >= 182.0f && p.z <= 206.0f &&
                c.z > c.x + 0.20f) {
                has_bridge_glazing = true;
            }
            if (p.x >= 70.0f && p.x <= 165.0f && p.z >= 200.0f) {
                has_midship_crane_jib = true;
            }
            if (p.x < -140.0f && p.x > -205.0f && ay >= 55.0f &&
                c.x > 0.85f && c.y > 0.25f && c.z < 0.15f) {
                has_lifeboat_accent = true;
            }
        }

        CHECK(midship_half_beam > 80.0f);
        CHECK(bow_entry_half_beam > 10.0f);
        CHECK(bow_entry_half_beam < midship_half_beam * 0.45f);
        CHECK(stern_half_beam < midship_half_beam * 0.80f);
        CHECK(bow_deck_half_beam > bow_waterline_half_beam + 10.0f);
        CHECK(bow_tip_z > 95.0f);
        CHECK(has_bridge_glazing);
        CHECK(has_midship_crane_jib);
        CHECK(has_lifeboat_accent);
    }

    SECTION("Aircraft mesh has tapered fuselage, swept wings, empennage, cockpit, and twin nacelles") {
        const MeshData aircraft = ProceduralModels::BuildAircraftMesh();
        const MeshData aircraft_repeat = ProceduralModels::BuildAircraftMesh();
        verify_detailed_mesh(aircraft);
        REQUIRE(aircraft.positions.size() == aircraft_repeat.positions.size());
        REQUIRE(aircraft.indices.size() == aircraft_repeat.indices.size());
        CHECK(aircraft.positions.size() > 1000u);

        const Bounds b = compute_bounds(aircraft);
        CHECK((b.max_x - b.min_x) > 620.0f);
        CHECK((b.max_x - b.min_x) < 760.0f);
        CHECK((b.max_y - b.min_y) > 940.0f);
        CHECK((b.max_y - b.min_y) < 1080.0f);
        CHECK(std::abs(b.min_y + b.max_y) < 1.0f);
        // Landing-gear tire contact patches define the local ground plane (Z = 0); the
        // nacelles stay well clear of it.
        CHECK(b.min_z >= -0.01f);
        CHECK(b.min_z <= 0.05f);
        CHECK(b.max_z >= 250.0f);
        CHECK(b.max_z <= 285.0f);

        float cabin_half_y = 0.0f;
        float nose_half_y = 0.0f;
        float tail_cone_half_y = 0.0f;
        float root_wing_min_x = 1e9f, root_wing_max_x = -1e9f, root_wing_max_z = -1e9f;
        float tip_wing_min_x = 1e9f, tip_wing_max_x = -1e9f, tip_wing_max_z = -1e9f;
        float vfin_root_max_x = -1e9f, vfin_top_max_x = -1e9f;
        bool has_port_nacelle = false;
        bool has_starboard_nacelle = false;
        bool has_cockpit_glass = false;
        bool has_curved_fuselage_normals = false;
        bool has_hstab = false;

        for (size_t i = 0; i < aircraft.positions.size(); ++i) {
            const Vec3f& p = aircraft.positions[i];
            const Vec3f& n = aircraft.normals[i];
            const Vec3f& c = aircraft.colors[i];
            const float ay = std::abs(p.y);

            if (p.x >= -100.0f && p.x <= 150.0f && p.z >= 135.0f && p.z <= 170.0f) {
                cabin_half_y = std::max(cabin_half_y, ay);
            }
            if (p.x >= 318.0f) {
                nose_half_y = std::max(nose_half_y, ay);
            }
            if (p.x <= -310.0f && ay < 30.0f && p.z < 165.0f) {
                tail_cone_half_y = std::max(tail_cone_half_y, ay);
            }
            if (ay >= 28.0f && ay <= 36.0f && p.z >= 90.0f && p.z <= 125.0f) {
                root_wing_min_x = std::min(root_wing_min_x, p.x);
                root_wing_max_x = std::max(root_wing_max_x, p.x);
                root_wing_max_z = std::max(root_wing_max_z, p.z);
            }
            if (ay >= 465.0f) {
                tip_wing_min_x = std::min(tip_wing_min_x, p.x);
                tip_wing_max_x = std::max(tip_wing_max_x, p.x);
                tip_wing_max_z = std::max(tip_wing_max_z, p.z);
            }
            if (ay <= 15.0f && p.x <= -150.0f) {
                if (p.z >= 149.0f && p.z <= 156.0f) {
                    vfin_root_max_x = std::max(vfin_root_max_x, p.x);
                }
                if (p.z >= 255.0f) {
                    vfin_top_max_x = std::max(vfin_top_max_x, p.x);
                }
            }
            if (p.x <= -215.0f && ay >= 165.0f) {
                has_hstab = true;
            }
            if (p.z <= 75.0f && p.x >= 0.0f && p.x <= 130.0f) {
                if (p.y <= -160.0f) has_port_nacelle = true;
                if (p.y >= 160.0f) has_starboard_nacelle = true;
            }
            if (p.x >= 230.0f && p.x <= 275.0f && p.z >= 135.0f && c.z > c.x + 0.15f) {
                has_cockpit_glass = true;
            }
            if (p.x >= 240.0f && std::abs(n.x) > 0.15f && std::abs(n.y) > 0.15f) {
                has_curved_fuselage_normals = true;
            }
        }

        // Tapered nose and tail cones
        CHECK(cabin_half_y >= 35.0f);
        CHECK(nose_half_y > 0.0f);
        CHECK(nose_half_y < cabin_half_y * 0.50f);
        CHECK(tail_cone_half_y > 0.0f);
        CHECK(tail_cone_half_y < cabin_half_y * 0.50f);
        CHECK(has_curved_fuselage_normals);

        // Swept, tapered main wing with dihedral + upturned winglets
        CHECK(tip_wing_max_x < root_wing_max_x - 150.0f);
        CHECK((tip_wing_max_x - tip_wing_min_x) < (root_wing_max_x - root_wing_min_x) * 0.55f);
        CHECK(tip_wing_max_z > root_wing_max_z + 45.0f);

        // Swept tail fin, horizontal tailplane, cockpit glazing, and twin underwing nacelles
        CHECK(vfin_top_max_x < vfin_root_max_x - 60.0f);
        CHECK(has_hstab);
        CHECK(has_cockpit_glass);
        CHECK(has_port_nacelle);
        CHECK(has_starboard_nacelle);
    }
}

namespace {

bool NearColor(const Vec3f& c, const Vec3f& ref, float tol = 0.012f) {
    return std::abs(c.x - ref.x) <= tol && std::abs(c.y - ref.y) <= tol && std::abs(c.z - ref.z) <= tol;
}

bool MeshesBitIdentical(const MeshData& a, const MeshData& b) {
    if (a.positions.size() != b.positions.size() || a.indices != b.indices) {
        return false;
    }
    for (size_t i = 0; i < a.positions.size(); ++i) {
        if (a.positions[i].x != b.positions[i].x || a.positions[i].y != b.positions[i].y ||
            a.positions[i].z != b.positions[i].z || a.normals[i].x != b.normals[i].x ||
            a.normals[i].y != b.normals[i].y || a.normals[i].z != b.normals[i].z ||
            a.colors[i].x != b.colors[i].x || a.colors[i].y != b.colors[i].y ||
            a.colors[i].z != b.colors[i].z) {
            return false;
        }
    }
    return true;
}

/// Structural validity: finite unit-normal vertices, in-range indices, non-degenerate triangles that
/// are front-facing with respect to their vertex normals, and colors in [0, 1].
size_t CountInvalidVesselVertices(const MeshData& m) {
    size_t bad = 0u;
    if (!m.IsValid() || m.positions.empty() || (m.indices.size() % 3u) != 0u ||
        m.colors.size() != m.positions.size() || m.uvs.size() != m.positions.size()) {
        return 1u;
    }
    for (size_t i = 0; i < m.positions.size(); ++i) {
        const Vec3f& p = m.positions[i];
        const Vec3f& c = m.colors[i];
        const bool finite = std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
                            std::isfinite(m.normals[i].x) && std::isfinite(m.normals[i].y) &&
                            std::isfinite(m.normals[i].z);
        const bool unit = finite && std::abs(m.normals[i].Length() - 1.0f) < 1e-3f;
        const bool color_ok = c.x >= 0.0f && c.x <= 1.0f && c.y >= 0.0f && c.y <= 1.0f && c.z >= 0.0f && c.z <= 1.0f;
        if (!finite || !unit || !color_ok) {
            ++bad;
        }
    }
    for (size_t t = 0; t + 2u < m.indices.size(); t += 3u) {
        if (m.indices[t] >= m.positions.size() || m.indices[t + 1u] >= m.positions.size() ||
            m.indices[t + 2u] >= m.positions.size()) {
            ++bad;
            continue;
        }
        const Vec3f& p0 = m.positions[m.indices[t]];
        const Vec3f& p1 = m.positions[m.indices[t + 1u]];
        const Vec3f& p2 = m.positions[m.indices[t + 2u]];
        const Vec3f cross = Vec3f::Cross(p2 - p0, p1 - p0);
        const Vec3f n = m.normals[m.indices[t]] + m.normals[m.indices[t + 1u]] + m.normals[m.indices[t + 2u]];
        if (cross.LengthSquared() <= 1e-6f || (cross.x * n.x + cross.y * n.y + cross.z * n.z) <= 0.0f) {
            ++bad;
        }
    }
    return bad;
}

/// Counts vertices whose Y-mirrored position has no counterpart within 0.25 cm (the pre-existing cockpit pane angles are mirrored to ~0.06 cm). Vertices for which
/// `skip` returns true (intentionally handed parts such as pitched rotor blades) are ignored.
template <typename SkipFn>
std::vector<Vec3f> FindYMirrorMismatches(const MeshData& m, SkipFn&& skip) {
    const auto cell = [](float v) { return static_cast<int64_t>(std::floor(v)); };
    const auto key = [](int64_t x, int64_t y, int64_t z) { return (x + 4096) * 16777216LL + (y + 4096) * 4096LL + (z + 4096); };
    std::unordered_map<int64_t, std::vector<size_t>> grid;
    for (size_t i = 0; i < m.positions.size(); ++i) {
        const Vec3f& p = m.positions[i];
        grid[key(cell(p.x), cell(p.y), cell(p.z))].push_back(i);
    }
    std::vector<Vec3f> missing;
    for (const Vec3f& p : m.positions) {
        if (skip(p)) {
            continue;
        }
        bool found = false;
        for (int64_t dx = -1; dx <= 1 && !found; ++dx) {
            for (int64_t dy = -1; dy <= 1 && !found; ++dy) {
                for (int64_t dz = -1; dz <= 1 && !found; ++dz) {
                    const auto it = grid.find(key(cell(p.x) + dx, cell(-p.y) + dy, cell(p.z) + dz));
                    if (it == grid.end()) {
                        continue;
                    }
                    for (size_t j : it->second) {
                        const Vec3f& q = m.positions[j];
                        if (std::abs(q.x - p.x) <= 0.25f && std::abs(q.y + p.y) <= 0.25f && std::abs(q.z - p.z) <= 0.25f) {
                            found = true;
                            break;
                        }
                    }
                }
            }
        }
        if (!found) {
            missing.push_back(p);
        }
    }
    return missing;
}

}  // namespace

TEST_CASE("Vanilla ship mesh adds propulsion, bulbous bow, rails, sidelights and deck fittings deterministically",
          "[presentation_3d][models][ship][vessels]") {
    const MeshData ship = ProceduralModels::BuildShipMesh();
    REQUIRE(CountInvalidVesselVertices(ship) == 0u);
    CHECK(MeshesBitIdentical(ship, ProceduralModels::BuildShipMesh()));
    CHECK(ship.indices.size() / 3u >= 3400u);
    CHECK(ship.indices.size() / 3u <= 4200u);

    const Vec3f bronze{0.74f, 0.54f, 0.22f};
    const Vec3f nav_red{0.92f, 0.07f, 0.07f};
    const Vec3f nav_green{0.06f, 0.82f, 0.22f};
    const Vec3f funnel_red{0.80f, 0.16f, 0.12f};

    float min_x = 1e9f, max_x = -1e9f, min_z = 1e9f;
    size_t propeller_verts = 0u;
    float propeller_reach = 0.0f;
    float propeller_min_z = 1e9f;
    size_t aft_appendage_verts = 0u;
    bool aft_appendages_contained = true;
    size_t rudder_verts = 0u;
    size_t bulb_verts = 0u;
    bool bulb_contained = true;
    size_t red_light_verts = 0u;
    size_t green_light_verts = 0u;
    bool lights_on_correct_sides = true;
    size_t roof_rail_verts = 0u;
    size_t vent_verts = 0u;
    for (size_t i = 0; i < ship.positions.size(); ++i) {
        const Vec3f& p = ship.positions[i];
        const Vec3f& c = ship.colors[i];
        min_x = std::min(min_x, p.x);
        max_x = std::max(max_x, p.x);
        min_z = std::min(min_z, p.z);
        if (NearColor(c, bronze) && p.x < -295.0f) {
            ++propeller_verts;
            propeller_min_z = std::min(propeller_min_z, p.z);
            propeller_reach = std::max(propeller_reach, std::hypot(p.y, p.z - 46.0f));
        }
        if (p.x < -293.0f && p.z < 110.0f) {
            ++aft_appendage_verts;
            if (std::abs(p.y) > 24.0f || p.z > 82.0f || p.z < 24.0f) {
                aft_appendages_contained = false;
            }
        }
        if (p.x < -330.0f) {
            ++rudder_verts;
        }
        if (p.x >= 322.0f && p.z < 47.0f) {
            ++bulb_verts;
            if (std::abs(p.y) > 12.0f || p.z < 33.0f) {
                bulb_contained = false;
            }
        }
        if (NearColor(c, nav_red)) {
            ++red_light_verts;
            if (p.y > -60.0f) lights_on_correct_sides = false;
        }
        if (NearColor(c, nav_green)) {
            ++green_light_verts;
            if (p.y < 60.0f) lights_on_correct_sides = false;
        }
        if (p.z >= 212.0f && p.z <= 226.0f && p.x >= -165.0f && p.x <= -95.0f && std::abs(p.y) >= 48.0f) {
            ++roof_rail_verts;
        }
        if (NearColor(c, funnel_red) && p.x > -64.0f && p.x < -52.0f && std::abs(p.y) > 60.0f && p.z > 100.0f) {
            ++vent_verts;
        }
    }

    // Fully connected stern frame: hull transom -> shaft/horn -> propeller and rudder, all submerged or low.
    CHECK(propeller_verts >= 100u);
    CHECK(propeller_reach > 20.0f);
    CHECK(propeller_reach < 23.0f);
    CHECK(propeller_min_z >= 24.0f);
    CHECK(aft_appendage_verts > 200u);
    CHECK(aft_appendages_contained);
    CHECK(rudder_verts >= 20u);
    // Bulbous bow lies below the keel line and inside the bow entry width.
    CHECK(bulb_verts >= 40u);
    CHECK(bulb_contained);
    // Red port / green starboard (OpenTTD ships and the aircraft in this file both use red on -Y).
    CHECK(red_light_verts >= 20u);
    CHECK(green_light_verts >= 20u);
    CHECK(lights_on_correct_sides);
    CHECK(roof_rail_verts >= 60u);
    CHECK(vent_verts >= 40u);
    // Hull envelope stays inside the established silhouette and the waterline-reference bounds.
    CHECK(max_x - min_x < 740.0f);
    CHECK(min_x >= -350.0f);
    CHECK(max_x <= 356.0f);
    CHECK(min_z >= 20.0f);
    CHECK(min_z <= 35.0f);
}

TEST_CASE("Vanilla aircraft mesh adds ground-contact landing gear, doors, fan blades and beacons deterministically",
          "[presentation_3d][models][aircraft][vessels]") {
    const MeshData aircraft = ProceduralModels::BuildAircraftMesh();
    REQUIRE(CountInvalidVesselVertices(aircraft) == 0u);
    CHECK(MeshesBitIdentical(aircraft, ProceduralModels::BuildAircraftMesh()));
    CHECK(aircraft.indices.size() / 3u >= 4400u);
    CHECK(aircraft.indices.size() / 3u <= 5400u);

    const Vec3f tire{0.07f, 0.07f, 0.08f};
    const Vec3f door_frame{0.50f, 0.53f, 0.58f};
    const Vec3f fan_blade{0.35f, 0.37f, 0.41f};
    const Vec3f beacon_red{0.95f, 0.08f, 0.06f};

    size_t nose_contact = 0u, port_contact = 0u, starboard_contact = 0u, stray_contact = 0u;
    size_t tire_verts = 0u;
    float gear_top_z = 0.0f;
    size_t door_frame_fwd[2] = {0u, 0u};
    size_t door_frame_aft[2] = {0u, 0u};
    bool doors_hug_fuselage = true;
    size_t fan_port = 0u, fan_starboard = 0u;
    bool fan_blades_in_duct = true;
    size_t top_beacon = 0u, belly_beacon = 0u;
    for (size_t i = 0; i < aircraft.positions.size(); ++i) {
        const Vec3f& p = aircraft.positions[i];
        const Vec3f& c = aircraft.colors[i];
        if (p.z < 0.05f) {
            if (p.x > 195.0f && std::abs(p.y) < 20.0f) ++nose_contact;
            else if (p.x > -10.0f && p.x < 70.0f && p.y < -60.0f) ++port_contact;
            else if (p.x > -10.0f && p.x < 70.0f && p.y > 60.0f) ++starboard_contact;
            else ++stray_contact;
        }
        if (NearColor(c, tire)) {
            ++tire_verts;
            gear_top_z = std::max(gear_top_z, p.z);
        }
        if (NearColor(c, door_frame) && p.z > 100.0f && p.z < 150.0f) {
            const size_t side_index = (p.y > 0.0f) ? 1u : 0u;
            if (p.x > 188.0f && p.x < 216.0f) ++door_frame_fwd[side_index];
            if (p.x > -173.0f && p.x < -147.0f) ++door_frame_aft[side_index];
            if (std::abs(p.y) < 25.0f || std::abs(p.y) > 47.0f) doors_hug_fuselage = false;
        }
        if (NearColor(c, fan_blade) && p.x > 106.0f && p.x < 112.0f) {
            const float eng_y = (p.y < 0.0f) ? -195.0f : 195.0f;
            const float r = std::hypot(p.y - eng_y, p.z - 78.0f);
            if (p.y < 0.0f) ++fan_port; else ++fan_starboard;
            if (r < 6.5f || r > 19.0f) fan_blades_in_duct = false;
        }
        if (NearColor(c, beacon_red)) {
            if (p.z > 160.0f) ++top_beacon;
            if (p.z < 90.0f) ++belly_beacon;
        }
    }

    // Three distinct tire contact patches: one nose, one per main bogie; nothing else touches Z = 0.
    CHECK(nose_contact >= 4u);
    CHECK(port_contact >= 8u);
    CHECK(starboard_contact >= 8u);
    CHECK(port_contact == starboard_contact);
    CHECK(stray_contact == 0u);
    CHECK(tire_verts >= 400u);
    // Wheels are small compared to the airframe: the fuselage belly stays far above them.
    CHECK(gear_top_z < 40.0f);
    // Doors sit on the skin of both sides, fore and aft.
    for (size_t s = 0u; s < 2u; ++s) {
        CHECK(door_frame_fwd[s] >= 8u);
        CHECK(door_frame_aft[s] >= 8u);
    }
    CHECK(doors_hug_fuselage);
    CHECK(fan_port >= 150u);
    CHECK(fan_starboard == fan_port);
    CHECK(fan_blades_in_duct);
    CHECK(top_beacon >= 20u);
    CHECK(belly_beacon >= 20u);

    // The airframe is mirror-symmetric about its centerline apart from the handed rotor blades.
    const std::vector<Vec3f> mismatches = FindYMirrorMismatches(aircraft, [](const Vec3f& p) {
        return p.x > 106.0f && p.x < 112.0f && std::abs(std::abs(p.y) - 195.0f) < 20.0f && std::abs(p.z - 78.0f) < 20.0f;
    });
    if (!mismatches.empty()) {
        UNSCOPED_INFO("first unmatched vertex: " << mismatches[0].x << ", " << mismatches[0].y << ", " << mismatches[0].z);
    }
    CHECK(mismatches.empty());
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

TEST_CASE("Vanilla industry fallbacks include distinct landmark construction details", "[presentation_3d][models][industry]") {
    const auto has_vertex = [](const MeshData& mesh, float x, float y, float z) {
        return std::any_of(mesh.positions.begin(), mesh.positions.end(), [x, y, z](const Vec3f& p) {
            return std::abs(p.x - x) < 0.01f && std::abs(p.y - y) < 0.01f && std::abs(p.z - z) < 0.01f;
        });
    };

    const MeshData coal_mine = ProceduralModels::BuildIndustryMesh(1);
    CHECK(has_vertex(coal_mine, 108.0f, -222.0f, 305.0f)); // Mine headframe leg.
    CHECK(has_vertex(coal_mine, 90.0f, -150.0f, 690.0f)); // Winding-wheel axle.
    CHECK(coal_mine.positions.size() > 1300);

    const MeshData sawmill = ProceduralModels::BuildIndustryMesh(7);
    CHECK(has_vertex(sawmill, 175.0f, -206.0f, 26.0f)); // First stacked timber log end.
    CHECK(sawmill.positions.size() > 1200);

    const MeshData farm = ProceduralModels::BuildIndustryMesh(6);
    CHECK(has_vertex(farm, 250.0f, 120.0f, 120.0f)); // Silo band cap center.
    CHECK(farm.positions.size() > 650);

    const MeshData steel_mill = ProceduralModels::BuildIndustryMesh(9);
    CHECK(has_vertex(steel_mill, -220.0f, -176.0f, 365.0f)); // Hot-stove drum cap.
    CHECK(steel_mill.positions.size() > 950);

    const MeshData power_station = ProceduralModels::BuildIndustryMesh(2);
    CHECK(has_vertex(power_station, -290.0f, 190.0f, 208.0f)); // Substation insulator top.
    CHECK(power_station.positions.size() > 1000);

    const MeshData factory = ProceduralModels::BuildIndustryMesh(5);
    CHECK(has_vertex(factory, -278.0f, -151.0f, 557.0f)); // Roof light panel corner.
    CHECK(factory.positions.size() > 450);
}

TEST_CASE("Temperate conifer and broadleaf tree meshes have realistic silhouettes, material shading, and instancing budgets", "[presentation_3d][models][trees]") {
    auto verify_tree_mesh = [](const MeshData& m) {
        REQUIRE(m.IsValid());
        REQUIRE_FALSE(m.positions.empty());
        REQUIRE_FALSE(m.indices.empty());
        REQUIRE((m.indices.size() % 3u) == 0u);
        REQUIRE(m.colors.size() == m.positions.size());
        REQUIRE(m.uvs.size() == m.positions.size());

        for (size_t i = 0; i < m.positions.size(); ++i) {
            const Vec3f& p = m.positions[i];
            const Vec3f& n = m.normals[i];
            const Vec2f& uv = m.uvs[i];
            const Vec3f& c = m.colors[i];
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

        for (size_t t = 0; t + 2u < m.indices.size(); t += 3u) {
            const uint32_t i0 = m.indices[t + 0u];
            const uint32_t i1 = m.indices[t + 1u];
            const uint32_t i2 = m.indices[t + 2u];
            const Vec3f& p0 = m.positions[i0];
            const Vec3f& p1 = m.positions[i1];
            const Vec3f& p2 = m.positions[i2];
            const Vec3f face_cross = Vec3f::Cross(p2 - p0, p1 - p0);
            CHECK(face_cross.LengthSquared() > 1e-6f);
            const Vec3f avg_n = m.normals[i0] + m.normals[i1] + m.normals[i2];
            const float winding_dot = face_cross.x * avg_n.x + face_cross.y * avg_n.y + face_cross.z * avg_n.z;
            CHECK(winding_dot > 0.0f);
        }
    };

    auto verify_deterministic = [](const MeshData& a, const MeshData& b) {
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
            CHECK(a.colors[i].x == b.colors[i].x);
            CHECK(a.colors[i].y == b.colors[i].y);
            CHECK(a.colors[i].z == b.colors[i].z);
        }
    };

    struct Bounds {
        float min_x = 1e9f, max_x = -1e9f;
        float min_y = 1e9f, max_y = -1e9f;
        float min_z = 1e9f, max_z = -1e9f;
        float max_r = 0.0f;
    };
    auto compute_bounds = [](const MeshData& m) {
        Bounds b;
        for (const Vec3f& p : m.positions) {
            b.min_x = std::min(b.min_x, p.x);
            b.max_x = std::max(b.max_x, p.x);
            b.min_y = std::min(b.min_y, p.y);
            b.max_y = std::max(b.max_y, p.y);
            b.min_z = std::min(b.min_z, p.z);
            b.max_z = std::max(b.max_z, p.z);
            b.max_r = std::max(b.max_r, std::sqrt(p.x * p.x + p.y * p.y));
        }
        return b;
    };

    const MeshData conifer = ProceduralModels::BuildConiferTreeMesh();
    const MeshData conifer_repeat = ProceduralModels::BuildConiferTreeMesh();
    const MeshData broadleaf = ProceduralModels::BuildBroadleafTreeMesh();
    const MeshData broadleaf_repeat = ProceduralModels::BuildBroadleafTreeMesh();

    verify_tree_mesh(conifer);
    verify_tree_mesh(broadleaf);
    verify_deterministic(conifer, conifer_repeat);
    verify_deterministic(broadleaf, broadleaf_repeat);

    const size_t conifer_tris = conifer.indices.size() / 3u;
    const size_t broadleaf_tris = broadleaf.indices.size() / 3u;
    // Practical triangle budgets for instanced forest rendering.
    CHECK(conifer_tris >= 500u);
    CHECK(conifer_tris <= 1400u);
    CHECK(broadleaf_tris >= 700u);
    CHECK(broadleaf_tris <= 1700u);

    const Bounds cb = compute_bounds(conifer);
    const Bounds bb = compute_bounds(broadleaf);

    SECTION("Temperate conifer has flared trunk, scalloped layered boughs, closed undersides, and spire taper") {
        CHECK(cb.min_z == Approx(0.0f).margin(1e-3f));
        CHECK(cb.max_z >= 530.0f);
        CHECK(cb.max_z <= 590.0f);
        CHECK(cb.max_r >= 145.0f);
        CHECK(cb.max_r <= 195.0f);

        float root_max_r = 0.0f;
        float mid_trunk_max_r = 0.0f;
        float lower_skirt_max_r = 0.0f;
        float lower_skirt_outer_min_r = 1e9f;
        float mid_crown_max_r = 0.0f;
        float upper_crown_max_r = 0.0f;
        float spire_max_r = 0.0f;
        float bark_min_r = 1.0f, bark_max_r = 0.0f;
        float needle_min_g = 1.0f, needle_max_g = 0.0f;
        float underside_green_sum = 0.0f;
        size_t underside_count = 0u;
        float upper_green_sum = 0.0f;
        size_t upper_count = 0u;

        for (size_t i = 0; i < conifer.positions.size(); ++i) {
            const Vec3f& p = conifer.positions[i];
            const Vec3f& n = conifer.normals[i];
            const Vec3f& c = conifer.colors[i];
            const float r = std::sqrt(p.x * p.x + p.y * p.y);
            const bool is_bark = (c.x > c.y && c.x > c.z);
            const bool is_foliage = (c.y > c.x && c.y > c.z);

            if (is_bark) {
                bark_min_r = std::min(bark_min_r, c.x);
                bark_max_r = std::max(bark_max_r, c.x);
                if (p.z <= 5.0f) {
                    root_max_r = std::max(root_max_r, r);
                }
                if (p.z >= 35.0f && p.z <= 65.0f) {
                    mid_trunk_max_r = std::max(mid_trunk_max_r, r);
                }
            }
            if (is_foliage) {
                needle_min_g = std::min(needle_min_g, c.y);
                needle_max_g = std::max(needle_max_g, c.y);
                if (p.z >= 85.0f && p.z <= 165.0f) {
                    lower_skirt_max_r = std::max(lower_skirt_max_r, r);
                    if (r >= 95.0f && p.z <= 120.0f) {
                        lower_skirt_outer_min_r = std::min(lower_skirt_outer_min_r, r);
                    }
                }
                if (p.z >= 260.0f && p.z <= 340.0f) {
                    mid_crown_max_r = std::max(mid_crown_max_r, r);
                }
                if (p.z >= 415.0f && p.z <= 490.0f) {
                    upper_crown_max_r = std::max(upper_crown_max_r, r);
                }
                if (p.z >= 525.0f) {
                    spire_max_r = std::max(spire_max_r, r);
                }
                if (n.z < -0.35f) {
                    underside_green_sum += c.y;
                    ++underside_count;
                }
                if (n.z > 0.35f && p.z >= 320.0f) {
                    upper_green_sum += c.y;
                    ++upper_count;
                }
            }
        }

        // Flared root collar vs narrower trunk shaft
        CHECK(root_max_r > mid_trunk_max_r + 8.0f);
        // Progressive conical taper to a pointed spire
        CHECK(lower_skirt_max_r > mid_crown_max_r + 18.0f);
        CHECK(mid_crown_max_r > upper_crown_max_r + 25.0f);
        CHECK(upper_crown_max_r > spire_max_r + 25.0f);
        CHECK(spire_max_r > 0.0f);
        CHECK(spire_max_r < 35.0f);
        // Scalloped bough rim (non-circular azimuth variation)
        REQUIRE(lower_skirt_outer_min_r < 1e8f);
        CHECK((lower_skirt_max_r - lower_skirt_outer_min_r) > 25.0f);
        // Closed shadowed undersides vs brighter sunlit upper boughs
        REQUIRE(underside_count >= 40u);
        REQUIRE(upper_count >= 40u);
        CHECK((upper_green_sum / static_cast<float>(upper_count)) >
              (underside_green_sum / static_cast<float>(underside_count)) + 0.14f);
        // Rich bark and needle material variation
        CHECK((bark_max_r - bark_min_r) > 0.05f);
        CHECK((needle_max_g - needle_min_g) > 0.18f);
    }

    SECTION("Temperate broadleaf has flared trunk, forked limbs, wide organic crown, and sunlit-to-shaded leaf coloring") {
        CHECK(bb.min_z == Approx(0.0f).margin(1e-3f));
        CHECK(bb.max_z >= 415.0f);
        CHECK(bb.max_z <= 470.0f);
        CHECK((bb.max_x - bb.min_x) >= 310.0f);
        CHECK((bb.max_y - bb.min_y) >= 285.0f);
        CHECK(bb.max_r <= 215.0f);
        // Distinct species silhouettes: conifer stands taller, broadleaf spreads wider across upper canopy
        CHECK(cb.max_z > bb.max_z + 75.0f);
        CHECK((bb.max_x - bb.min_x) > (cb.max_x - cb.min_x));

        float root_max_r = 0.0f;
        float mid_trunk_max_r = 0.0f;
        float fork_branch_max_r = 0.0f;
        float leaf_min_g = 1.0f, leaf_max_g = 0.0f;
        float upper_green_sum = 0.0f, upper_warm_sum = 0.0f;
        size_t upper_count = 0u;
        float lower_green_sum = 0.0f, lower_warm_sum = 0.0f;
        size_t lower_count = 0u;

        for (size_t i = 0; i < broadleaf.positions.size(); ++i) {
            const Vec3f& p = broadleaf.positions[i];
            const Vec3f& n = broadleaf.normals[i];
            const Vec3f& c = broadleaf.colors[i];
            const float r = std::sqrt(p.x * p.x + p.y * p.y);
            const bool is_bark = (c.x > c.y && c.x > c.z);
            const bool is_foliage = (c.y > c.x && c.y > c.z);

            if (is_bark) {
                if (p.z <= 5.0f) {
                    root_max_r = std::max(root_max_r, r);
                }
                if (p.z >= 75.0f && p.z <= 115.0f) {
                    mid_trunk_max_r = std::max(mid_trunk_max_r, r);
                }
                if (p.z >= 175.0f && p.z <= 255.0f) {
                    fork_branch_max_r = std::max(fork_branch_max_r, r);
                }
            }
            if (is_foliage && p.z >= 195.0f) {
                leaf_min_g = std::min(leaf_min_g, c.y);
                leaf_max_g = std::max(leaf_max_g, c.y);
                if (p.z >= 360.0f && n.z > 0.20f) {
                    upper_green_sum += c.y;
                    upper_warm_sum += (c.x - c.z);
                    ++upper_count;
                }
                if (p.z <= 255.0f && n.z < -0.20f) {
                    lower_green_sum += c.y;
                    lower_warm_sum += (c.x - c.z);
                    ++lower_count;
                }
            }
        }

        // Flared root buttresses and wide forked limbs reaching out under the crown
        CHECK(root_max_r > mid_trunk_max_r + 12.0f);
        CHECK(fork_branch_max_r > 70.0f);
        // Sunlit warm upper foliage vs cool deeply shaded lower underside foliage
        REQUIRE(upper_count >= 25u);
        REQUIRE(lower_count >= 25u);
        CHECK((leaf_max_g - leaf_min_g) > 0.18f);
        CHECK((upper_green_sum / static_cast<float>(upper_count)) >
              (lower_green_sum / static_cast<float>(lower_count)) + 0.12f);
        CHECK((upper_warm_sum / static_cast<float>(upper_count)) >
              (lower_warm_sum / static_cast<float>(lower_count)) + 0.04f);
    }
}

TEST_CASE("All native tree families and within-family variants have valid winding, grounding, natural silhouettes, and color variation",
          "[presentation_3d][models][trees]") {
    auto verify_mesh_and_winding = [](const MeshData& m) {
        REQUIRE(m.IsValid());
        REQUIRE_FALSE(m.positions.empty());
        REQUIRE_FALSE(m.indices.empty());
        REQUIRE((m.indices.size() % 3u) == 0u);
        REQUIRE(m.colors.size() == m.positions.size());
        REQUIRE(m.uvs.size() == m.positions.size());

        for (size_t i = 0; i < m.positions.size(); ++i) {
            const Vec3f& p = m.positions[i];
            const Vec3f& n = m.normals[i];
            const Vec2f& uv = m.uvs[i];
            const Vec3f& c = m.colors[i];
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

        for (size_t t = 0; t + 2u < m.indices.size(); t += 3u) {
            const uint32_t i0 = m.indices[t + 0u];
            const uint32_t i1 = m.indices[t + 1u];
            const uint32_t i2 = m.indices[t + 2u];
            const Vec3f& p0 = m.positions[i0];
            const Vec3f& p1 = m.positions[i1];
            const Vec3f& p2 = m.positions[i2];
            const Vec3f face_cross = Vec3f::Cross(p2 - p0, p1 - p0);
            CHECK(face_cross.LengthSquared() > 1e-6f);
            const Vec3f avg_n = m.normals[i0] + m.normals[i1] + m.normals[i2];
            const float winding_dot = face_cross.x * avg_n.x + face_cross.y * avg_n.y + face_cross.z * avg_n.z;
            CHECK(winding_dot > 0.0f);
        }
    };

    struct Bounds {
        float min_x = 1e9f, max_x = -1e9f;
        float min_y = 1e9f, max_y = -1e9f;
        float min_z = 1e9f, max_z = -1e9f;
        float max_r = 0.0f;
    };
    auto compute_bounds = [](const MeshData& m) {
        Bounds b;
        for (const Vec3f& p : m.positions) {
            b.min_x = std::min(b.min_x, p.x);
            b.max_x = std::max(b.max_x, p.x);
            b.min_y = std::min(b.min_y, p.y);
            b.max_y = std::max(b.max_y, p.y);
            b.min_z = std::min(b.min_z, p.z);
            b.max_z = std::max(b.max_z, p.z);
            b.max_r = std::max(b.max_r, std::sqrt(p.x * p.x + p.y * p.y));
        }
        return b;
    };

    auto meshes_identical = [](const MeshData& a, const MeshData& b) {
        if (a.positions.size() != b.positions.size() || a.indices != b.indices) return false;
        for (size_t i = 0; i < a.positions.size(); ++i) {
            if (a.positions[i].x != b.positions[i].x ||
                a.positions[i].y != b.positions[i].y ||
                a.positions[i].z != b.positions[i].z ||
                a.colors[i].x != b.colors[i].x ||
                a.colors[i].y != b.colors[i].y ||
                a.colors[i].z != b.colors[i].z) {
                return false;
            }
        }
        return true;
    };

    SECTION("Upright temperate deciduous (BuildTreeMesh) has flared trunk, ascending limbs, and distinct silhouette from broadleaf oak") {
        const MeshData tree0 = ProceduralModels::BuildTreeMesh(0);
        const MeshData oak0 = ProceduralModels::BuildBroadleafTreeMesh(0);
        verify_mesh_and_winding(tree0);
        const Bounds tb = compute_bounds(tree0);
        const Bounds ob = compute_bounds(oak0);
        CHECK(tb.min_z == Approx(0.0f).margin(1e-3f));
        CHECK(tb.max_z >= 455.0f);
        CHECK(tb.max_z <= 525.0f);
        CHECK(tb.max_z > ob.max_z + 15.0f);
        CHECK((tb.max_x - tb.min_x) < (ob.max_x - ob.min_x));

        float root_max_r = 0.0f;
        float mid_trunk_max_r = 0.0f;
        float leaf_min_g = 1.0f, leaf_max_g = 0.0f;
        for (size_t i = 0; i < tree0.positions.size(); ++i) {
            const Vec3f& p = tree0.positions[i];
            const Vec3f& c = tree0.colors[i];
            const float r = std::sqrt(p.x * p.x + p.y * p.y);
            if (c.x > c.y && c.x > c.z) {
                if (p.z <= 5.0f) root_max_r = std::max(root_max_r, r);
                if (p.z >= 75.0f && p.z <= 125.0f) mid_trunk_max_r = std::max(mid_trunk_max_r, r);
            } else if (c.y > c.x && c.y > c.z) {
                leaf_min_g = std::min(leaf_min_g, c.y);
                leaf_max_g = std::max(leaf_max_g, c.y);
            }
        }
        CHECK(root_max_r > mid_trunk_max_r + 10.0f);
        CHECK((leaf_max_g - leaf_min_g) > 0.16f);
    }

    SECTION("Dying tree has exposed crooked limbs and sparse senescent autumn foliage") {
        const MeshData dying = ProceduralModels::BuildDyingTreeMesh(0);
        verify_mesh_and_winding(dying);
        const Bounds b = compute_bounds(dying);
        CHECK(b.min_z == Approx(0.0f).margin(1e-3f));
        CHECK(b.max_z >= 450.0f);
        CHECK(b.max_z <= 525.0f);
        CHECK((b.max_x - b.min_x) >= 240.0f);
        CHECK((b.max_y - b.min_y) >= 180.0f);

        float root_max_r = 0.0f;
        float mid_trunk_max_r = 0.0f;
        float bare_limb_max_r = 0.0f;
        float autumn_r_min = 1.0f, autumn_r_max = 0.0f;
        size_t autumn_verts = 0u;
        for (size_t i = 0; i < dying.positions.size(); ++i) {
            const Vec3f& p = dying.positions[i];
            const Vec3f& c = dying.colors[i];
            const float r = std::sqrt(p.x * p.x + p.y * p.y);
            const bool is_autumn_leaf = (c.x > 0.40f && c.y > 0.18f && c.x > c.y + 0.08f && c.z < 0.25f);
            if (is_autumn_leaf && p.z >= 210.0f) {
                autumn_r_min = std::min(autumn_r_min, c.x);
                autumn_r_max = std::max(autumn_r_max, c.x);
                ++autumn_verts;
            } else {
                if (p.z <= 5.0f) root_max_r = std::max(root_max_r, r);
                if (p.z >= 100.0f && p.z <= 150.0f) mid_trunk_max_r = std::max(mid_trunk_max_r, r);
                if (p.z >= 260.0f) bare_limb_max_r = std::max(bare_limb_max_r, r);
            }
        }
        CHECK(root_max_r > mid_trunk_max_r + 10.0f);
        CHECK(bare_limb_max_r > 100.0f);
        CHECK(autumn_verts >= 100u);
        CHECK((autumn_r_max - autumn_r_min) > 0.15f);
    }

    SECTION("Dead tree has flared weathered trunk and 3D multi-quadrant crooked branches") {
        const MeshData dead = ProceduralModels::BuildDeadTreeMesh(0);
        verify_mesh_and_winding(dead);
        const Bounds b = compute_bounds(dead);
        CHECK(b.min_z == Approx(0.0f).margin(1e-3f));
        CHECK(b.max_z >= 455.0f);
        CHECK(b.max_z <= 525.0f);
        // Must span both X and Y (genuinely 3D, not planar XZ sticks).
        CHECK((b.max_x - b.min_x) >= 220.0f);
        CHECK((b.max_y - b.min_y) >= 170.0f);

        float bark_min_r = 1.0f, bark_max_r = 0.0f;
        bool has_green_foliage = false;
        for (const Vec3f& c : dead.colors) {
            bark_min_r = std::min(bark_min_r, c.x);
            bark_max_r = std::max(bark_max_r, c.x);
            if (c.y > c.x + 0.05f && c.y > c.z + 0.05f) {
                has_green_foliage = true;
            }
        }
        CHECK_FALSE(has_green_foliage);
        CHECK((bark_max_r - bark_min_r) > 0.10f);
    }

    SECTION("Palm tree has curved leaning trunk, crownshaft/coconuts, and arched 3D V-folded fronds") {
        const MeshData palm = ProceduralModels::BuildPalmTreeMesh(0);
        verify_mesh_and_winding(palm);
        const Bounds b = compute_bounds(palm);
        CHECK(b.min_z == Approx(0.0f).margin(1e-3f));
        CHECK(b.max_z >= 565.0f);
        CHECK(b.max_z <= 675.0f);
        CHECK(b.max_r >= 220.0f);
        CHECK(b.max_r <= 340.0f);

        // Trunk curves away from (0,0) as it rises.
        float upper_trunk_x_sum = 0.0f;
        size_t upper_trunk_count = 0u;
        size_t upward_frond_verts = 0u;
        size_t downward_frond_verts = 0u;
        float frond_min_g = 1.0f, frond_max_g = 0.0f;
        for (size_t i = 0; i < palm.positions.size(); ++i) {
            const Vec3f& p = palm.positions[i];
            const Vec3f& n = palm.normals[i];
            const Vec3f& c = palm.colors[i];
            if (c.x > c.y && p.z >= 420.0f && p.z <= 530.0f) {
                upper_trunk_x_sum += p.x;
                ++upper_trunk_count;
            }
            if (c.y > c.x && c.y > c.z && p.z >= 440.0f) {
                frond_min_g = std::min(frond_min_g, c.y);
                frond_max_g = std::max(frond_max_g, c.y);
                if (n.z > 0.25f) ++upward_frond_verts;
                if (n.z < -0.25f) ++downward_frond_verts;
            }
        }
        REQUIRE(upper_trunk_count >= 10u);
        CHECK(std::abs(upper_trunk_x_sum / static_cast<float>(upper_trunk_count)) > 15.0f);
        CHECK(upward_frond_verts >= 80u);
        CHECK(downward_frond_verts >= 80u);
        CHECK((frond_max_g - frond_min_g) > 0.18f);
    }

    SECTION("Cactus has fluted ribbed stem, 3D curved elbow arms, rounded dome crowns, and ridge-to-pleat shading") {
        const MeshData cactus = ProceduralModels::BuildCactusTreeMesh(0);
        verify_mesh_and_winding(cactus);
        const Bounds b = compute_bounds(cactus);
        CHECK(b.min_z == Approx(0.0f).margin(1e-3f));
        CHECK(b.max_z >= 460.0f);
        CHECK(b.max_z <= 530.0f);
        // 3D arms spread in both X and Y.
        CHECK((b.max_x - b.min_x) >= 200.0f);
        CHECK((b.max_y - b.min_y) >= 120.0f);

        float stem_min_r = 1e9f, stem_max_r = 0.0f;
        float green_min = 1.0f, green_max = 0.0f;
        bool has_dome_slope_normals = false;
        for (size_t i = 0; i < cactus.positions.size(); ++i) {
            const Vec3f& p = cactus.positions[i];
            const Vec3f& n = cactus.normals[i];
            const Vec3f& c = cactus.colors[i];
            const float r = std::sqrt(p.x * p.x + p.y * p.y);
            green_min = std::min(green_min, c.y);
            green_max = std::max(green_max, c.y);
            if (p.z >= 140.0f && p.z <= 170.0f && r < 65.0f) {
                stem_min_r = std::min(stem_min_r, r);
                stem_max_r = std::max(stem_max_r, r);
            }
            if (p.z >= b.max_z - 32.0f && n.z > 0.30f && n.z < 0.92f) {
                has_dome_slope_normals = true;
            }
        }
        // Vertical saguaro fluting modulates stem radius cleanly.
        REQUIRE(stem_min_r < 1e8f);
        CHECK((stem_max_r - stem_min_r) > 5.0f);
        CHECK(has_dome_slope_normals);
        CHECK((green_max - green_min) > 0.14f);
    }

    SECTION("Within-family variants 0..2 are valid, grounded, deterministic, and measurably distinct across every tree family") {
        using TreeBuilderFn = MeshData (*)(uint32_t);
        const std::array<TreeBuilderFn, 7> builders = {{
            &ProceduralModels::BuildTreeMesh,
            &ProceduralModels::BuildBroadleafTreeMesh,
            &ProceduralModels::BuildConiferTreeMesh,
            &ProceduralModels::BuildDyingTreeMesh,
            &ProceduralModels::BuildDeadTreeMesh,
            &ProceduralModels::BuildPalmTreeMesh,
            &ProceduralModels::BuildCactusTreeMesh,
        }};

        for (TreeBuilderFn build : builders) {
            const MeshData v0 = build(0);
            const MeshData v1 = build(1);
            const MeshData v2 = build(2);
            const MeshData v3 = build(3);
            for (const MeshData& m : {v0, v1, v2}) {
                verify_mesh_and_winding(m);
                const Bounds b = compute_bounds(m);
                CHECK(b.min_z == Approx(0.0f).margin(1e-3f));
                CHECK(b.max_z >= 390.0f);
                CHECK(b.max_z <= 700.0f);
                const size_t tris = m.indices.size() / 3u;
                CHECK(tris >= 300u);
                CHECK(tris <= 2200u);
            }
            // Deterministic wrap-around & distinct within-family silhouettes/palettes.
            CHECK(meshes_identical(v0, v3));
            CHECK_FALSE(meshes_identical(v0, v1));
            CHECK_FALSE(meshes_identical(v1, v2));
            CHECK_FALSE(meshes_identical(v0, v2));
        }
    }

    SECTION("Production native tree family and variant selectors match OpenTTD routing and distribute all 21 registrations") {
        // Growth stage overrides (OpenTTD TreeGrowthStage::Dying1=4, Dying2=5, Dead=6).
        for (uint32_t tree_type : {0x00u, 0x01u, 0x02u, 0x0Cu, 0x14u, 0x1Bu, 0x1Cu}) {
            CHECK(ProceduralModels::SelectNativeTreeFamily(tree_type, 4u, false, false) == NativeTreeFamily::Dying);
            CHECK(ProceduralModels::SelectNativeTreeFamily(tree_type, 5u, true, false) == NativeTreeFamily::Dying);
            CHECK(ProceduralModels::SelectNativeTreeFamily(tree_type, 6u, false, true) == NativeTreeFamily::Dead);
        }

        // Desert & cactus (TREE_CACTUS = 0x1B).
        CHECK(ProceduralModels::SelectNativeTreeFamily(0x1Bu, 3u, false, false) == NativeTreeFamily::Cactus);
        CHECK(ProceduralModels::SelectNativeTreeFamily(0x02u, 3u, true, false) == NativeTreeFamily::Cactus);

        // Rainforest (0x14..0x1A) & sub-tropical non-desert (0x1C..0x1F) -> Palm.
        for (uint32_t t = 0x14u; t <= 0x1Au; ++t) {
            CHECK(ProceduralModels::SelectNativeTreeFamily(t, 3u, false, false) == NativeTreeFamily::Palm);
        }
        for (uint32_t t = 0x1Cu; t <= 0x1Fu; ++t) {
            CHECK(ProceduralModels::SelectNativeTreeFamily(t, 3u, false, false) == NativeTreeFamily::Palm);
        }
        CHECK(ProceduralModels::SelectNativeTreeFamily(0x02u, 3u, false, true) == NativeTreeFamily::Palm);

        // Sub-Arctic (0x0C..0x13) & temperate multiples of 3 -> Conifer.
        for (uint32_t t = 0x0Cu; t <= 0x13u; ++t) {
            CHECK(ProceduralModels::SelectNativeTreeFamily(t, 3u, false, false) == NativeTreeFamily::Conifer);
        }
        for (uint32_t t : {0x00u, 0x03u, 0x06u, 0x09u}) {
            CHECK(ProceduralModels::SelectNativeTreeFamily(t, 3u, false, false) == NativeTreeFamily::Conifer);
        }

        // Remaining odd temperate -> Broadleaf; remaining even temperate -> TemperateDeciduous.
        for (uint32_t t : {0x01u, 0x05u, 0x07u, 0x0Bu}) {
            CHECK(ProceduralModels::SelectNativeTreeFamily(t, 3u, false, false) == NativeTreeFamily::Broadleaf);
        }
        for (uint32_t t : {0x02u, 0x04u, 0x08u, 0x0Au}) {
            CHECK(ProceduralModels::SelectNativeTreeFamily(t, 3u, false, false) == NativeTreeFamily::TemperateDeciduous);
        }

        // Deterministic variant selection with balanced distribution across tiles & tree indices.
        std::array<uint32_t, ProceduralModels::kTreeVariantCount> cactus_counts{};
        uint32_t multi_tree_varied_tiles = 0u;
        for (int32_t y = 0; y < 32; ++y) {
            for (int32_t x = 0; x < 32; ++x) {
                const uint32_t v0 = ProceduralModels::SelectNativeTreeVariant(0x1Bu, x, y, 0u);
                const uint32_t v0_repeat = ProceduralModels::SelectNativeTreeVariant(0x1Bu, x, y, 0u);
                REQUIRE(v0 < ProceduralModels::kTreeVariantCount);
                CHECK(v0 == v0_repeat);
                ++cactus_counts[v0];

                const uint32_t t0 = ProceduralModels::SelectNativeTreeVariant(0x01u, x, y, 0u);
                const uint32_t t1 = ProceduralModels::SelectNativeTreeVariant(0x01u, x, y, 1u);
                const uint32_t t2 = ProceduralModels::SelectNativeTreeVariant(0x01u, x, y, 2u);
                const uint32_t t3 = ProceduralModels::SelectNativeTreeVariant(0x01u, x, y, 3u);
                if (t0 != t1 || t1 != t2 || t2 != t3) {
                    ++multi_tree_varied_tiles;
                }
            }
        }
        for (uint32_t count : cactus_counts) {
            CHECK(count > 260u);  // > 25% of 1024 tiles per variant
        }
        CHECK(multi_tree_varied_tiles > 950u);

        // Verify all 7 families x 3 variants = 21 registrations via BuildNativeTreeMesh.
        for (uint32_t f = 0u; f < ProceduralModels::kNativeTreeFamilyCount; ++f) {
            const auto family = static_cast<NativeTreeFamily>(f);
            const MeshData m0 = ProceduralModels::BuildNativeTreeMesh(family, 0u);
            const MeshData m1 = ProceduralModels::BuildNativeTreeMesh(family, 1u);
            const MeshData m2 = ProceduralModels::BuildNativeTreeMesh(family, 2u);
            verify_mesh_and_winding(m0);
            verify_mesh_and_winding(m1);
            verify_mesh_and_winding(m2);
            CHECK_FALSE(meshes_identical(m0, m1));
            CHECK_FALSE(meshes_identical(m1, m2));
            CHECK_FALSE(meshes_identical(m0, m2));
        }
        CHECK(meshes_identical(
            ProceduralModels::BuildNativeTreeMesh(NativeTreeFamily::TemperateDeciduous, 1u),
            ProceduralModels::BuildTreeMesh(1u)));
        CHECK(meshes_identical(
            ProceduralModels::BuildNativeTreeMesh(NativeTreeFamily::Broadleaf, 2u),
            ProceduralModels::BuildBroadleafTreeMesh(2u)));
        CHECK(meshes_identical(
            ProceduralModels::BuildNativeTreeMesh(NativeTreeFamily::Conifer, 1u),
            ProceduralModels::BuildConiferTreeMesh(1u)));
        CHECK(meshes_identical(
            ProceduralModels::BuildNativeTreeMesh(NativeTreeFamily::Dying, 2u),
            ProceduralModels::BuildDyingTreeMesh(2u)));
        CHECK(meshes_identical(
            ProceduralModels::BuildNativeTreeMesh(NativeTreeFamily::Dead, 1u),
            ProceduralModels::BuildDeadTreeMesh(1u)));
        CHECK(meshes_identical(
            ProceduralModels::BuildNativeTreeMesh(NativeTreeFamily::Palm, 2u),
            ProceduralModels::BuildPalmTreeMesh(2u)));
        CHECK(meshes_identical(
            ProceduralModels::BuildNativeTreeMesh(NativeTreeFamily::Cactus, 1u),
            ProceduralModels::BuildCactusTreeMesh(1u)));
    }
}

TEST_CASE("Town fountain procedural model is paved, deterministic, grounded, and distinct from town park",
          "[presentation_3d][models][town_buildings]") {
    const MeshData fountain = ProceduralModels::BuildTownFountainMesh();
    const MeshData fountain_repeat = ProceduralModels::BuildTownFountainMesh();
    const MeshData park = ProceduralModels::BuildTownParkMesh();

    REQUIRE(fountain.IsValid());
    REQUIRE(fountain.positions.size() == fountain_repeat.positions.size());
    REQUIRE(fountain.indices == fountain_repeat.indices);
    REQUIRE(fountain.colors.size() == fountain.positions.size());
    REQUIRE(fountain.positions.size() != park.positions.size());

    float min_x = 1e9f, max_x = -1e9f;
    float min_y = 1e9f, max_y = -1e9f;
    float min_z = 1e9f, max_z = -1e9f;
    bool has_water_blue = false;

    for (size_t i = 0; i < fountain.positions.size(); ++i) {
        const Vec3f& p = fountain.positions[i];
        const Vec3f& n = fountain.normals[i];
        const Vec3f& c = fountain.colors[i];
        REQUIRE(std::isfinite(p.x));
        REQUIRE(std::isfinite(p.y));
        REQUIRE(std::isfinite(p.z));
        CHECK(n.Length() == Approx(1.0f).margin(1e-3f));
        CHECK(c.x >= 0.0f);
        CHECK(c.x <= 1.0f);
        CHECK(c.y >= 0.0f);
        CHECK(c.y <= 1.0f);
        CHECK(c.z >= 0.0f);
        CHECK(c.z <= 1.0f);

        min_x = std::min(min_x, p.x);
        max_x = std::max(max_x, p.x);
        min_y = std::min(min_y, p.y);
        max_y = std::max(max_y, p.y);
        min_z = std::min(min_z, p.z);
        max_z = std::max(max_z, p.z);

        // Paved concrete square semantics (OpenTTD HouseID 10): no grass lawn slab.
        const bool looks_like_grass = (c.y > 0.35f && c.y > c.x * 1.35f && c.y > c.z * 1.35f);
        CHECK_FALSE(looks_like_grass);
        if (c.z > 0.70f && c.z > c.x * 1.25f) {
            has_water_blue = true;
        }
    }

    CHECK(min_z == Approx(0.0f).margin(1e-3f));
    CHECK(max_z >= 360.0f);
    CHECK(max_z <= 500.0f);
    CHECK((max_x - min_x) >= 850.0f);
    CHECK((max_x - min_x) <= 1100.0f);
    CHECK((max_y - min_y) >= 850.0f);
    CHECK((max_y - min_y) <= 1100.0f);
    CHECK(has_water_blue);
}

TEST_CASE("Road vehicle procedural models have valid geometry, ground contact, envelopes, and cargo-distinct bodies",
          "[presentation_3d][models][road_vehicles]") {
    struct Bounds {
        float min_x = 1e9f, max_x = -1e9f;
        float min_y = 1e9f, max_y = -1e9f;
        float min_z = 1e9f, max_z = -1e9f;
    };
    auto compute_bounds = [](const MeshData& m) {
        Bounds b;
        for (const Vec3f& p : m.positions) {
            b.min_x = std::min(b.min_x, p.x);
            b.max_x = std::max(b.max_x, p.x);
            b.min_y = std::min(b.min_y, p.y);
            b.max_y = std::max(b.max_y, p.y);
            b.min_z = std::min(b.min_z, p.z);
            b.max_z = std::max(b.max_z, p.z);
        }
        return b;
    };

    SECTION("Bus mesh has raked windshield, side window rows, curb-side doors, lamps, crowned roof, and grounded axles") {
        const MeshData bus = ProceduralModels::BuildBusMesh();
        REQUIRE(CountInvalidVesselVertices(bus) == 0u);
        CHECK(MeshesBitIdentical(bus, ProceduralModels::BuildBusMesh()));

        const size_t tri_count = bus.indices.size() / 3u;
        CHECK(tri_count >= 1000u);
        CHECK(tri_count <= 2400u);

        const Bounds b = compute_bounds(bus);
        CHECK((b.max_x - b.min_x) >= 420.0f);
        CHECK((b.max_x - b.min_x) <= 465.0f);
        CHECK((b.max_y - b.min_y) >= 190.0f);
        CHECK((b.max_y - b.min_y) <= 212.0f);
        CHECK(std::abs(b.min_y) <= 106.0f);
        CHECK(std::abs(b.max_y) <= 106.0f);
        CHECK(b.min_z == Approx(0.0f).margin(1e-2f));
        CHECK(b.max_z >= 185.0f);
        CHECK(b.max_z <= 205.0f);

        size_t front_tire_contact = 0u;
        size_t rear_tire_contact = 0u;
        size_t stray_low_verts = 0u;
        bool has_raked_windshield = false;
        bool has_left_side_windows = false;
        bool has_right_side_windows = false;
        bool has_curb_lower_door_glass = false;
        bool has_offside_lower_door_glass = false;
        bool has_front_headlights = false;
        bool has_rear_taillights = false;
        float roof_top_half_y = 0.0f;

        for (size_t i = 0; i < bus.positions.size(); ++i) {
            const Vec3f& p = bus.positions[i];
            const Vec3f& n = bus.normals[i];
            const Vec3f& c = bus.colors[i];

            if (p.z < 5.0f) {
                if (std::abs(p.x - 132.0f) < 35.0f && std::abs(p.y) > 60.0f) {
                    ++front_tire_contact;
                } else if (std::abs(p.x + 132.0f) < 35.0f && std::abs(p.y) > 60.0f) {
                    ++rear_tire_contact;
                } else {
                    ++stray_low_verts;
                }
            }
            const bool is_glass = (c.z > c.x + 0.15f && c.z < 0.50f);
            if (is_glass && p.x > 192.0f && p.z >= 104.0f && p.z <= 156.0f && n.x > 0.80f && n.z > 0.10f) {
                has_raked_windshield = true;
            }
            if (is_glass && p.z >= 110.0f && p.z <= 155.0f && p.x > -200.0f && p.x < 185.0f) {
                if (p.y < -88.0f) has_left_side_windows = true;
                if (p.y > 88.0f) has_right_side_windows = true;
            }
            if (is_glass && p.z >= 55.0f && p.z <= 92.0f && p.x > -30.0f && p.x < 190.0f) {
                if (p.y > 88.0f) has_curb_lower_door_glass = true;
                if (p.y < -88.0f) has_offside_lower_door_glass = true;
            }
            if (p.x > 208.0f && c.x > 0.90f && c.y > 0.90f && c.z > 0.60f) {
                has_front_headlights = true;
            }
            if (p.x < -215.0f && c.x > 0.85f && c.y < 0.25f && c.z < 0.25f) {
                has_rear_taillights = true;
            }
            if (p.z >= 174.0f && p.z <= 176.0f) {
                roof_top_half_y = std::max(roof_top_half_y, std::abs(p.y));
            }
        }

        CHECK(front_tire_contact >= 4u);
        CHECK(rear_tire_contact >= 4u);
        CHECK(stray_low_verts == 0u);
        CHECK(has_raked_windshield);
        CHECK(has_left_side_windows);
        CHECK(has_right_side_windows);
        CHECK(has_curb_lower_door_glass);
        CHECK_FALSE(has_offside_lower_door_glass);
        CHECK(has_front_headlights);
        CHECK(has_rear_taillights);
        // Crowned roof narrows cleanly relative to the 90 cm beltline half-width.
        CHECK(roof_top_half_y > 65.0f);
        CHECK(roof_top_half_y < 82.0f);

        // Regression checks for road-vehicle realism fixes:
        // 1. Tires & hubs stay tucked inside the 90 cm bus flank (no wheel poke outside body).
        // 2. Rear drive axle carries dual tires (inner |y| < 75 and outer |y| > 75); front steer is single-track.
        // 3. Blue livery stripe does not intersect curb-side (+Y) boarding door openings.
        // 4. Windshield carries a dark center divider mullion.
        size_t protruding_wheel_verts = 0u;
        bool rear_inner_tire = false;
        bool rear_outer_tire = false;
        size_t stripe_door_overlap = 0u;
        size_t door_past_raked_nose = 0u;
        bool has_windshield_mullion = false;
        for (size_t i = 0; i < bus.positions.size(); ++i) {
            const Vec3f& p = bus.positions[i];
            const Vec3f& n = bus.normals[i];
            const Vec3f& c = bus.colors[i];
            const bool near_axle = (std::abs(p.x - 132.0f) < 29.0f || std::abs(p.x + 132.0f) < 29.0f);
            if (near_axle && p.z < 50.0f && std::abs(p.y) > 90.5f) {
                ++protruding_wheel_verts;
            }
            if (p.z < 5.0f && std::abs(p.x + 132.0f) < 35.0f) {
                if (std::abs(p.y) > 60.0f && std::abs(p.y) < 75.0f) rear_inner_tire = true;
                if (std::abs(p.y) >= 75.0f && std::abs(p.y) <= 90.0f) rear_outer_tire = true;
            }
            const bool is_blue_stripe = (c.z > 0.75f && c.x < 0.25f && c.y > 0.30f && c.y < 0.50f);
            if (is_blue_stripe && p.y > 89.0f && p.z > 74.0f && p.z < 90.0f) {
                if ((p.x > 172.0f && p.x < 195.0f) || (p.x > -16.0f && p.x < 28.0f)) {
                    ++stripe_door_overlap;
                }
            }
            // Curb-side door & flank glazing (y > 89.5, z in 102..156, excluding mirrors at y > 93) must stay behind the raked nose.
            if (p.y > 89.5f && p.y < 93.0f && p.z >= 102.0f && p.z <= 156.0f) {
                const float raked_x_max = 208.0f - 12.0f * (p.z - 102.0f) / 54.0f;
                if (p.x > raked_x_max + 0.1f) {
                    ++door_past_raked_nose;
                }
            }
            const bool is_dark_trim = (c.x < 0.28f && c.y < 0.28f && c.z < 0.32f);
            if (is_dark_trim && std::abs(p.y) < 3.0f && p.x > 195.0f && p.z >= 103.0f && p.z <= 155.0f &&
                n.x > 0.80f && n.z > 0.10f) {
                has_windshield_mullion = true;
            }
        }
        CHECK(protruding_wheel_verts == 0u);
        CHECK(rear_inner_tire);
        CHECK(rear_outer_tire);
        CHECK(stripe_door_overlap == 0u);
        CHECK(door_past_raked_nose == 0u);
        CHECK(has_windshield_mullion);
    }

    SECTION("Truck meshes are valid, grounded on 3 axles, and structurally distinct per cargo class") {
        const std::array<uint8_t, 5> kCargoSlots = {1u, 3u, 5u, 7u, 8u};
        std::vector<MeshData> trucks;
        trucks.reserve(kCargoSlots.size());

        for (uint8_t slot : kCargoSlots) {
            MeshData truck = ProceduralModels::BuildTruckMesh(slot);
            REQUIRE(CountInvalidVesselVertices(truck) == 0u);
            CHECK(MeshesBitIdentical(truck, ProceduralModels::BuildTruckMesh(slot)));

            const size_t tri_count = truck.indices.size() / 3u;
            CHECK(tri_count >= 1100u);
            CHECK(tri_count <= 2500u);

            const Bounds b = compute_bounds(truck);
            CHECK((b.max_x - b.min_x) >= 420.0f);
            CHECK((b.max_x - b.min_x) <= 460.0f);
            CHECK((b.max_y - b.min_y) >= 190.0f);
            CHECK((b.max_y - b.min_y) <= 212.0f);
            CHECK(std::abs(b.min_y) <= 106.0f);
            CHECK(std::abs(b.max_y) <= 106.0f);
            CHECK(b.min_z == Approx(0.0f).margin(1e-2f));
            CHECK(b.max_z >= 195.0f);
            CHECK(b.max_z <= 215.0f);

            size_t front_contact = 0u;
            size_t mid_contact = 0u;
            size_t rear_contact = 0u;
            size_t stray_low = 0u;
            bool has_raked_cab_windshield = false;
            bool has_headlights = false;
            bool has_taillights = false;

            for (size_t i = 0; i < truck.positions.size(); ++i) {
                const Vec3f& p = truck.positions[i];
                const Vec3f& n = truck.normals[i];
                const Vec3f& c = truck.colors[i];
                if (p.z < 5.0f) {
                    if (std::abs(p.x - 144.0f) < 35.0f && std::abs(p.y) > 60.0f) ++front_contact;
                    else if (std::abs(p.x + 76.0f) < 35.0f && std::abs(p.y) > 60.0f) ++mid_contact;
                    else if (std::abs(p.x + 154.0f) < 35.0f && std::abs(p.y) > 60.0f) ++rear_contact;
                    else ++stray_low;
                }
                if (c.z > c.x + 0.15f && c.z < 0.50f && p.x > 190.0f && p.z >= 112.0f && p.z <= 156.0f &&
                    n.x > 0.80f && n.z > 0.10f) {
                    has_raked_cab_windshield = true;
                }
                if (p.x > 215.0f && c.x > 0.90f && c.y > 0.90f && c.z > 0.60f) {
                    has_headlights = true;
                }
                if (p.x < -216.0f && c.x > 0.85f && c.y < 0.25f && c.z < 0.25f) {
                    has_taillights = true;
                }
            }

            CHECK(front_contact >= 4u);
            CHECK(mid_contact >= 4u);
            CHECK(rear_contact >= 4u);
            CHECK(stray_low == 0u);
            CHECK(has_raked_cab_windshield);
            CHECK(has_headlights);
            CHECK(has_taillights);

            trucks.push_back(std::move(truck));
        }

        const MeshData& coal = trucks[0];
        const MeshData& tanker = trucks[1];
        const MeshData& goods = trucks[2];
        const MeshData& timber = trucks[3];
        const MeshData& ore = trucks[4];

        // Every cargo archetype produces a distinct mesh.
        CHECK_FALSE(MeshesBitIdentical(coal, tanker));
        CHECK_FALSE(MeshesBitIdentical(coal, goods));
        CHECK_FALSE(MeshesBitIdentical(coal, timber));
        CHECK_FALSE(MeshesBitIdentical(coal, ore));
        CHECK_FALSE(MeshesBitIdentical(tanker, goods));
        CHECK_FALSE(MeshesBitIdentical(tanker, timber));
        CHECK_FALSE(MeshesBitIdentical(goods, timber));

        // Distinct structural geometry across body types.
        CHECK(coal.indices.size() != tanker.indices.size());
        CHECK(tanker.indices.size() != goods.indices.size());
        CHECK(timber.indices.size() != coal.indices.size());

        auto count_curved_cargo_verts = [](const MeshData& m) {
            size_t count = 0u;
            for (size_t i = 0; i < m.positions.size(); ++i) {
                const Vec3f& p = m.positions[i];
                const Vec3f& n = m.normals[i];
                if (p.x < 50.0f && p.z > 75.0f && std::abs(n.y) > 0.25f && std::abs(n.z) > 0.25f) {
                    ++count;
                }
            }
            return count;
        };
        auto cargo_max_z = [](const MeshData& m) {
            float mz = -1e9f;
            for (const Vec3f& p : m.positions) {
                if (p.x < 50.0f) {
                    mz = std::max(mz, p.z);
                }
            }
            return mz;
        };

        // Tanker and timber carry cylindrical curved cargo forms; enclosed box van is flat-sided and taller.
        CHECK(count_curved_cargo_verts(tanker) >= 100u);
        CHECK(count_curved_cargo_verts(timber) >= 100u);
        CHECK(count_curved_cargo_verts(goods) == 0u);
        CHECK(cargo_max_z(goods) > cargo_max_z(coal) + 10.0f);

        // Mail van (slot 2) also satisfies validity/bounds and carries distinct livery from goods (slot 5).
        const MeshData mail = ProceduralModels::BuildTruckMesh(2u);
        REQUIRE(CountInvalidVesselVertices(mail) == 0u);
        CHECK(mail.indices.size() == goods.indices.size());
        CHECK_FALSE(MeshesBitIdentical(mail, goods));

        // Dual rear tandem wheels: both mid (-76) and rear (-154) axles have inner (60..75) and outer (75..90) tires.
        bool mid_inner = false, mid_outer = false, rear_inner = false, rear_outer = false;
        for (const Vec3f& p : coal.positions) {
            if (p.z < 5.0f) {
                if (std::abs(p.x + 76.0f) < 35.0f) {
                    if (std::abs(p.y) > 60.0f && std::abs(p.y) < 75.0f) mid_inner = true;
                    if (std::abs(p.y) >= 75.0f && std::abs(p.y) <= 90.0f) mid_outer = true;
                } else if (std::abs(p.x + 154.0f) < 35.0f) {
                    if (std::abs(p.y) > 60.0f && std::abs(p.y) < 75.0f) rear_inner = true;
                    if (std::abs(p.y) >= 75.0f && std::abs(p.y) <= 90.0f) rear_outer = true;
                }
            }
        }
        CHECK(mid_inner);
        CHECK(mid_outer);
        CHECK(rear_inner);
        CHECK(rear_outer);

        // Tanker has dished ellipsoidal end domes at both -X and +X (sloped X-radial normals, not flat caps).
        size_t tanker_neg_dome = 0u;
        size_t tanker_pos_dome = 0u;
        for (size_t i = 0; i < tanker.positions.size(); ++i) {
            const Vec3f& p = tanker.positions[i];
            const Vec3f& n = tanker.normals[i];
            const float radial = std::sqrt(n.y * n.y + n.z * n.z);
            if (p.z > 65.0f && p.z < 185.0f && std::abs(n.x) > 0.25f && radial > 0.25f) {
                if (p.x < -190.0f) ++tanker_neg_dome;
                if (p.x > 38.0f && p.x < 65.0f) ++tanker_pos_dome;
            }
        }
        CHECK(tanker_neg_dome >= 16u);
        CHECK(tanker_pos_dome >= 16u);

        // Timber flatbed has contrasting pale cut log end-grain caps and high-visibility lashing straps.
        size_t log_end_grain = 0u;
        size_t lashing_straps = 0u;
        for (size_t i = 0; i < timber.positions.size(); ++i) {
            const Vec3f& p = timber.positions[i];
            const Vec3f& n = timber.normals[i];
            const Vec3f& c = timber.colors[i];
            if (p.x < 60.0f && p.z > 75.0f && std::abs(n.x) > 0.90f &&
                c.x > 0.78f && c.y > 0.65f && c.z > 0.40f && c.z < 0.60f) {
                ++log_end_grain;
            }
            if (p.x < 50.0f && p.z > 90.0f && c.x > 0.85f && c.y > 0.40f && c.y < 0.55f && c.z < 0.15f) {
                ++lashing_straps;
            }
        }
        CHECK(log_end_grain >= 32u);
        CHECK(lashing_straps >= 24u);

        // Bulk tipper cab-protector canopy stays clear of the cab back wall (x = 82) and ore load contrasts with bed.
        size_t canopy_cab_clip = 0u;
        bool ore_has_warm_load = false;
        for (size_t i = 0; i < ore.positions.size(); ++i) {
            const Vec3f& p = ore.positions[i];
            const Vec3f& c = ore.colors[i];
            if (p.z > 160.0f && p.z < 171.0f && p.x > 79.0f && p.x < 81.8f && std::abs(p.y) > 40.0f) {
                ++canopy_cab_clip;
            }
            if (p.x < 50.0f && p.z > 165.0f && c.x > 0.58f && c.x > c.z + 0.40f) {
                ore_has_warm_load = true;
            }
        }
        CHECK(canopy_cab_clip == 0u);
        CHECK(ore_has_warm_load);
    }
}

TEST_CASE("Road facility procedural models preserve ground split, footprints, vehicle clearances, and distinct silhouettes",
          "[presentation_3d][models][road_facilities]") {
    struct Bounds {
        float min_x = 1e9f, max_x = -1e9f;
        float min_y = 1e9f, max_y = -1e9f;
        float min_z = 1e9f, max_z = -1e9f;
    };
    auto compute_bounds = [](const MeshData& m) {
        Bounds b;
        for (const Vec3f& p : m.positions) {
            b.min_x = std::min(b.min_x, p.x);
            b.max_x = std::max(b.max_x, p.x);
            b.min_y = std::min(b.min_y, p.y);
            b.max_y = std::max(b.max_y, p.y);
            b.min_z = std::min(b.min_z, p.z);
            b.max_z = std::max(b.max_z, p.z);
        }
        return b;
    };
    // Conservative triangle-AABB overlap check for clearance corridors.
    auto count_tris_overlapping_box = [](const MeshData& m, const Vec3f& bmin, const Vec3f& bmax) {
        size_t hits = 0u;
        for (size_t t = 0; t + 2u < m.indices.size(); t += 3u) {
            const Vec3f& p0 = m.positions[m.indices[t + 0u]];
            const Vec3f& p1 = m.positions[m.indices[t + 1u]];
            const Vec3f& p2 = m.positions[m.indices[t + 2u]];
            const float tmin_x = std::min({p0.x, p1.x, p2.x});
            const float tmax_x = std::max({p0.x, p1.x, p2.x});
            const float tmin_y = std::min({p0.y, p1.y, p2.y});
            const float tmax_y = std::max({p0.y, p1.y, p2.y});
            const float tmin_z = std::min({p0.z, p1.z, p2.z});
            const float tmax_z = std::max({p0.z, p1.z, p2.z});
            const bool overlap =
                tmax_x > bmin.x && tmin_x < bmax.x &&
                tmax_y > bmin.y && tmin_y < bmax.y &&
                tmax_z > bmin.z && tmin_z < bmax.z;
            if (overlap) {
                ++hits;
            }
        }
        return hits;
    };

    MeshData depot_ground;
    const MeshData depot_above = ProceduralModels::BuildRoadDepotMesh(&depot_ground);
    const MeshData depot_combined = ProceduralModels::BuildRoadDepotMesh(nullptr);

    MeshData bus_ground;
    const MeshData bus_above = ProceduralModels::BuildBusStopMesh(&bus_ground);
    const MeshData bus_combined = ProceduralModels::BuildBusStopMesh(nullptr);

    MeshData truck_ground;
    const MeshData truck_above = ProceduralModels::BuildTruckStopMesh(&truck_ground);
    const MeshData truck_combined = ProceduralModels::BuildTruckStopMesh(nullptr);

    SECTION("Road depot has valid split ground, open framed +X garage entry, pitched roof, and service details") {
        REQUIRE(CountInvalidVesselVertices(depot_above) == 0u);
        REQUIRE(CountInvalidVesselVertices(depot_ground) == 0u);
        REQUIRE(CountInvalidVesselVertices(depot_combined) == 0u);

        MeshData depot_ground_repeat;
        const MeshData depot_above_repeat = ProceduralModels::BuildRoadDepotMesh(&depot_ground_repeat);
        CHECK(MeshesBitIdentical(depot_above, depot_above_repeat));
        CHECK(MeshesBitIdentical(depot_ground, depot_ground_repeat));
        CHECK(depot_above.positions.size() + depot_ground.positions.size() == depot_combined.positions.size());
        CHECK(depot_above.indices.size() + depot_ground.indices.size() == depot_combined.indices.size());
        CHECK((depot_combined.indices.size() / 3u) <= 1500u);

        const Bounds gb = compute_bounds(depot_ground);
        CHECK(gb.min_x == Approx(-380.0f).margin(1e-2f));
        CHECK(gb.max_x == Approx(800.0f).margin(1e-2f));
        CHECK(gb.min_y == Approx(-260.0f).margin(1e-2f));
        CHECK(gb.max_y == Approx(260.0f).margin(1e-2f));
        CHECK(gb.min_z == Approx(0.0f).margin(1e-2f));
        CHECK(gb.max_z == Approx(20.0f).margin(1e-2f));

        const Bounds ab = compute_bounds(depot_above);
        CHECK(ab.min_x >= -340.0f);
        CHECK(ab.max_x <= 380.0f);
        CHECK(ab.min_y >= -260.0f);
        CHECK(ab.max_y <= 260.0f);
        CHECK(ab.min_z >= 15.0f);
        CHECK(ab.max_z >= 410.0f);
        CHECK(ab.max_z <= 470.0f);

        // Vehicle passage from +X driveway through open garage aperture into interior bay must be unobstructed
        // (buses/trucks are up to ~212 cm wide and ~215 cm tall).
        CHECK(count_tris_overlapping_box(depot_above, {-240.0f, -135.0f, 22.0f}, {800.0f, 135.0f, 234.0f}) == 0u);
        CHECK(count_tris_overlapping_box(depot_ground, {-240.0f, -135.0f, 22.0f}, {800.0f, 135.0f, 234.0f}) == 0u);

        // Visible door framing: jambs flanking the opening and header lintel above it.
        CHECK(count_tris_overlapping_box(depot_above, {270.0f, -152.0f, 40.0f}, {322.0f, -138.0f, 220.0f}) > 0u);
        CHECK(count_tris_overlapping_box(depot_above, {270.0f,  138.0f, 40.0f}, {322.0f,  152.0f, 220.0f}) > 0u);
        CHECK(count_tris_overlapping_box(depot_above, {270.0f, -130.0f, 238.0f}, {324.0f, 130.0f, 274.0f}) > 0u);

        bool has_pitched_roof_slope = false;
        bool has_workshop_glazing = false;
        for (size_t i = 0; i < depot_above.positions.size(); ++i) {
            const Vec3f& p = depot_above.positions[i];
            const Vec3f& n = depot_above.normals[i];
            const Vec3f& c = depot_above.colors[i];
            if (p.z > 270.0f && std::abs(n.y) > 0.25f && n.z > 0.25f) {
                has_pitched_roof_slope = true;
            }
            if (c.z > c.x + 0.20f && p.z > 140.0f && p.z < 220.0f) {
                has_workshop_glazing = true;
            }
        }
        CHECK(has_pitched_roof_slope);
        CHECK(has_workshop_glazing);
    }

    SECTION("Bus stop has valid split ground, open +Y boarding side, glazed shelter, bench, and corner totem sign") {
        REQUIRE(CountInvalidVesselVertices(bus_above) == 0u);
        REQUIRE(CountInvalidVesselVertices(bus_ground) == 0u);
        REQUIRE(CountInvalidVesselVertices(bus_combined) == 0u);

        MeshData bus_ground_repeat;
        const MeshData bus_above_repeat = ProceduralModels::BuildBusStopMesh(&bus_ground_repeat);
        CHECK(MeshesBitIdentical(bus_above, bus_above_repeat));
        CHECK(MeshesBitIdentical(bus_ground, bus_ground_repeat));
        CHECK(bus_above.positions.size() + bus_ground.positions.size() == bus_combined.positions.size());
        CHECK(bus_above.indices.size() + bus_ground.indices.size() == bus_combined.indices.size());
        CHECK((bus_combined.indices.size() / 3u) <= 1500u);

        const Bounds gb = compute_bounds(bus_ground);
        CHECK(gb.min_x == Approx(-210.0f).margin(1e-2f));
        CHECK(gb.max_x == Approx(210.0f).margin(1e-2f));
        CHECK(gb.min_y == Approx(-110.0f).margin(1e-2f));
        CHECK(gb.max_y == Approx(110.0f).margin(1e-2f));
        CHECK(gb.min_z == Approx(0.0f).margin(1e-2f));
        CHECK(gb.max_z == Approx(24.0f).margin(1e-2f));

        const Bounds ab = compute_bounds(bus_above);
        CHECK(ab.min_x >= -210.0f);
        CHECK(ab.max_x <= 210.0f);
        CHECK(ab.min_y >= -110.0f);
        CHECK(ab.max_y <= 110.0f);
        CHECK(ab.min_z >= 23.0f);
        CHECK(ab.max_z >= 270.0f);
        CHECK(ab.max_z <= 310.0f);

        // Front boarding zone (+Y edge in front of shelter) must stay clear for passenger boarding.
        CHECK(count_tris_overlapping_box(bus_above, {-130.0f, 40.0f, 25.0f}, {130.0f, 110.0f, 200.0f}) == 0u);
        // Shelter bench exists inside shelter (-Y half, seating height).
        CHECK(count_tris_overlapping_box(bus_above, {-100.0f, -65.0f, 48.0f}, {70.0f, -24.0f, 62.0f}) > 0u);
        // Tall corner transit sign exists at +X, +Y corner.
        CHECK(count_tris_overlapping_box(bus_above, {160.0f, 30.0f, 230.0f}, {198.0f, 98.0f, 290.0f}) > 0u);

        bool has_shelter_glazing = false;
        bool has_arched_canopy_slope = false;
        bool has_led_arrival_display = false;
        bool has_bench_backrest_uprights = false;
        size_t paving_joint_tactile_overlap = 0u;
        for (size_t i = 0; i < bus_above.positions.size(); ++i) {
            const Vec3f& p = bus_above.positions[i];
            const Vec3f& n = bus_above.normals[i];
            const Vec3f& c = bus_above.colors[i];
            if (c.z > c.x + 0.20f && p.z > 60.0f && p.z < 190.0f) {
                has_shelter_glazing = true;
            }
            if (p.z > 202.0f && std::abs(n.y) > 0.10f && n.z > 0.80f) {
                has_arched_canopy_slope = true;
            }
            if (p.y > 40.0f && p.z > 202.0f && p.z < 220.0f && c.x > 0.90f && c.y > 0.55f && c.z < 0.25f) {
                has_led_arrival_display = true;
            }
            if (p.y < -55.0f && p.z >= 50.0f && p.z <= 100.0f && std::abs(n.y) > 0.10f && std::abs(n.z) > 0.10f) {
                has_bench_backrest_uprights = true;
            }
        }
        for (size_t i = 0; i < bus_ground.positions.size(); ++i) {
            const Vec3f& p = bus_ground.positions[i];
            const Vec3f& c = bus_ground.colors[i];
            const bool is_joint_grey = (std::abs(c.x - 0.58f) < 0.03f && std::abs(c.y - 0.59f) < 0.03f);
            if (is_joint_grey && p.z > 22.1f && p.y > 75.5f && p.y < 92.5f) {
                ++paving_joint_tactile_overlap;
            }
        }
        CHECK(has_shelter_glazing);
        CHECK(has_arched_canopy_slope);
        CHECK(has_led_arrival_display);
        CHECK(has_bench_backrest_uprights);
        CHECK(paving_joint_tactile_overlap == 0u);
        // Curb-end safety bollards exist outside the [-130, 130] open boarding zone.
        CHECK(count_tris_overlapping_box(bus_above, {-176.0f, 64.0f, 30.0f}, {-160.0f, 80.0f, 95.0f}) > 0u);
        CHECK(count_tris_overlapping_box(bus_above, { 140.0f, 64.0f, 30.0f}, { 156.0f, 80.0f, 95.0f}) > 0u);
    }

    SECTION("Truck stop has valid split ground, unobstructed +Y loading lane, raised dock, canopy, and freight props") {
        REQUIRE(CountInvalidVesselVertices(truck_above) == 0u);
        REQUIRE(CountInvalidVesselVertices(truck_ground) == 0u);
        REQUIRE(CountInvalidVesselVertices(truck_combined) == 0u);

        MeshData truck_ground_repeat;
        const MeshData truck_above_repeat = ProceduralModels::BuildTruckStopMesh(&truck_ground_repeat);
        CHECK(MeshesBitIdentical(truck_above, truck_above_repeat));
        CHECK(MeshesBitIdentical(truck_ground, truck_ground_repeat));
        CHECK(truck_above.positions.size() + truck_ground.positions.size() == truck_combined.positions.size());
        CHECK(truck_above.indices.size() + truck_ground.indices.size() == truck_combined.indices.size());
        CHECK((truck_combined.indices.size() / 3u) <= 1500u);

        const Bounds gb = compute_bounds(truck_ground);
        CHECK(gb.min_x == Approx(-280.0f).margin(1e-2f));
        CHECK(gb.max_x == Approx(280.0f).margin(1e-2f));
        CHECK(gb.min_y == Approx(-220.0f).margin(1e-2f));
        CHECK(gb.max_y == Approx(220.0f).margin(1e-2f));
        CHECK(gb.min_z == Approx(0.0f).margin(1e-2f));
        CHECK(gb.max_z == Approx(28.0f).margin(1e-2f));

        const Bounds ab = compute_bounds(truck_above);
        CHECK(ab.min_x >= -280.0f);
        CHECK(ab.max_x <= 280.0f);
        CHECK(ab.min_y >= -220.0f);
        CHECK(ab.max_y <= 220.0f);
        CHECK(ab.min_z >= 27.0f);
        CHECK(ab.max_z >= 295.0f);
        CHECK(ab.max_z <= 330.0f);

        // Full +Y truck loading lane must be completely clear up to Z=248 cm (clears 215 cm trucks).
        CHECK(count_tris_overlapping_box(truck_above, {-280.0f, -19.0f, 29.0f}, {280.0f, 220.0f, 248.0f}) == 0u);
        CHECK(count_tris_overlapping_box(truck_ground, {-280.0f, -19.0f, 29.0f}, {280.0f, 220.0f, 248.0f}) == 0u);

        // Overhanging loading canopy extends over the truck bay above Z=270 cm.
        CHECK(count_tris_overlapping_box(truck_above, {-260.0f, 40.0f, 270.0f}, {260.0f, 75.0f, 305.0f}) > 0u);
        // Raised freight dock exists on -Y side.
        CHECK(count_tris_overlapping_box(truck_above, {-240.0f, -200.0f, 40.0f}, {240.0f, -35.0f, 118.0f}) > 0u);

        bool has_cylindrical_cargo_drums = false;
        bool has_sloped_canopy = false;
        bool has_raised_dock_coping = false;
        bool has_rear_clerestory_glazing = false;
        bool has_roof_extractors = false;
        for (size_t i = 0; i < truck_above.positions.size(); ++i) {
            const Vec3f& p = truck_above.positions[i];
            const Vec3f& n = truck_above.normals[i];
            const Vec3f& c = truck_above.colors[i];
            if (p.z > 120.0f && p.z < 180.0f && p.y < -40.0f && std::abs(n.x) > 0.25f && std::abs(n.y) > 0.25f) {
                has_cylindrical_cargo_drums = true;
            }
            if (p.z > 270.0f && n.y > 0.04f && n.z > 0.95f) {
                has_sloped_canopy = true;
            }
            if (p.y > -36.0f && p.y < -25.0f && p.z > 118.5f && c.x > 0.85f && c.y > 0.68f && c.z < 0.25f) {
                has_raised_dock_coping = true;
            }
            if (p.y < -208.0f && p.z > 245.0f && c.z > c.x + 0.20f) {
                has_rear_clerestory_glazing = true;
            }
            if (p.z > 312.0f && p.y < -140.0f) {
                has_roof_extractors = true;
            }
        }
        CHECK(has_cylindrical_cargo_drums);
        CHECK(has_sloped_canopy);
        CHECK(has_raised_dock_coping);
        CHECK(has_rear_clerestory_glazing);
        CHECK(has_roof_extractors);
        // Connected +X stair stringers, dock shelter seals, corner bollards, and grounded pallet jack wheels.
        CHECK(count_tris_overlapping_box(truck_above, {250.0f, -104.0f, 30.0f}, {278.0f, -38.0f, 115.0f}) > 0u);
        CHECK(count_tris_overlapping_box(truck_above, {-186.0f, -115.0f, 130.0f}, {-60.0f, -100.0f, 255.0f}) > 0u);
        CHECK(count_tris_overlapping_box(truck_above, {-250.0f, -30.0f, 32.0f}, {-238.0f, -20.0f, 102.0f}) > 0u);
        CHECK(count_tris_overlapping_box(truck_above, { 238.0f, -30.0f, 32.0f}, { 250.0f, -20.0f, 102.0f}) > 0u);
        CHECK(count_tris_overlapping_box(truck_above, {112.0f, -82.0f, 118.0f}, {124.0f, -62.0f, 122.5f}) > 0u);
    }

    SECTION("Bus and truck stops preserve validity, tile bounds, ground split, and open travel lanes across all 4 native DiagDirections") {
        auto rotate_mesh_yaw = [](const MeshData& src, float yaw_deg) {
            constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
            const float rad = yaw_deg * kDegToRad;
            const float c = std::cos(rad);
            const float s = std::sin(rad);
            MeshData dst = src;
            for (size_t i = 0; i < dst.positions.size(); ++i) {
                const Vec3f p = src.positions[i];
                const Vec3f n = src.normals[i];
                dst.positions[i] = {c * p.x - s * p.y, s * p.x + c * p.y, p.z};
                dst.normals[i] = {c * n.x - s * n.y, s * n.x + c * n.y, n.z};
            }
            return dst;
        };
        auto rotate_box_yaw = [](const Vec3f& bmin, const Vec3f& bmax, float yaw_deg) {
            constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
            const float rad = yaw_deg * kDegToRad;
            const float c = std::cos(rad);
            const float s = std::sin(rad);
            Vec3f rmin{1e9f, 1e9f, bmin.z};
            Vec3f rmax{-1e9f, -1e9f, bmax.z};
            for (float x : {bmin.x, bmax.x}) {
                for (float y : {bmin.y, bmax.y}) {
                    const float rx = c * x - s * y;
                    const float ry = s * x + c * y;
                    rmin.x = std::min(rmin.x, rx);
                    rmax.x = std::max(rmax.x, rx);
                    rmin.y = std::min(rmin.y, ry);
                    rmax.y = std::max(rmax.y, ry);
                }
            }
            return std::pair<Vec3f, Vec3f>{rmin, rmax};
        };

        for (uint8_t dir = 0u; dir < kNativeDiagDirCount; ++dir) {
            const float yaw = NativeDiagDirectionToUnrealYawDegrees(dir);

            const MeshData r_bus_above = rotate_mesh_yaw(bus_above, yaw);
            const MeshData r_bus_ground = rotate_mesh_yaw(bus_ground, yaw);
            REQUIRE(CountInvalidVesselVertices(r_bus_above) == 0u);
            REQUIRE(CountInvalidVesselVertices(r_bus_ground) == 0u);
            const Bounds bgb = compute_bounds(r_bus_ground);
            const Bounds bab = compute_bounds(r_bus_above);
            CHECK(bgb.min_z == Approx(0.0f).margin(1e-2f));
            CHECK(bgb.max_z == Approx(24.0f).margin(1e-2f));
            CHECK(bab.min_z >= 23.0f);
            CHECK(bgb.min_x >= -800.0f);
            CHECK(bgb.max_x <= 800.0f);
            CHECK(bgb.min_y >= -800.0f);
            CHECK(bgb.max_y <= 800.0f);
            const auto bus_corridor = rotate_box_yaw({-130.0f, 40.0f, 25.0f}, {130.0f, 110.0f, 200.0f}, yaw);
            CHECK(count_tris_overlapping_box(r_bus_above, bus_corridor.first, bus_corridor.second) == 0u);

            const MeshData r_truck_above = rotate_mesh_yaw(truck_above, yaw);
            const MeshData r_truck_ground = rotate_mesh_yaw(truck_ground, yaw);
            REQUIRE(CountInvalidVesselVertices(r_truck_above) == 0u);
            REQUIRE(CountInvalidVesselVertices(r_truck_ground) == 0u);
            const Bounds tgb = compute_bounds(r_truck_ground);
            const Bounds tab = compute_bounds(r_truck_above);
            CHECK(tgb.min_z == Approx(0.0f).margin(1e-2f));
            CHECK(tgb.max_z == Approx(28.0f).margin(1e-2f));
            CHECK(tab.min_z >= 27.0f);
            CHECK(tgb.min_x >= -800.0f);
            CHECK(tgb.max_x <= 800.0f);
            CHECK(tgb.min_y >= -800.0f);
            CHECK(tgb.max_y <= 800.0f);
            const auto truck_lane = rotate_box_yaw({-280.0f, -19.0f, 29.0f}, {280.0f, 220.0f, 248.0f}, yaw);
            CHECK(count_tris_overlapping_box(r_truck_above, truck_lane.first, truck_lane.second) == 0u);
            CHECK(count_tris_overlapping_box(r_truck_ground, truck_lane.first, truck_lane.second) == 0u);
        }
    }

    SECTION("Road depot, bus stop, and truck stop have distinctive silhouettes") {
        CHECK_FALSE(MeshesBitIdentical(depot_combined, bus_combined));
        CHECK_FALSE(MeshesBitIdentical(depot_combined, truck_combined));
        CHECK_FALSE(MeshesBitIdentical(bus_combined, truck_combined));

        const Bounds db = compute_bounds(depot_combined);
        const Bounds bb = compute_bounds(bus_combined);
        const Bounds tb = compute_bounds(truck_combined);

        // Road depot is longest along +X driveway and tallest at roof monitor/chimney.
        CHECK((db.max_x - db.min_x) > (tb.max_x - tb.min_x) + 400.0f);
        CHECK(db.max_z > tb.max_z + 80.0f);
        // Truck stop has larger loading apron footprint than compact passenger bus stop.
        CHECK((tb.max_x - tb.min_x) > (bb.max_x - bb.min_x) + 100.0f);
        CHECK((tb.max_y - tb.min_y) > (bb.max_y - bb.min_y) + 180.0f);
    }

    SECTION("Drive-through bus and truck stops have twin roadside platforms, open central carriageway, and protocol-170 placement parity") {
        // Verify protocol 170 metadata constants & bay vs drive-through resolution across all directions/axes.
        static_assert(kNativeRoadStopDirectionMask == Ttd3dBridge::ROAD_STOP_DIRECTION_MASK);
        static_assert(kNativeRoadStopDriveThroughBit == Ttd3dBridge::ROAD_STOP_DRIVE_THROUGH);

        const std::array<float, 4> kExpectedYaw = {180.0f, 90.0f, 0.0f, 270.0f};
        for (uint8_t dir = 0u; dir < kNativeDiagDirCount; ++dir) {
            const auto bus_bay = ResolveNativeRoadStopPlacement(kNativeStationTypeBus, dir);
            CHECK(bus_bay.archetype == NativeRoadStopArchetype::BusBay);
            CHECK_FALSE(bus_bay.is_drive_through);
            CHECK(bus_bay.diag_direction == dir);
            CHECK(bus_bay.yaw_degrees == Approx(kExpectedYaw[dir]));

            const auto truck_bay = ResolveNativeRoadStopPlacement(kNativeStationTypeTruck, dir);
            CHECK(truck_bay.archetype == NativeRoadStopArchetype::TruckBay);
            CHECK_FALSE(truck_bay.is_drive_through);
            CHECK(truck_bay.diag_direction == dir);
            CHECK(truck_bay.yaw_degrees == Approx(kExpectedYaw[dir]));
        }
        const uint8_t dt_x_reserved = static_cast<uint8_t>(kNativeDiagDirSW | Ttd3dBridge::ROAD_STOP_DRIVE_THROUGH);
        const uint8_t dt_y_reserved = static_cast<uint8_t>(kNativeDiagDirSE | Ttd3dBridge::ROAD_STOP_DRIVE_THROUGH);
        const auto bus_dt_x = ResolveNativeRoadStopPlacement(kNativeStationTypeBus, dt_x_reserved);
        const auto bus_dt_y = ResolveNativeRoadStopPlacement(kNativeStationTypeBus, dt_y_reserved);
        const auto truck_dt_x = ResolveNativeRoadStopPlacement(kNativeStationTypeTruck, dt_x_reserved);
        const auto truck_dt_y = ResolveNativeRoadStopPlacement(kNativeStationTypeTruck, dt_y_reserved);
        CHECK(bus_dt_x.archetype == NativeRoadStopArchetype::BusDriveThrough);
        CHECK(bus_dt_x.is_drive_through);
        CHECK(bus_dt_x.yaw_degrees == Approx(0.0f));
        CHECK(bus_dt_y.archetype == NativeRoadStopArchetype::BusDriveThrough);
        CHECK(bus_dt_y.yaw_degrees == Approx(90.0f));
        CHECK(truck_dt_x.archetype == NativeRoadStopArchetype::TruckDriveThrough);
        CHECK(truck_dt_x.yaw_degrees == Approx(0.0f));
        CHECK(truck_dt_y.archetype == NativeRoadStopArchetype::TruckDriveThrough);
        CHECK(truck_dt_y.yaw_degrees == Approx(90.0f));
        CHECK(ResolveNativeRoadStopPlacement(0u, dt_x_reserved).archetype == NativeRoadStopArchetype::None);

        MeshData dt_bus_ground;
        const MeshData dt_bus_above = ProceduralModels::BuildDriveThroughBusStopMesh(&dt_bus_ground);
        const MeshData dt_bus_combined = ProceduralModels::BuildDriveThroughBusStopMesh(nullptr);
        MeshData dt_bus_ground_repeat;
        const MeshData dt_bus_above_repeat = ProceduralModels::BuildDriveThroughBusStopMesh(&dt_bus_ground_repeat);

        REQUIRE(CountInvalidVesselVertices(dt_bus_above) == 0u);
        REQUIRE(CountInvalidVesselVertices(dt_bus_ground) == 0u);
        REQUIRE(CountInvalidVesselVertices(dt_bus_combined) == 0u);
        CHECK(MeshesBitIdentical(dt_bus_above, dt_bus_above_repeat));
        CHECK(MeshesBitIdentical(dt_bus_ground, dt_bus_ground_repeat));
        CHECK(dt_bus_above.positions.size() + dt_bus_ground.positions.size() == dt_bus_combined.positions.size());
        CHECK(dt_bus_above.indices.size() + dt_bus_ground.indices.size() == dt_bus_combined.indices.size());
        CHECK((dt_bus_combined.indices.size() / 3u) <= 1500u);
        CHECK_FALSE(MeshesBitIdentical(dt_bus_combined, bus_combined));

        const Bounds dt_bg = compute_bounds(dt_bus_ground);
        const Bounds dt_ba = compute_bounds(dt_bus_above);
        CHECK(dt_bg.min_z == Approx(0.0f).margin(1e-2f));
        CHECK(dt_bg.max_z == Approx(24.0f).margin(1e-2f));
        CHECK(dt_ba.min_z >= 23.0f);
        CHECK(dt_bg.min_x >= -800.0f);
        CHECK(dt_bg.max_x <= 800.0f);
        CHECK(dt_bg.min_y >= -800.0f);
        CHECK(dt_bg.max_y <= 800.0f);
        CHECK(dt_ba.min_x >= -800.0f);
        CHECK(dt_ba.max_x <= 800.0f);
        CHECK(dt_ba.min_y >= -800.0f);
        CHECK(dt_ba.max_y <= 800.0f);

        // Central through-road corridor (Y in [-295, +295]) must be 100% open at all heights.
        CHECK(count_tris_overlapping_box(dt_bus_above, {-800.0f, -295.0f, 0.0f}, {800.0f, 295.0f, 1000.0f}) == 0u);
        CHECK(count_tris_overlapping_box(dt_bus_ground, {-800.0f, -295.0f, 0.0f}, {800.0f, 295.0f, 1000.0f}) == 0u);
        // Twin roadside platforms & shelters exist on both -Y and +Y sides of the carriageway.
        CHECK(count_tris_overlapping_box(dt_bus_above, {-200.0f, -540.0f, 30.0f}, {200.0f, -310.0f, 240.0f}) > 0u);
        CHECK(count_tris_overlapping_box(dt_bus_above, {-200.0f,  310.0f, 30.0f}, {200.0f,  540.0f, 240.0f}) > 0u);

        MeshData dt_truck_ground;
        const MeshData dt_truck_above = ProceduralModels::BuildDriveThroughTruckStopMesh(&dt_truck_ground);
        const MeshData dt_truck_combined = ProceduralModels::BuildDriveThroughTruckStopMesh(nullptr);
        MeshData dt_truck_ground_repeat;
        const MeshData dt_truck_above_repeat = ProceduralModels::BuildDriveThroughTruckStopMesh(&dt_truck_ground_repeat);

        REQUIRE(CountInvalidVesselVertices(dt_truck_above) == 0u);
        REQUIRE(CountInvalidVesselVertices(dt_truck_ground) == 0u);
        REQUIRE(CountInvalidVesselVertices(dt_truck_combined) == 0u);
        CHECK(MeshesBitIdentical(dt_truck_above, dt_truck_above_repeat));
        CHECK(MeshesBitIdentical(dt_truck_ground, dt_truck_ground_repeat));
        CHECK(dt_truck_above.positions.size() + dt_truck_ground.positions.size() == dt_truck_combined.positions.size());
        CHECK(dt_truck_above.indices.size() + dt_truck_ground.indices.size() == dt_truck_combined.indices.size());
        CHECK((dt_truck_combined.indices.size() / 3u) <= 1500u);
        CHECK_FALSE(MeshesBitIdentical(dt_truck_combined, truck_combined));
        CHECK_FALSE(MeshesBitIdentical(dt_truck_combined, dt_bus_combined));

        const Bounds dt_tg = compute_bounds(dt_truck_ground);
        const Bounds dt_ta = compute_bounds(dt_truck_above);
        CHECK(dt_tg.min_z == Approx(0.0f).margin(1e-2f));
        CHECK(dt_tg.max_z == Approx(28.0f).margin(1e-2f));
        CHECK(dt_ta.min_z >= 27.0f);
        CHECK(dt_tg.min_x >= -800.0f);
        CHECK(dt_tg.max_x <= 800.0f);
        CHECK(dt_tg.min_y >= -800.0f);
        CHECK(dt_tg.max_y <= 800.0f);
        CHECK(dt_ta.min_x >= -800.0f);
        CHECK(dt_ta.max_x <= 800.0f);
        CHECK(dt_ta.min_y >= -800.0f);
        CHECK(dt_ta.max_y <= 800.0f);

        // Central through-road corridor (Y in [-295, +295]) must be 100% open at all heights.
        CHECK(count_tris_overlapping_box(dt_truck_above, {-800.0f, -295.0f, 0.0f}, {800.0f, 295.0f, 1000.0f}) == 0u);
        CHECK(count_tris_overlapping_box(dt_truck_ground, {-800.0f, -295.0f, 0.0f}, {800.0f, 295.0f, 1000.0f}) == 0u);
        // Primary freight dock (-Y) and opposing transfer bay (+Y) both present.
        CHECK(count_tris_overlapping_box(dt_truck_above, {-480.0f, -635.0f, 40.0f}, {480.0f, -305.0f, 315.0f}) > 0u);
        CHECK(count_tris_overlapping_box(dt_truck_above, {-460.0f,  305.0f, 40.0f}, {460.0f,  540.0f, 270.0f}) > 0u);

        // Rotate both drive-through stops to Axis::Y (SE -> 90 deg) and confirm X in [-295, +295] is 100% open.
        auto rotate_90 = [](const MeshData& src) {
            MeshData dst = src;
            for (size_t i = 0; i < dst.positions.size(); ++i) {
                dst.positions[i] = {-src.positions[i].y, src.positions[i].x, src.positions[i].z};
                dst.normals[i] = {-src.normals[i].y, src.normals[i].x, src.normals[i].z};
            }
            return dst;
        };
        const MeshData dt_bus_y_above = rotate_90(dt_bus_above);
        const MeshData dt_truck_y_above = rotate_90(dt_truck_above);
        REQUIRE(CountInvalidVesselVertices(dt_bus_y_above) == 0u);
        REQUIRE(CountInvalidVesselVertices(dt_truck_y_above) == 0u);
        CHECK(count_tris_overlapping_box(dt_bus_y_above, {-295.0f, -800.0f, 0.0f}, {295.0f, 800.0f, 1000.0f}) == 0u);
        CHECK(count_tris_overlapping_box(dt_truck_y_above, {-295.0f, -800.0f, 0.0f}, {295.0f, 800.0f, 1000.0f}) == 0u);
    }
}
