#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/PresentationTypes.hpp"
#include "presentation_3d/StationPropRenderer.hpp"
#include "presentation_3d/TrackMeshBuilder.hpp"
#include "presentation_3d/TrainViewController.hpp"
#include "sim_core/SimulationEngine.hpp"

#include <cmath>
#include <vector>

using Catch::Approx;
using namespace ttd3d::presentation;
using namespace ttd3d::sim;

TEST_CASE("TrainViewController interpolates cars and maps reliability to soot weathering", "[presentation_3d][trains]") {
    TrackNetwork network;
    const NodeId n0 = network.AddNode({0, 0}, {0, 0});
    const NodeId n1 = network.AddNode({1, 0}, {16, 0});
    const NodeId n2 = network.AddNode({1, 1}, {16, 16});
    network.AddDirectedEdge(n0, n1, Direction::E);
    network.AddDirectedEdge(n1, n2, Direction::S);

    RenderSnapshot snap{};
    snap.current_tick = 10;

    TrainRenderInfo train{};
    train.id = TrainId{0};
    train.owner = CompanyId{0};
    train.cur_speed = 192;  // (192 * 3 / 4) / 192 * 100 = 75 cm per tick
    train.reliability = 100;
    train.cars = {
        CarSample{{16, 8}, Direction::S, 2400},
        CarSample{{8, 0}, Direction::E, 864},
    };
    snap.trains.push_back(train);

    TrainViewController controller{};
    std::vector<TrainVisualState> out;

    SECTION("alpha = 0.0, 0.5, 1.0 advances each car along its own sampled heading without corner cutting") {
        snap.alpha = 0.0;
        controller.UpdateFromSnapshot(snap, network, out);
        REQUIRE(out.size() == 1);
        REQUIRE(out[0].soot_weathering == Approx(0.0f));
        REQUIRE(out[0].cars.size() == 2);
        CHECK(out[0].cars[0].transform.position.x == Approx(1600.0f));
        CHECK(out[0].cars[0].transform.position.y == Approx(800.0f));
        CHECK(out[0].cars[1].transform.position.x == Approx(800.0f));
        CHECK(out[0].cars[1].transform.position.y == Approx(0.0f));

        snap.alpha = 0.5;
        controller.UpdateFromSnapshot(snap, network, out);
        // Car 0 moves +Y (Direction::S), Car 1 moves +X (Direction::E)
        CHECK(out[0].cars[0].transform.position.x == Approx(1600.0f));
        CHECK(out[0].cars[0].transform.position.y == Approx(837.5f));
        CHECK(out[0].cars[1].transform.position.x == Approx(837.5f));
        CHECK(out[0].cars[1].transform.position.y == Approx(0.0f));

        snap.alpha = 1.0;
        controller.UpdateFromSnapshot(snap, network, out);
        CHECK(out[0].cars[0].transform.position.y == Approx(875.0f));
        CHECK(out[0].cars[1].transform.position.x == Approx(875.0f));
        CHECK(out[0].cars[0].distance_along_track > out[0].cars[1].distance_along_track);
    }

    SECTION("reliability maps linearly to soot weathering") {
        snap.trains[0].reliability = 50;
        controller.UpdateFromSnapshot(snap, network, out);
        CHECK(out[0].soot_weathering == Approx(0.5f));
        CHECK(out[0].cars[0].soot_weathering == Approx(0.5f));

        snap.trains[0].reliability = 0;
        controller.UpdateFromSnapshot(snap, network, out);
        CHECK(out[0].soot_weathering == Approx(1.0f));
    }
}

