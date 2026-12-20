#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "TtdNativeSpeedText.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtd3dNativeSpeedTextTest,
    "Ttd3d.OpenTTD.NativeSpeedText",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtd3dNativeSpeedTextTest::RunTest(const FString& Parameters)
{
    const char Metric[64] = "90 km/h";
    const char Imperial[64] = "56 mph";
    const char Empty[64] = {};
    const char InvalidUtf8[4] = {static_cast<char>(0xFF), 0, 0, 0};
    char Unterminated[64];
    FMemory::Memset(Unterminated, 'x', sizeof(Unterminated));
    TestEqual(TEXT("Native metric text is preserved"), TtdNativeSpeedText(Metric), FString(TEXT("90 km/h")));
    TestEqual(TEXT("Native unit changes are preserved"), TtdNativeSpeedText(Imperial), FString(TEXT("56 mph")));
    TestEqual(TEXT("Empty speed is unavailable"), TtdNativeSpeedText(Empty), FString(TEXT("Unavailable")));
    TestEqual(TEXT("Invalid UTF-8 speed is unavailable"), TtdNativeSpeedText(InvalidUtf8), FString(TEXT("Unavailable")));
    TestEqual(TEXT("Unterminated speed is unavailable"), TtdNativeSpeedText(Unterminated), FString(TEXT("Unavailable")));
    return true;
}
