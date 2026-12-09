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
        CHECK(b.min_z >= 45.0f);
        CHECK(b.min_z <= 62.0f);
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
