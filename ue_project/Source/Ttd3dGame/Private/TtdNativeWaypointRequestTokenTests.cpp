#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "TtdNativeWaypointRequestToken.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativeWaypointRequestTokenTest,
	"Ttd3d.OpenTTD.WaypointRequestTokens",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativeWaypointRequestTokenTest::RunTest(const FString& Parameters)
{
	using TtdNativeWaypointRequestToken::FToken;
	const FToken Submitted{12, 0, 32, 0, 7, 3};
	TestTrue(TEXT("A response is accepted when its complete request identity is still selected"),
		TtdNativeWaypointRequestToken::IsStillDesired(Submitted, Submitted, 7, 3));
	const FToken NewWaypoint{29, 0, 32, 0, 7, 3};
	TestFalse(TEXT("A finishing A request cannot clear or replace a newer B selection"),
		TtdNativeWaypointRequestToken::IsStillDesired(Submitted, NewWaypoint, 7, 3));
	const FToken NewPage{12, 32, 32, 41, 7, 3};
	TestFalse(TEXT("A first page response cannot overwrite a newer vehicle page request"),
		TtdNativeWaypointRequestToken::IsStillDesired(Submitted, NewPage, 7, 3));
	TestFalse(TEXT("A result from a replaced map generation is discarded"),
		TtdNativeWaypointRequestToken::IsStillDesired(Submitted, Submitted, 8, 3));
	TestFalse(TEXT("A result from an old helper epoch is discarded after reconnect"),
		TtdNativeWaypointRequestToken::IsStillDesired(Submitted, Submitted, 7, 4));
	return true;
}

#endif
