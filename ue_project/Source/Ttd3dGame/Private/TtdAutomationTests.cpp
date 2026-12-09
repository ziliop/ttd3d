#include "Misc/AutomationTest.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "TtdGameWorldActor.h"

#include "presentation_3d/ProceduralModels.hpp"
#include "presentation_3d/StationPropRenderer.hpp"
#include "presentation_3d/TerrainMeshBuilder.hpp"
#include "presentation_3d/TrackMeshBuilder.hpp"
#include "presentation_3d/TrainViewController.hpp"
#include "sim_core/SimulationEngine.hpp"
#include "sim_core/WorldMap.hpp"

#include <vector>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FTtd3dPlayableSmokeTest,
    "Ttd3d.PlayableSmoke",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtd3dPlayableSmokeTest::RunTest(const FString& Parameters)
{
    using namespace ttd3d::sim;
    using namespace ttd3d::presentation;

    SimulationEngine Engine(1337ULL);
    PopulateStarterWorld(Engine, 1337ULL, 48, 48, true);

    TestEqual(TEXT("Starter towns"), Engine.Towns().size(), size_t{5});
    TestEqual(TEXT("Starter industries"), Engine.Industries().size(), size_t{6});
    TestEqual(TEXT("Starter depots"), Engine.Depots().size(), size_t{1});
    TestEqual(TEXT("Starter trains"), Engine.Trains().size(), size_t{1});

    // Simulate player commands: borrow loan, terraform, build depot, attach wagon
    SimCommand LoanCmd{};
    LoanCmd.execute_tick = 0;
    LoanCmd.company = CompanyId{0};
    LoanCmd.type = CommandType::BorrowRepayLoan;
    LoanCmd.amount = 10000;
    Engine.EnqueueCommand(LoanCmd);

    SimCommand RaiseCmd{};
    RaiseCmd.execute_tick = 0;
    RaiseCmd.company = CompanyId{0};
    RaiseCmd.type = CommandType::RaiseLand;
    RaiseCmd.tile_a = {10, 10, 0};
    Engine.EnqueueCommand(RaiseCmd);

    SimCommand DepotCmd{};
    DepotCmd.execute_tick = 0;
    DepotCmd.company = CompanyId{0};
    DepotCmd.type = CommandType::BuildDepot;
    DepotCmd.tile_a = {12, 12, 0};
    Engine.EnqueueCommand(DepotCmd);

    SimCommand WagonCmd{};
    WagonCmd.execute_tick = 0;
    WagonCmd.company = CompanyId{0};
    WagonCmd.type = CommandType::AttachWagon;
    WagonCmd.train_id = TrainId{0};
    WagonCmd.cargo_type = CargoTypeId{1};
    WagonCmd.car_capacity = 40;
    Engine.EnqueueCommand(WagonCmd);

    for (int i = 0; i < 400; ++i)
    {
        Engine.StepTick();
    }

    TestEqual(TEXT("Depots after BuildDepot"), Engine.Depots().size(), size_t{2});
    TestEqual(TEXT("Cars after AttachWagon"), Engine.Trains()[0].cars.size(), size_t{4});
    TestTrue(TEXT("Recent money events recorded"), !Engine.RecentMoneyEvents().empty());

    RenderSnapshot Snap{};
    Engine.BuildRenderSnapshot(Snap, 0.5);
    TestTrue(TEXT("Snapshot has trains"), !Snap.trains.empty());
    TestTrue(TEXT("Snapshot has stations"), !Snap.stations.empty());
    TestTrue(TEXT("Snapshot has depots"), !Snap.depots.empty());
    TestTrue(TEXT("Snapshot has companies"), !Snap.companies.empty());

    TerrainMeshBuilder TerrainBuilder{};
    MeshData TerrainMesh;
    TerrainBuilder.BuildTerrainMesh(Engine.Map(), TerrainMesh);
    TestTrue(TEXT("Terrain mesh valid"), TerrainMesh.IsValid() && !TerrainMesh.positions.empty());

    TrackMeshBuilder TrackBuilder{};
    MeshData TrackMesh;
    TrackBuilder.BuildTrackMesh(Engine.Track(), Engine.Map(), TrackMesh);
    TestTrue(TEXT("Track mesh valid"), TrackMesh.IsValid() && !TrackMesh.positions.empty());

    TestTrue(TEXT("Loco mesh valid"), ProceduralModels::BuildLocomotiveMesh(0).IsValid());
    TestTrue(TEXT("Wagon mesh valid"), ProceduralModels::BuildWagonMesh(1).IsValid());
    TestTrue(TEXT("Bus mesh valid"), ProceduralModels::BuildBusMesh().IsValid());
    TestTrue(TEXT("Truck mesh valid"), ProceduralModels::BuildTruckMesh(1).IsValid());
    TestTrue(TEXT("Ship mesh valid"), ProceduralModels::BuildShipMesh().IsValid());
    TestTrue(TEXT("Aircraft mesh valid"), ProceduralModels::BuildAircraftMesh().IsValid());
    TestTrue(TEXT("HQ mesh valid"), ProceduralModels::BuildHQMesh().IsValid());
    TestTrue(TEXT("Transmitter object mesh valid"), ProceduralModels::BuildMapObjectMesh(0).IsValid());
    TestTrue(TEXT("Lighthouse object mesh valid"), ProceduralModels::BuildMapObjectMesh(1).IsValid());
    TestTrue(TEXT("Statue object mesh valid"), ProceduralModels::BuildMapObjectMesh(2).IsValid());
    TestTrue(TEXT("Town fountain mesh valid"), ProceduralModels::BuildTownFountainMesh().IsValid());
    TestTrue(TEXT("Town park mesh valid"), ProceduralModels::BuildTownParkMesh().IsValid());
    TestTrue(TEXT("Office tower mesh valid"), ProceduralModels::BuildOfficeTowerMesh().IsValid());
    TestTrue(TEXT("Tall flats mesh valid"), ProceduralModels::BuildTallFlatsMesh().IsValid());
    TestTrue(TEXT("NewGRF object fallback mesh valid"), ProceduralModels::BuildMapObjectMesh(UINT16_MAX).IsValid());
    TestTrue(TEXT("Depot mesh valid"), ProceduralModels::BuildDepotMesh().IsValid());
    TestTrue(TEXT("Station mesh valid"), ProceduralModels::BuildStationMesh().IsValid());
    TestTrue(TEXT("Waypoint marker mesh valid"), ProceduralModels::BuildWaypointMarkerMesh().IsValid());
    TestTrue(TEXT("Tree mesh valid"), ProceduralModels::BuildTreeMesh().IsValid());
    TestTrue(TEXT("Dying tree mesh valid"), ProceduralModels::BuildDyingTreeMesh().IsValid());
    TestTrue(TEXT("Dead tree mesh valid"), ProceduralModels::BuildDeadTreeMesh().IsValid());

    MeshData RoadMesh;
    TrackBuilder.BuildRoadMesh(Snap.roads, Engine.Map(), RoadMesh);
    TestTrue(TEXT("Road mesh valid"), RoadMesh.IsValid() && !RoadMesh.positions.empty());

    UStaticMesh* LocoSM = ATtdGameWorldActor::BuildProceduralMeshForTest(
        GetTransientPackage(), ProceduralModels::BuildLocomotiveMesh(0));
    TestNotNull(TEXT("Runtime Loco UStaticMesh built"), LocoSM);
    if (LocoSM && LocoSM->GetRenderData() && LocoSM->GetRenderData()->LODResources.Num() > 0)
    {
        TestTrue(TEXT("Runtime Loco UStaticMesh has triangles"),
            LocoSM->GetRenderData()->LODResources[0].GetNumTriangles() > 0);
    }

    TrainViewController TrainCtrl{};
    std::vector<TrainVisualState> TrainPoses;
    TrainCtrl.UpdateFromSnapshot(Snap, Engine.Track(), TrainPoses);
    TestEqual(TEXT("Visual trains count"), TrainPoses.size(), Snap.trains.size());

    StationPropRenderer PropRend{};
    std::vector<PropInstanceData> Props;
    PropRend.BuildPropInstances(Snap, Props);

    std::vector<uint8_t> Saved;
    Engine.SaveState(Saved);
    const uint64_t HashBefore = Engine.ComputeStateHash();

    SimulationEngine LoadedEngine(1ULL);
    TestTrue(TEXT("LoadState succeeds"), LoadedEngine.LoadState(Saved));
    TestEqual(TEXT("State hash matches after LoadState"), LoadedEngine.ComputeStateHash(), HashBefore);

    return true;
}
