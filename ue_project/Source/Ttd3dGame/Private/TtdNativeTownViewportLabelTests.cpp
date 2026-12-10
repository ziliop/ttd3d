#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "TtdNativeTownViewportLabels.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativeTownViewportLabelsTest, "Ttd3d.OpenTTD.TownViewportLabels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativeTownViewportLabelsTest::RunTest(const FString& Parameters)
{
	using namespace TtdNativeTownViewportLabels;

	Ttd3dBridge::NativeEntityRecord Town{};
	Town.kind = static_cast<uint8>(Ttd3dBridge::EntityKind::Town);
	Town.id = 7;
	Town.tile_x = 12;
	Town.tile_y = 23;
	TestTrue(TEXT("Town ID and anchor inside native map are eligible"), IsEligibleTownRecord(Town, 64, 64));

	Town.kind = static_cast<uint8>(Ttd3dBridge::EntityKind::Station);
	TestFalse(TEXT("Station records are not rendered as town signs"), IsEligibleTownRecord(Town, 64, 64));
	Town.kind = static_cast<uint8>(Ttd3dBridge::EntityKind::Town);
	Town.tile_x = -1;
	TestFalse(TEXT("Negative town anchors are rejected before projection"), IsEligibleTownRecord(Town, 64, 64));
	Town.tile_x = 64;
	TestFalse(TEXT("Town anchors at the exclusive map edge are rejected"), IsEligibleTownRecord(Town, 64, 64));
	Town.tile_x = 12;
	Town.id = UINT16_MAX + 1u;
	TestFalse(TEXT("IDs unsupported by the existing town detail path are rejected"), IsEligibleTownRecord(Town, 64, 64));

	TestTrue(TEXT("Labels remain visible at close and mid zoom"), IsZoomVisible(5600.0f) && IsZoomVisible(16000.0f));
	TestFalse(TEXT("Labels hide beyond the useful viewport zoom"), IsZoomVisible(MaxVisibleCameraArmLengthCm + 1.0f));
	TestFalse(TEXT("Non-finite zoom cannot expose labels"), IsZoomVisible(std::numeric_limits<float>::infinity()));

	const FBox2D First(FVector2D(10.0f, 10.0f), FVector2D(100.0f, 35.0f));
	const FBox2D Overlap(FVector2D(104.0f, 12.0f), FVector2D(170.0f, 40.0f));
	const FBox2D Separate(FVector2D(120.0f, 50.0f), FVector2D(180.0f, 80.0f));
	TestTrue(TEXT("Visible hit rectangle responds to a click"), ContainsScreenPoint(First, FVector2D(20.0f, 20.0f)));
	TestTrue(TEXT("Nearby signs are suppressed to keep targets distinct"), OverlapsWithPadding(First, Overlap, LabelOverlapPaddingPx));
	TestFalse(TEXT("Separated signs remain independently clickable"), OverlapsWithPadding(First, Separate, LabelOverlapPaddingPx));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
