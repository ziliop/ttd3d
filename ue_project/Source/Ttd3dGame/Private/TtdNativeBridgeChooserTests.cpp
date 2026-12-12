#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#include "TtdNativeBridgeChooser.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTtd3dNativeBridgeChooserStateTest,
	"Ttd3d.OpenTTD.NativeBridgeChooserState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtd3dNativeBridgeChooserStateTest::RunTest(const FString& Parameters)
{
	TtdNativeBridgeChooser::FToken A;
	A.StartX = 10; A.StartY = 12; A.EndX = 10; A.EndY = 30;
	A.TransportType = 3; A.MapGeneration = 7; A.ServerEpoch = 4; A.RequestId = 1;
	TtdNativeBridgeChooser::FToken B = A;
	B.EndY = 31;
	TestTrue(TEXT("Exact captured query remains current"), TtdNativeBridgeChooser::IsCurrent(A, A, 7, 4));
	TestFalse(TEXT("Old response cannot answer a newer drag"), TtdNativeBridgeChooser::IsCurrent(A, B, 7, 4));
	B = A; ++B.RequestId;
	TestFalse(TEXT("Repeated identical geometry still rejects an earlier request"), TtdNativeBridgeChooser::IsCurrent(A, B, 7, 4));
	TestFalse(TEXT("Map replacement fences an old response"), TtdNativeBridgeChooser::IsCurrent(A, A, 8, 4));
	TestFalse(TEXT("Reconnect fences an old response"), TtdNativeBridgeChooser::IsCurrent(A, A, 7, 5));
	TestFalse(TEXT("Zero map generation is never a valid query token"), TtdNativeBridgeChooser::IsCurrent(A, A, 0, 4));

	TArray<Ttd3dBridge::BridgeCandidateRecord> Candidates;
	Ttd3dBridge::BridgeCandidateRecord Cheap;
	Cheap.bridge_type = 4; Cheap.cost = 3'200'000'000ll; Cheap.speed = 250;
	Ttd3dBridge::BridgeCandidateRecord Expensive;
	Expensive.bridge_type = 2; Expensive.cost = 5'000'000'000ll; Expensive.speed = UINT16_MAX;
	Ttd3dBridge::BridgeCandidateRecord Middle;
	Middle.bridge_type = 1; Middle.cost = 4'000'000'000ll; Middle.speed = 120;
	Candidates = {Cheap, Expensive, Middle};
	TestTrue(TEXT("Remembered bridge fastpath requires native candidate membership"),
		TtdNativeBridgeChooser::HasCandidateType(Candidates, 2));
	TestFalse(TEXT("Unavailable remembered bridge falls back to the chooser"),
		TtdNativeBridgeChooser::HasCandidateType(Candidates, 12));

	TArray<Ttd3dBridge::RailTypeRecord> RailTypes;
	Ttd3dBridge::RailTypeRecord CapturedRailType{};
	CapturedRailType.type = 3;
	CapturedRailType.flags = 0x02;
	Ttd3dBridge::RailTypeRecord OtherAvailableRailType{};
	OtherAvailableRailType.type = 1;
	OtherAvailableRailType.flags = 0x02;
	RailTypes = {CapturedRailType, OtherAvailableRailType};
	TestTrue(TEXT("Captured rail type is available at query time"),
		TtdNativeBridgeChooser::HasAvailableTransportType(RailTypes, 3));
	RailTypes[0].flags = 0;
	TestFalse(TEXT("An availability change rejects the captured type instead of substituting another available type"),
		TtdNativeBridgeChooser::HasAvailableTransportType(RailTypes, 3));
	TestTrue(TEXT("The other rail type remains available but cannot satisfy the captured type"),
		TtdNativeBridgeChooser::HasAvailableTransportType(RailTypes, 1));

	TtdNativeBridgeChooser::SortCandidates(Candidates, TtdNativeBridgeChooser::ESortMode::Cost, false);
	TestEqual(TEXT("Cost sorting compares complete native int64 prices"), Candidates[0].bridge_type, uint8(4));
	TestEqual(TEXT("Cost sorting preserves distinct high prices"), Candidates[2].bridge_type, uint8(2));
	TtdNativeBridgeChooser::SortCandidates(Candidates, TtdNativeBridgeChooser::ESortMode::Speed, false);
	TestEqual(TEXT("Ascending native speed puts unlimited speed after finite speeds"), Candidates.Last().speed, uint16(UINT16_MAX));
	TtdNativeBridgeChooser::SortCandidates(Candidates, TtdNativeBridgeChooser::ESortMode::Speed, true);
	TestEqual(TEXT("Descending native speed handles the unlimited sentinel"), Candidates[0].speed, uint16(UINT16_MAX));
	TtdNativeBridgeChooser::SortCandidates(Candidates, TtdNativeBridgeChooser::ESortMode::Index, false);
	TestEqual(TEXT("Number sorting uses bridge type index"), Candidates[0].bridge_type, uint8(1));
	return true;
}
