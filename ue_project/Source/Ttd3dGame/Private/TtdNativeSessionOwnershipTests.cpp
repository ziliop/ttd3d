#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "TtdNativeSessionOwnership.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtd3dNativeSessionOwnershipTest,
    "Ttd3d.OpenTTD.NativeSessionOwnership",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtd3dNativeSessionOwnershipTest::RunTest(const FString& Parameters)
{
    using TtdNativeSessionOwnership::ShouldInvalidate;
    TestFalse(TEXT("Stable connection retains ownership"), ShouldInvalidate(7, true, 7));
    TestTrue(TEXT("Lost mapping invalidates before a failed reconnect"), ShouldInvalidate(7, false, 0));
    TestTrue(TEXT("Lost mapping invalidates before a same-epoch reconnect"), ShouldInvalidate(7, false, 7));
    TestTrue(TEXT("Changed epoch invalidates established ownership"), ShouldInvalidate(7, true, 8));
    TestFalse(TEXT("Initial connection has no old ownership"), ShouldInvalidate(0, false, 0));
    return true;
}
