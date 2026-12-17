#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "TtdNativeDockPreview.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativeDockPreviewTest, "Ttd3d.OpenTTD.NativeDockPreview",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativeDockPreviewTest::RunTest(const FString& Parameters)
{
    FTtdNativeDockPreview P;
    P.Begin(7, 12, 14, 3, 4);
    TestTrue(TEXT("Pending while quote is in flight"), P.Pending);
    TestFalse(TEXT("Other hover cannot reuse result"), P.Matches(13, 14, 3, 4));
    P.Complete(6, 3, 4, true, 0, 4096, 4096, 10);
    TestTrue(TEXT("Stale reply cannot complete request"), P.Pending);
    const uint32 Packed = Ttd3dBridge::DOCK_QUOTE_VALID | 4095u | (4094u << 12) | (1u << 24);
    P.Complete(7, 3, 4, true, Packed, 4096, 4096, 123);
    TestTrue(TEXT("Native snapped footprint accepted at largest coordinate"), P.Valid);
    TestEqual(TEXT("Shore X"), P.ShoreX, 4095);
    TestEqual(TEXT("Water Y"), P.WaterY, 4095);
    TestEqual(TEXT("Cost"), P.Cost, int64(123));
    TestFalse(TEXT("Map change invalidates cached target"), P.Matches(12, 14, 4, 4));
    for (uint32 Missing : {0u, 42u, UINT32_MAX}) {
        P.Begin(8, 12, 14, 3, 4); P.Complete(8, 3, 4, true, Missing, 4096, 4096, 1);
        TestFalse(TEXT("Legacy or missing target never confirms a footprint"), P.Valid);
        TestFalse(TEXT("Missing target remains unknown"), P.Resolved);
    }
    P.Begin(9, 12, 14, 3, 4); P.Invalidate();
    P.Complete(9, 3, 4, true, Packed, 4096, 4096, 1);
    TestFalse(TEXT("Tool change discards pending reply"), P.Valid);
    P.Begin(10, 12, 14, 3, 4); P.Complete(10, 3, 4, false, UINT32_MAX, 4096, 4096, 0);
    TestTrue(TEXT("Native rejected quote is resolved invalid"), P.Resolved && !P.Valid);
    return true;
}
