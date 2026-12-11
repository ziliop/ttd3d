#include "Misc/AutomationTest.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "TtdGameWorldActor.h"
#include "TtdOpenTTDClient.h"
#include "TtdNativeSnapshotPublication.h"

#include "presentation_3d/ProceduralModels.hpp"
#include "presentation_3d/StationPropRenderer.hpp"
#include "presentation_3d/TerrainMeshBuilder.hpp"
#include "presentation_3d/TrackMeshBuilder.hpp"
#include "presentation_3d/TrainViewController.hpp"
#include "sim_core/SimulationEngine.hpp"
#include "sim_core/WorldMap.hpp"

#include <vector>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTtd3dNativeSnapshotMapGenerationPublicationTest,
	"Ttd3d.NativeSnapshot.MapGenerationPublication",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtd3dNativeSnapshotMapGenerationPublicationTest::RunTest(const FString& Parameters)
{
	FTtdOpenTTDRegionSnapshot Snapshot{};
	TestEqual(TEXT("A newly reset snapshot has no published map generation"), Snapshot.MapGeneration, 0u);

	TtdNativeSnapshotPublication::ApplyAuthoritativeMapGeneration(Snapshot, 41u);
	TestEqual(TEXT("The consolidated snapshot publishes the authoritative native generation"), Snapshot.MapGeneration, 41u);

	Snapshot = FTtdOpenTTDRegionSnapshot{};
	TestEqual(TEXT("Map replacement resets the old snapshot generation"), Snapshot.MapGeneration, 0u);
	TtdNativeSnapshotPublication::ApplyAuthoritativeMapGeneration(Snapshot, 42u);
	TestEqual(TEXT("The replacement generation is republished after reset"), Snapshot.MapGeneration, 42u);

	TtdNativeSnapshotPublication::ApplyAuthoritativeMapGeneration(Snapshot, 0u);
	TestEqual(TEXT("An unavailable native generation stays fenced at zero"), Snapshot.MapGeneration, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTtd3dNativeSignPresentationSnapshotPublicationTest,
	"Ttd3d.NativeSnapshot.SignPresentationPublication",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtd3dNativeSignPresentationSnapshotPublicationTest::RunTest(const FString& Parameters)
{
	FTtdOpenTTDRegionSnapshot Consolidated{};
	FTtdOpenTTDRegionSnapshot LatestChunk{};
	LatestChunk.NativeSignPresentation.display_options = Ttd3dBridge::LABEL_DISPLAY_STATION |
		Ttd3dBridge::LABEL_DISPLAY_WAYPOINT | Ttd3dBridge::LABEL_DISPLAY_COMPETITOR;
	LatestChunk.NativeSignPresentation.facility_display_options = Ttd3dBridge::LABEL_STATION_FACILITY_GHOST | 0x01;
	LatestChunk.NativeSignPresentation.company_colours[3] = {0xAABBCCDDu, 0x10293847u};
	LatestChunk.NativeSignPresentation.neutral_colour = {0x55667788u, 0x99AABBCCu};

	TtdNativeSnapshotPublication::ApplyNativeSignPresentation(Consolidated, LatestChunk);
	TestEqual(TEXT("Regular chunk aggregation preserves native station and waypoint options"),
		Consolidated.NativeSignPresentation.display_options, LatestChunk.NativeSignPresentation.display_options);
	TestEqual(TEXT("Regular chunk aggregation preserves the complete station facility mask"),
		Consolidated.NativeSignPresentation.facility_display_options, LatestChunk.NativeSignPresentation.facility_display_options);
	TestEqual(TEXT("Regular chunk aggregation preserves native company label colours"),
		Consolidated.NativeSignPresentation.company_colours[3].frame_rgba, 0xAABBCCDDu);
	TestEqual(TEXT("Regular chunk aggregation preserves neutral transparent text colour"),
		Consolidated.NativeSignPresentation.neutral_colour.text_rgba, 0x99AABBCCu);
	return true;
}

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
    for (uint32 FamilyIdx = 0u; FamilyIdx < ProceduralModels::kNativeTreeFamilyCount; ++FamilyIdx)
    {
        const auto Family = static_cast<NativeTreeFamily>(FamilyIdx);
        for (uint32 Variant = 0u; Variant < ProceduralModels::kTreeVariantCount; ++Variant)
        {
            const MeshData TreeData = ProceduralModels::BuildNativeTreeMesh(Family, Variant);
            TestTrue(FString::Printf(TEXT("Native tree family %u variant %u valid"), FamilyIdx, Variant),
                TreeData.IsValid() && !TreeData.positions.empty());
            UStaticMesh* TreeSM = ATtdGameWorldActor::BuildProceduralMeshForTest(GetTransientPackage(), TreeData);
            TestNotNull(FString::Printf(TEXT("Native tree family %u variant %u UStaticMesh built"), FamilyIdx, Variant),
                TreeSM);
        }
    }

    const ATtdGameWorldActor* WorldActorCDO = GetDefault<ATtdGameWorldActor>();
    TestNotNull(TEXT("WorldActor CDO available"), WorldActorCDO);
    if (WorldActorCDO)
    {
        const int32 ExpectedSlots = static_cast<int32>(
            ProceduralModels::kNativeTreeFamilyCount * ProceduralModels::kTreeVariantCount);
        TestEqual(TEXT("WorldActor registers all 21 native tree family+variant ISMC slots"),
            WorldActorCDO->GetNativeTreeVariantSlotCount(), ExpectedSlots);
        TSet<UInstancedStaticMeshComponent*> UniqueTreeComponents;
        for (uint32 FamilyIdx = 0u; FamilyIdx < ProceduralModels::kNativeTreeFamilyCount; ++FamilyIdx)
        {
            const auto Family = static_cast<NativeTreeFamily>(FamilyIdx);
            for (uint32 Variant = 0u; Variant < ProceduralModels::kTreeVariantCount; ++Variant)
            {
                UInstancedStaticMeshComponent* Comp = WorldActorCDO->GetNativeTreeInstances(Family, Variant);
                TestNotNull(FString::Printf(TEXT("Tree ISMC family %u variant %u registered"), FamilyIdx, Variant), Comp);
                if (Comp)
                {
                    UniqueTreeComponents.Add(Comp);
                }
            }
        }
        TestEqual(TEXT("All 21 native tree family+variant ISMCs are distinct components"),
            UniqueTreeComponents.Num(), ExpectedSlots);
        TestEqual(TEXT("Variant 0 aliases TreeInstances"),
            WorldActorCDO->GetNativeTreeInstances(NativeTreeFamily::TemperateDeciduous, 0u),
            WorldActorCDO->TreeInstances.Get());
        TestEqual(TEXT("Variant 0 aliases ConiferTreeInstances"),
            WorldActorCDO->GetNativeTreeInstances(NativeTreeFamily::Conifer, 0u),
            WorldActorCDO->ConiferTreeInstances.Get());
        TestEqual(TEXT("Variant 0 aliases CactusInstances"),
            WorldActorCDO->GetNativeTreeInstances(NativeTreeFamily::Cactus, 0u),
            WorldActorCDO->CactusInstances.Get());
    }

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FTtd3dNativeHostInviteStatusTest,
    "Ttd3d.Multiplayer.HostInviteStatus",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtd3dNativeHostInviteStatusTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Pending invite shows coordinator wait state"),
		Ttd3dNativeHostInviteCodeStatusText(1, FString()).ToString(),
		FString(TEXT("Waiting for OpenTTD to assign an invite code…")));
	TestEqual(TEXT("Unavailable invite explains failure"),
		Ttd3dNativeHostInviteCodeStatusText(3, FString()).ToString(),
		FString(TEXT("OpenTTD could not obtain an invite code. Invite-only access is unavailable.")));
	TestEqual(TEXT("Assigned invite code is shareable as text"),
		Ttd3dNativeHostInviteCodeStatusText(2, TEXT("+ABC123")).ToString(),
		FString(TEXT("Invite code: +ABC123")));
	TestEqual(TEXT("Empty available state does not display an empty code"),
		Ttd3dNativeHostInviteCodeStatusText(2, FString()).ToString(),
		FString(TEXT("OpenTTD reported an invite code but did not publish its value.")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FTtd3dNativeTownRenameResultTargetTest,
    "Ttd3d.OpenTTD.TownRenameResultTarget",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtd3dNativeTownRenameResultTargetTest::RunTest(const FString& Parameters)
{
	constexpr int32 TownId = 37;
	TestEqual(TEXT("RenameTown success and rejection results retain request town id"),
		Ttd3dNativeCommandTargetEntityId(Ttd3dBridge::RequestKind::RenameTown, TownId),
		static_cast<uint32>(TownId));
	TestEqual(TEXT("Invalid RenameTown request has no target id"),
		Ttd3dNativeCommandTargetEntityId(Ttd3dBridge::RequestKind::RenameTown, -1),
		UINT32_MAX);
	TestEqual(TEXT("Unrelated result does not acquire a town target id"),
		Ttd3dNativeCommandTargetEntityId(Ttd3dBridge::RequestKind::BuildSingleRail, TownId),
		UINT32_MAX);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FTtd3dNativeWaypointRenameResultTargetTest,
    "Ttd3d.OpenTTD.WaypointRenameResultTarget",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtd3dNativeWaypointRenameResultTargetTest::RunTest(const FString& Parameters)
{
	constexpr uint32 WaypointId = 91;
	TestEqual(TEXT("Waypoint rename result uses the explicit StationID request field"),
		Ttd3dNativeCommandTargetEntityId(Ttd3dBridge::RequestKind::RenameWaypoint, 0, WaypointId), WaypointId);
	TestEqual(TEXT("Invalid waypoint rename result retains the invalid target"),
		Ttd3dNativeCommandTargetEntityId(Ttd3dBridge::RequestKind::RenameWaypoint, 0, UINT32_MAX), UINT32_MAX);
	return true;
}
