#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"
#include "TtdGameWorldActor.h"
#include "TtdNativeTransparency.h"
#include "TtdNativeMapSignRequest.h"
#include "presentation_3d/FacilityModels.hpp"
#include "presentation_3d/NativeBridgeSpan.hpp"
#include "presentation_3d/NativeCatenary.hpp"
#include "presentation_3d/NativeRailPath.hpp"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativeTransparencyTest, "Ttd3d.NativeTransparency",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativeTransparencyTest::RunTest(const FString& Parameters)
{
    using Category = ETtdTransparencyCategory;
    using Action = ETtdTransparencyAction;
    using Mode = ETtdSceneVisibility;
    using namespace ttd3d::presentation;

    FTtdNativeMapSignRequest SignRequest;
    const uint64 Expired = SignRequest.Begin();
    TestFalse(TEXT("An ordinary bridge response cannot clear a queued sign edit"), SignRequest.ExpireLostSubmission(104));
    TestTrue(TEXT("Discarding an expired queued sign action unlocks the sign editor"), SignRequest.DiscardQueued(Expired));
    TestFalse(TEXT("Discarding the same queued sign action is idempotent"), SignRequest.DiscardQueued(Expired));

    const uint64 ReplacedMap = SignRequest.Begin();
    SignRequest.Reset();
    const uint64 Next = SignRequest.Begin();
    TestFalse(TEXT("A stale map action cannot clear the next queued sign edit"), SignRequest.DiscardQueued(ReplacedMap));
    SignRequest.MarkSubmitted(Next, 106);
    TestFalse(TEXT("Discarding a submitted edit cannot clear its in-flight request"), SignRequest.DiscardQueued(Next));
    TestFalse(TEXT("Another command result cannot finish the sign edit"), SignRequest.Complete(105));
    TestTrue(TEXT("Only the sign bridge sequence completes the edit"), SignRequest.Complete(106));
    const uint64 TimedOut = SignRequest.Begin();
    SignRequest.MarkSubmitted(TimedOut, 107);
    TestTrue(TEXT("The sign editor unlocks when its submitted request times out"), SignRequest.ExpireLostSubmission(0));
    TestFalse(TEXT("A timed-out sign action no longer blocks sign placement"), SignRequest.IsPending());

    FTtdNativeTransparency SignPreferences;
    SignPreferences.Apply(Category::Signs, Action::ToggleTransparency);
    TestTrue(TEXT("Map sign transparency leaves wires solid"),
        SignPreferences.GetVisibility(Category::Signs) == Mode::Translucent &&
        SignPreferences.GetVisibility(Category::Catenary) == Mode::Solid);
    SignPreferences.Apply(Category::Signs, Action::ToggleLock);
    SignPreferences.ToggleUnlocked();
    TestTrue(TEXT("Bulk transparency retains the locked map sign preference"),
        SignPreferences.GetVisibility(Category::Signs) == Mode::Translucent &&
        SignPreferences.GetVisibility(Category::Catenary) == Mode::Translucent);
    SignPreferences.Apply(Category::Signs, Action::ToggleInvisibility);
    TestTrue(TEXT("The individual map sign shortcut can hide the locked category"),
        SignPreferences.GetVisibility(Category::Signs) == Mode::Hidden);

    FTtdNativeTransparency Preferences;
    Preferences.Apply(Category::Trees, Action::ToggleInvisibilityPreference);
    TestTrue(TEXT("Invisibility preference preserves solid mode"), Preferences.GetVisibility(Category::Trees) == Mode::Solid);
    Preferences.Apply(Category::Trees, Action::ToggleTransparency);
    TestTrue(TEXT("Transparency toggle follows the invisibility preference"), Preferences.GetVisibility(Category::Trees) == Mode::Hidden);
    Preferences.Apply(Category::Trees, Action::ToggleLock);
    Preferences.ToggleUnlocked();
    TestTrue(TEXT("First bulk toggle makes unlocked houses translucent"), Preferences.GetVisibility(Category::Houses) == Mode::Translucent);
    TestTrue(TEXT("Bulk toggle keeps the locked trees hidden"), Preferences.GetVisibility(Category::Trees) == Mode::Hidden);
    Preferences.ToggleUnlocked();
    TestTrue(TEXT("Second bulk toggle restores unlocked solid mode"), Preferences.GetVisibility(Category::Houses) == Mode::Solid);
    Preferences.Apply(Category::Trees, Action::ToggleInvisibility);
    TestTrue(TEXT("Individual shortcut restores even a locked category"), Preferences.GetVisibility(Category::Trees) == Mode::Solid);
    TestFalse(TEXT("Individual invisibility shortcut clears the preference"), Preferences.IsInvisibilityPreferred(Category::Trees));

    Preferences.Apply(Category::Bridges, Action::ToggleTransparency);
    TestTrue(TEXT("Bridges can be made translucent without changing structures"),
        Preferences.GetVisibility(Category::Bridges) == Mode::Translucent &&
        Preferences.GetVisibility(Category::Structures) == Mode::Solid);
    Preferences.Apply(Category::Bridges, Action::ToggleInvisibility);
    TestTrue(TEXT("Bridge invisibility shortcut hides the bridge category"), Preferences.GetVisibility(Category::Bridges) == Mode::Hidden);

    constexpr float Tile = 1600.0f;
    constexpr float HeadDistance = Tile * 4.0f;
    const auto Sections = NativeBridgeDeckSections(HeadDistance, Tile);
    const auto& First = Sections[0];
    const auto& Span = Sections[1];
    const auto& Last = Sections[2];
    TestFalse(TEXT("First bridge head stays opaque"), First.is_middle);
    TestTrue(TEXT("Only the lifted middle changes visibility"), Span.is_middle);
    TestFalse(TEXT("Last bridge head stays opaque"), Last.is_middle);
    TestEqual(TEXT("Bridge head extends from one edge of its tile"), First.range.begin_cm, -Tile / 2.0f);
    TestEqual(TEXT("The middle starts at the inner bridge head edge"), Span.range.begin_cm, First.range.end_cm);
    TestEqual(TEXT("The middle ends at the last head edge"), Span.range.end_cm, Last.range.begin_cm);
    TestEqual(TEXT("The last head covers its whole tile"), Last.range.end_cm - Last.range.begin_cm, Tile);
    TestFalse(TEXT("Adjacent bridge heads have no span to hide"), NativeBridgeDeckSections(Tile, Tile)[1].range.HasLength());

    const NativeBridgeRange ContinuousRail{0.0f, HeadDistance};
    const auto SpanRail = Span.range.Intersect(ContinuousRail);
    const auto FirstRail = First.range.Intersect(ContinuousRail);
    const auto LastRail = Last.range.Intersect(ContinuousRail);
    TestTrue(TEXT("Elevated rails join the rail approaches without overlaps"),
        FirstRail.begin_cm == 0.0f && FirstRail.end_cm == SpanRail.begin_cm &&
        SpanRail.end_cm == LastRail.begin_cm && LastRail.end_cm == HeadDistance);
    const NativeBridgeRange BoundarySleeper{Span.range.begin_cm - 15.0f, Span.range.begin_cm + 15.0f};
    TestEqual(TEXT("Opaque sleeper geometry stops exactly at the bridge head edge"),
        First.range.Intersect(BoundarySleeper).end_cm, Span.range.begin_cm);

    const ATtdGameWorldActor* BridgeWorld = GetDefault<ATtdGameWorldActor>();
    const UProceduralMeshComponent* BridgeDeck = BridgeWorld->BridgeSpanMeshComponent.Get();
    const UProceduralMeshComponent* BridgeTrack = BridgeWorld->BridgeTrackMeshComponent.Get();
    if (TestNotNull(TEXT("Bridge span component is registered"), BridgeDeck) &&
        TestNotNull(TEXT("Elevated bridge rails have their own component"), BridgeTrack))
    {
        TestTrue(TEXT("Bridge cover cannot alter world terrain picking"),
            BridgeDeck != BridgeWorld->StructureMeshComponent.Get() &&
            BridgeTrack != BridgeWorld->TrackMeshComponent.Get() &&
            BridgeDeck->GetCollisionEnabled() == ECollisionEnabled::NoCollision &&
            BridgeTrack->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
    }

    using Layer = ETtdCatenaryLayer;
    TestTrue(TEXT("Rail catenary on an invisible bridge can remain solid"),
        IsTtdCatenaryLayerVisible(Layer::General, Mode::Solid, Mode::Hidden));
    TestFalse(TEXT("Road catenary on an invisible bridge follows the deck"),
        IsTtdCatenaryLayerVisible(Layer::ElevatedRoad, Mode::Solid, Mode::Hidden));
    TestFalse(TEXT("A solid low bridge occludes rail catenary"),
        IsTtdCatenaryLayerVisible(Layer::LowBridgeRail, Mode::Solid, Mode::Solid));
    TestTrue(TEXT("A translucent low bridge reveals separate rail catenary"),
        IsTtdCatenaryLayerVisible(Layer::LowBridgeRail, Mode::Solid, Mode::Translucent));
    TestTrue(TEXT("Native translucent road wires remain visible under a solid low bridge"),
        IsTtdCatenaryLayerVisible(Layer::LowBridgeRoad, Mode::Translucent, Mode::Solid));
    TestFalse(TEXT("Hidden wires stay hidden even if the bridge is transparent"),
        IsTtdCatenaryLayerVisible(Layer::LowBridgeRail, Mode::Hidden, Mode::Translucent));

    NativeCatenaryTile Powered{};
    Powered.surface.tile_size_cm = 1600.0f;
    Powered.surface.z_west = Powered.surface.z_south = 200.0f;
    MeshData Wires;
    AppendNativeTileCatenary(Powered, Wires);
    TestTrue(TEXT("Tile data without native power directions emits no wires"), Wires.positions.empty());

    Powered.rail_track_bits = 1;
    Powered.allow_rail_masts = false;
    Powered.detailed = false;
    AppendNativeTileCatenary(Powered, Wires);
    MeshData NeighbourWires;
    Powered.surface.tile_x = 1;
    Powered.surface.z_north = Powered.surface.z_east = 200.0f;
    Powered.surface.z_west = Powered.surface.z_south = 400.0f;
    AppendNativeTileCatenary(Powered, NeighbourWires);
    if (!TestTrue(TEXT("Each compact wire is one two-ring segment"),
        Wires.positions.size() == 8 && NeighbourWires.positions.size() == 8)) return false;
    const float LastContactZ = (Wires.positions[4].z + Wires.positions[6].z) * 0.5f;
    const float FirstContactZ = (NeighbourWires.positions[0].z + NeighbourWires.positions[2].z) * 0.5f;
    TestTrue(TEXT("Sloped compact rail wires are valid and meet at the native adjacent boundary"),
        Wires.IsValid() && NeighbourWires.IsValid() && FMath::IsNearlyEqual(LastContactZ, FirstContactZ) &&
        FMath::IsNearlyEqual(0.5f * (Wires.positions[4].x + Wires.positions[6].x),
            0.5f * (NeighbourWires.positions[0].x + NeighbourWires.positions[2].x)));

    Powered.surface = {};
    Powered.rail_track_bits = 0;
    Powered.road_bits = kNativeRoadBitNW;
    Powered.tram_bits = kNativeRoadBitNW | kNativeRoadBitSW;
    Powered.detailed = true;
    MeshData MixedWires;
    AppendNativeTileCatenary(Powered, MixedWires);
    Powered.road_bits = 0;
    MeshData TramWires;
    AppendNativeTileCatenary(Powered, TramWires);
    TestTrue(TEXT("Overlapping road and tram directions share one modeled wire"), MixedWires.IsValid() &&
        MixedWires.positions.size() == TramWires.positions.size() && MixedWires.indices == TramWires.indices);

    auto CheckSplit = [this](const TCHAR* Name, const MeshData& Original, const MeshData& Ground, const MeshData& Above)
    {
        TestTrue(FString::Printf(TEXT("%s has valid nonempty ground and model parts"), Name),
            Ground.IsValid() && !Ground.positions.empty() && Above.IsValid() && !Above.positions.empty());
        TestEqual(FString::Printf(TEXT("%s split keeps all triangles"), Name),
            Ground.indices.size() + Above.indices.size(), Original.indices.size());
    };
    MeshData StationGround;
    const MeshData StationAbove = ProceduralModels::BuildStationMesh(&StationGround);
    CheckSplit(TEXT("Rail station"), ProceduralModels::BuildStationMesh(), StationGround, StationAbove);
    for (const AirportArchetype Type : {AirportArchetype::SmallAirfield, AirportArchetype::CityAirport,
        AirportArchetype::InternationalHub, AirportArchetype::IntercontinentalHub, AirportArchetype::Heliport,
        AirportArchetype::Helidepot, AirportArchetype::Helistation})
    {
        MeshData Ground;
        const MeshData Above = FacilityModels::BuildAirportMesh(Type, &Ground);
        CheckSplit(*FString::Printf(TEXT("Airport %d"), static_cast<int32>(Type)),
            FacilityModels::BuildAirportMesh(Type), Ground, Above);
    }

    UStaticMesh* Mesh = ATtdGameWorldActor::BuildProceduralMeshForTest(GetTransientPackage(), StationAbove, &StationGround);
    if (TestNotNull(TEXT("Unreal creates the split station mesh"), Mesh) &&
        TestNotNull(TEXT("Station mesh has render data"), Mesh->GetRenderData()))
    {
        const FStaticMeshLODResources& Lod = Mesh->GetRenderData()->LODResources[0];
        const int32 ModelSlot = Mesh->GetMaterialIndex(FName(TEXT("AboveGround")));
        TestEqual(TEXT("Station model is assigned the second material slot"), ModelSlot, 1);
        TestEqual(TEXT("Station has two independent renderer sections"), Lod.Sections.Num(), 2);
        if (Lod.Sections.Num() == 2)
        {
            TestEqual(TEXT("Ground section keeps the original slot"), Lod.Sections[0].MaterialIndex, 0);
            TestEqual(TEXT("Above-ground section uses the changed slot"), Lod.Sections[1].MaterialIndex, ModelSlot);
        }
    }

    const UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/Materials/M_TtdTransparency.M_TtdTransparency"));
    if (TestNotNull(TEXT("Transparency material loads"), Material))
        TestTrue(TEXT("Transparency shader uses a translucent blend mode"), Material->GetBlendMode() == BLEND_Translucent);
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
