#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "StaticMeshResources.h"
#include "TtdGameWorldActor.h"
#include "TtdNativeTransparency.h"
#include "presentation_3d/FacilityModels.hpp"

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