TEST_CASE("StationPropRenderer generates deterministic proportional cargo props", "[presentation_3d][stations]") {
    StationPropRenderer renderer{};
    RenderSnapshot snap{};

    StationRenderInfo st{};
    st.id = StationId{0};
    st.owner = CompanyId{0};
    st.tile = {3, 4};
    snap.stations.push_back(st);

    std::vector<PropInstanceData> props;

    SECTION("zero waiting cargo produces zero props") {
        renderer.BuildPropInstances(snap, props);
        CHECK(props.empty());
    }

    SECTION("waiting cargo scales prop count up to max_props_per_cargo and maps categories") {
        snap.stations[0].waiting_cargo[0] = 25;   // Passengers -> ceil(25/10) = 3
        snap.stations[0].waiting_cargo[1] = 500;  // Coal (BulkPile) -> clamped to 24
        snap.stations[0].waiting_cargo[3] = 10;   // Oil (LiquidTank) -> 1

        renderer.BuildPropInstances(snap, props);
        REQUIRE(props.size() == 28);

        CHECK(props[0].category == PropVisualCategory::Passengers);
        CHECK(props[3].category == PropVisualCategory::BulkPile);
        CHECK(props[3].fill_ratio == Approx(1.0f));
        CHECK(props[27].category == PropVisualCategory::LiquidTank);

        std::vector<PropInstanceData> props_repeat;
        renderer.BuildPropInstances(snap, props_repeat);
        REQUIRE(props_repeat.size() == props.size());
        for (size_t i = 0; i < props.size(); ++i) {
            CHECK(props_repeat[i].transform.position.x == Approx(props[i].transform.position.x));
            CHECK(props_repeat[i].transform.position.y == Approx(props[i].transform.position.y));
            CHECK(props_repeat[i].transform.position.z == Approx(props[i].transform.position.z));
        }
    }
}

TEST_CASE("TrackMeshBuilder builds valid deduplicated track geometry with slopes", "[presentation_3d][tracks]") {
    TrackMeshBuilder builder{};
    WorldScaleConfig cfg{};
    MeshData single_mesh;
    MeshData bidir_mesh;

    SECTION("bidirectional edge pairs are deduplicated") {
        TrackNetwork single_net;
        const NodeId a = single_net.AddNode({0, 0}, {0, 0});
        const NodeId b = single_net.AddNode({1, 0}, {16, 0});
        single_net.AddDirectedEdge(a, b, Direction::E);
        builder.BuildTrackMesh(single_net, single_mesh, cfg);

        REQUIRE(single_mesh.IsValid());
        REQUIRE_FALSE(single_mesh.positions.empty());
        REQUIRE_FALSE(single_mesh.indices.empty());

        TrackNetwork bidir_net;
        const NodeId ba = bidir_net.AddNode({0, 0}, {0, 0});
        const NodeId bb = bidir_net.AddNode({1, 0}, {16, 0});
        bidir_net.AddBidirectionalEdgePair(ba, bb, Direction::E);
        builder.BuildTrackMesh(bidir_net, bidir_mesh, cfg);

        REQUIRE(bidir_mesh.IsValid());
        CHECK(bidir_mesh.positions.size() == single_mesh.positions.size());
        CHECK(bidir_mesh.indices.size() == single_mesh.indices.size());
    }

    SECTION("normals are unit-length and SlopeType::Up elevates end vertices") {
        TrackNetwork sloped_net;
        const NodeId a = sloped_net.AddNode({0, 0}, {0, 0});
        const NodeId b = sloped_net.AddNode({1, 0}, {16, 0});
        sloped_net.AddDirectedEdge(a, b, Direction::E, SlopeType::Up);

        MeshData sloped_mesh;
        builder.BuildTrackMesh(sloped_net, sloped_mesh, cfg);
        REQUIRE(sloped_mesh.IsValid());

        float max_z = 0.0f;
        for (size_t i = 0; i < sloped_mesh.positions.size(); ++i) {
            max_z = std::max(max_z, sloped_mesh.positions[i].z);
            CHECK(sloped_mesh.normals[i].Length() == Approx(1.0f).margin(1e-4f));
        }
        CHECK(max_z >= cfg.height_step_cm);
    }
}
