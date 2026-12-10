#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "TtdNativeRailStationJoinPickerRows.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativeRailStationJoinPickerRowsTest,
    "Ttd3d.OpenTTD.RailStationJoinPickerRows",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativeRailStationJoinPickerRowsTest::RunTest(const FString& Parameters)
{
    TArray<Ttd3dBridge::NativeEntityRecord> Candidates;
    Ttd3dBridge::NativeEntityRecord Station{};
    Station.kind = static_cast<uint8>(Ttd3dBridge::EntityKind::Station);
    Station.id = 2;
    FCStringAnsi::Strncpy(Station.name, "Wrendinghead Mines", UE_ARRAY_COUNT(Station.name));
    Station.tile_x = 70;
    Station.tile_y = 15;
    Candidates.Add(Station);
    Station.id = 9;
    FCStringAnsi::Strncpy(Station.name, "Northwich", UE_ARRAY_COUNT(Station.name));
    Station.tile_x = 103;
    Station.tile_y = 81;
    Candidates.Add(Station);
    Station.kind = static_cast<uint8>(Ttd3dBridge::EntityKind::Town);
    Station.id = 33;
    Candidates.Add(Station);

    TArray<uint32> Selected;
    const TSharedRef<SVerticalBox> Rows = ttd3d::ui::MakeNativeRailStationJoinPickerRows(
        Candidates, [&Selected](uint32 StationId) { Selected.Add(StationId); });
    FChildren* Children = Rows->GetChildren();
    TestEqual(TEXT("Picker creates Create new plus one row for each station candidate"), Children->Num(), 3);
    if (Children->Num() != 3) return false;

#if !UE_BUILD_SHIPPING
    for (int32 Index = 0; Index < Children->Num(); ++Index)
    {
        const TSharedRef<SButton> Button = StaticCastSharedRef<SButton>(Children->GetChildAt(Index));
        Button->SimulateClick();
    }
    TestEqual(TEXT("Each simulated picker row click reaches its choice callback"), Selected.Num(), 3);
    if (Selected.Num() != 3) return false;
    TestEqual(TEXT("Clicking the first real row chooses the distinct Create new sentinel"),
        Selected[0], Ttd3dBridge::RAIL_STATION_JOIN_CREATE_NEW);
    TestEqual(TEXT("Clicking the first station row submits its native StationID"), Selected[1], 2u);
    TestEqual(TEXT("Clicking the second station row submits its native StationID"), Selected[2], 9u);
#endif
    return true;
}

#endif
