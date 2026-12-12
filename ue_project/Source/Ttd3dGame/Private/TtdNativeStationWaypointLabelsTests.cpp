#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "TtdNativeStationWaypointLabels.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativeStationWaypointLabelFilterTest,
    "Ttd3d.OpenTTD.NativeStationWaypointLabelFilters",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativeStationWaypointLabelFilterTest::RunTest(const FString& Parameters)
{
    using namespace TtdNativeStationWaypointLabels;
    Ttd3dBridge::NativeEntityRecord Entity{};
    Entity.kind = static_cast<uint8>(Ttd3dBridge::EntityKind::Station);
    Entity.metric_a = 1u;
    Entity.owner = 0;
    TestTrue(TEXT("Local rail station is displayed with station names enabled"),
        ShouldShowStation(Entity, ShowStationNames, 1u, 0));
    TestFalse(TEXT("Station facility filtering removes facilities that are disabled"),
        ShouldShowStation(Entity, ShowStationNames, 2u, 0));

    Entity.metric_a = 0;
    TestFalse(TEXT("Ghost station is hidden when the native ghost facility filter is off"),
        ShouldShowStation(Entity, ShowStationNames, 1u, 0));
    TestTrue(TEXT("Ghost station uses the native ghost facility filter"),
        ShouldShowStation(Entity, ShowStationNames, FacilityGhost, 0));
    Entity.metric_a = 1;
    Entity.owner = 3;
    TestFalse(TEXT("Foreign station is hidden when competitor signs are off"),
        ShouldShowStation(Entity, ShowStationNames, 1u, 0));
    Entity.owner = 0x10;
    TestTrue(TEXT("Neutral station remains visible when competitor signs are off"),
        ShouldShowStation(Entity, ShowStationNames, 1u, 0));
    TestTrue(TEXT("Neutral station uses the neutral label palette"), UsesNeutralLabelPalette(Entity));
    Entity.owner = 0x12;
    TestFalse(TEXT("Deity owned station follows the competitor filter"),
        ShouldShowStation(Entity, ShowStationNames, 1u, 0));
    Entity.owner = 0xFF;
    TestFalse(TEXT("Invalid owner IDs do not become neutral signs"),
        ShouldShowStation(Entity, ShowStationNames, 1u, 0));
    TestFalse(TEXT("Invalid owner is not mistaken for OWNER_NONE when selecting its palette"),
        UsesNeutralLabelPalette(Entity));

    Entity.kind = static_cast<uint8>(Ttd3dBridge::EntityKind::Waypoint);
    Entity.metric_a = 1u;
    Entity.metric_b = 7;
    Entity.owner = 3;
    TestFalse(TEXT("Foreign rail waypoint follows competitor visibility"),
        ShouldShowWaypoint(Entity, ShowWaypointNames, 0));
    TestTrue(TEXT("Waypoint display does not use station ghost facility filters"),
        ShouldShowWaypoint(Entity, ShowWaypointNames | ShowCompetitorSigns, 0));
    Entity.owner = 0x10;
    TestTrue(TEXT("Neutral rail waypoint remains visible when competitor signs are off"),
        ShouldShowWaypoint(Entity, ShowWaypointNames, 0));
    TestTrue(TEXT("Neutral waypoint uses the neutral label palette"), UsesNeutralLabelPalette(Entity));
    Entity.owner = 0x12;
    TestFalse(TEXT("Deity owned waypoint follows competitor filtering"),
        ShouldShowWaypoint(Entity, ShowWaypointNames, 0));
    Entity.metric_b = 6;
    Entity.owner = 3;
    TestFalse(TEXT("Company-owned buoy is filtered like another waypoint"),
        ShouldShowWaypoint(Entity, ShowWaypointNames, 0));
    Entity.owner = 0x10;
    TestTrue(TEXT("Neutral buoy follows native waypoint-name visibility"),
        ShouldShowWaypoint(Entity, ShowWaypointNames, 0));
    TestTrue(TEXT("Active neutral buoy uses the neutral palette"), UsesNeutralLabelPalette(Entity));
    Entity.owner = 0;
    Entity.metric_a = 0;
    TestTrue(TEXT("Company-owned unused waypoint uses the native grey palette"), UsesNeutralLabelPalette(Entity));
    TestTrue(TEXT("Unused buoy uses the native neutral label palette"), UsesNeutralLabelPalette(Entity));
    TestFalse(TEXT("Waypoint names can be disabled independently"),
        ShouldShowWaypoint(Entity, 0, 0));
    TestFalse(TEXT("Custom map signs owned by OWNER_NONE stay hidden when competitor signs are off"),
        ShouldShowMapSign(0x10, 0, false, false));
    TestTrue(TEXT("Deity map signs remain visible when competitor signs are off"),
        ShouldShowMapSign(0x12, 0, false, true));
    TestTrue(TEXT("Local company map signs remain visible when competitor signs are off"),
        ShouldShowMapSign(0, 0, false, false));
    TestFalse(TEXT("Foreign company map signs are hidden when competitor signs are off"),
        ShouldShowMapSign(1, 0, false, false));
    TestTrue(TEXT("Foreign company map signs are visible when competitor signs are on"),
        ShouldShowMapSign(1, 0, true, false));
    return true;
}

#endif
