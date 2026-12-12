#include "TtdNativeFleetRows.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtd3dNativeAircraftFleetRowsTest,
    "Ttd3d.OpenTTD.NativeAircraftFleetRows",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtd3dNativeAircraftFleetRowsTest::RunTest(const FString& Parameters)
{
    Ttd3dBridge::VehicleRecord Aircraft{};
    Aircraft.vehicle_type = 3;
    Aircraft.id = 42;
    Ttd3dBridge::VehicleDetailRecord Primary{};
    Primary.id = 42;
    TestTrue(TEXT("Primary aircraft with matching detail is included"), TtdNativeFleetRows::Include(Aircraft, &Primary));
    Aircraft.id = 43;
    TestFalse(TEXT("Aircraft component cannot use its primary's detail"), TtdNativeFleetRows::Include(Aircraft, &Primary));
    TestFalse(TEXT("Aircraft without a detail is omitted even in a partial snapshot"), TtdNativeFleetRows::Include(Aircraft, nullptr));
    Aircraft.vehicle_type = 0;
    TestTrue(TEXT("Train wagons remain selectable without their own detail"), TtdNativeFleetRows::Include(Aircraft, nullptr));
    return true;
}
#endif
