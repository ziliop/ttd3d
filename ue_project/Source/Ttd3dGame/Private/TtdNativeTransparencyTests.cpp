#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"
#include "TtdGameWorldActor.h"
#include "TtdNativeTransparency.h"
#include "presentation_3d/FacilityModels.hpp"
#include "presentation_3d/NativeBridgeSpan.hpp"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativeTransparencyTest, "Ttd3d.NativeTransparency",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativeTransparencyTest::RunTest(const FString& Parameters)
{
    using Category = ETtdTransparencyCategory;
    using Action = ETtdTransparencyAction;
    using Mode = ETtdSceneVisibility;
    using namespace ttd3d::presentation;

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
