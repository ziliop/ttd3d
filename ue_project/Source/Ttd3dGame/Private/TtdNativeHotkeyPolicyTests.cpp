#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "TtdGameWorldActor.h"
#include "TtdPlayerController.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativeHotkeyErrorPresentationTest,
	"Ttd3d.OpenTTD.NativeHotkeyMapSignRepeatedError",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativeHotkeyErrorPresentationTest::RunTest(const FString& Parameters)
{
	UWorld* TestWorld = UWorld::CreateWorld(EWorldType::Game, false,
		FName(TEXT("TTD3D_NativeHotkeyErrorPresentationTestWorld")));
	if (!TestNotNull(TEXT("Transient test world can be created without starting a helper"), TestWorld)) return false;

	ATtdGameWorldActor* Actor = TestWorld->SpawnActor<ATtdGameWorldActor>();
	if (!TestNotNull(TEXT("Native-world actor can spawn without starting its BeginPlay helper"), Actor))
	{
		TestWorld->DestroyWorld(false);
		return false;
	}

	Actor->NativeMapGeneration = 7;

	auto CompleteMapSign = [Actor](int32 Sequence, Ttd3dBridge::RequestKind Kind, bool bSucceeded,
		const FString& ErrorMessage, uint32 TargetEntityId = UINT32_MAX, uint32 Revision = 12)
	{
		const uint64 Token = Actor->NativeMapSignRequest.Begin();
		Actor->NativeMapSignRequest.MarkSubmitted(Token, Sequence);

		FTtdOpenTTDCommandResult Result;
		Result.Sequence = Sequence;
		Result.Kind = Kind;
		Result.bSucceeded = bSucceeded;
		Result.TargetEntityId = TargetEntityId;
		Result.MapGeneration = Actor->NativeMapGeneration;
		Result.MapSignRevision = Revision;
		Result.ErrorMessage = ErrorMessage;
		Actor->CompleteNativeMapSignCommand(Result);
	};

	const FString IdenticalFailure = TEXT("OpenTTD rejected the sign rename.");
	CompleteMapSign(41, Ttd3dBridge::RequestKind::RenameMapSign, false, IdenticalFailure);
	TestFalse(TEXT("First map-sign failure completes the pending sign request"), Actor->IsNativeMapSignCommandPending());
	TestTrue(TEXT("First map-sign failure classifies toast as active native error presentation"),
		Actor->HasActiveNativeErrorPresentation());
	TestEqual(TEXT("First map-sign failure stores the native error message"),
		Actor->GetLastToastMessage(), IdenticalFailure);

	// Repeat the exact same failure message without dismissing the first toast.
	CompleteMapSign(42, Ttd3dBridge::RequestKind::RenameMapSign, false, IdenticalFailure);
	TestFalse(TEXT("Repeated identical map-sign failure completes the pending sign request"),
		Actor->IsNativeMapSignCommandPending());
	TestTrue(TEXT("Repeated identical map-sign failure remains classified as active native error presentation"),
		Actor->HasActiveNativeErrorPresentation());
	TestEqual(TEXT("Repeated identical map-sign failure preserves the error toast message"),
		Actor->GetLastToastMessage(), IdenticalFailure);
	TestTrue(TEXT("Space-dismiss clears repeated identical map-sign error presentation"),
		Actor->DismissNativeErrorPresentation());
	TestFalse(TEXT("Dismissed map-sign error presentation is no longer active"),
		Actor->HasActiveNativeErrorPresentation());
	TestTrue(TEXT("Dismissing map-sign error clears the toast text"), Actor->GetLastToastMessage().IsEmpty());

	// Repeat identical default-message failures (empty ErrorMessage).
	CompleteMapSign(43, Ttd3dBridge::RequestKind::PlaceMapSign, false, FString());
	TestTrue(TEXT("Default map-sign failure classifies as active native error presentation"),
		Actor->HasActiveNativeErrorPresentation());
	CompleteMapSign(44, Ttd3dBridge::RequestKind::PlaceMapSign, false, FString());
	TestTrue(TEXT("Repeated identical default map-sign failure remains dismissible as native error"),
		Actor->HasActiveNativeErrorPresentation());
	TestTrue(TEXT("Space-dismiss clears repeated default map-sign error presentation"),
		Actor->DismissNativeErrorPresentation());

	// Successful map-sign feedback remains a non-error informational toast.
	CompleteMapSign(45, Ttd3dBridge::RequestKind::PlaceMapSign, true, FString(), 9, 13);
	TestFalse(TEXT("Successful map-sign placement toast is not classified as a native error"),
		Actor->HasActiveNativeErrorPresentation());
	TestEqual(TEXT("Successful map-sign placement keeps its info toast"),
		Actor->GetLastToastMessage(), FString(TEXT("OpenTTD placed the sign.")));
	TestFalse(TEXT("Space-dismiss leaves successful map-sign info toast untouched"),
		Actor->DismissNativeErrorPresentation());
	TestEqual(TEXT("Successful map-sign info toast text remains after Space-dismiss attempt"),
		Actor->GetLastToastMessage(), FString(TEXT("OpenTTD placed the sign.")));

	TestWorld->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativeHotkeyEscapeFenceTest,
	"Ttd3d.OpenTTD.NativeHotkeyEscapeFence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativeHotkeyEscapeFenceTest::RunTest(const FString& Parameters)
{
	UWorld* TestWorld = UWorld::CreateWorld(EWorldType::Game, false,
		FName(TEXT("TTD3D_NativeHotkeyEscapeFenceTestWorld")));
	if (!TestNotNull(TEXT("Transient test world can be created without starting a helper"), TestWorld)) return false;

	ATtdGameWorldActor* WorldActor = TestWorld->SpawnActor<ATtdGameWorldActor>();
	ATtdPlayerController* PC = TestWorld->SpawnActor<ATtdPlayerController>();
	if (!TestNotNull(TEXT("Native-world actor can spawn"), WorldActor) ||
		!TestNotNull(TEXT("Player controller can spawn"), PC))
	{
		TestWorld->DestroyWorld(false);
		return false;
	}

	WorldActor->bNativeOpenTTDViewActive = true;
	PC->SetNativeOpenTTDViewportMode(true);
	TestFalse(TEXT("Entering native viewport mode starts with a clear Esc fence"),
		PC->NativeHotkeyFence.IsEscapeConsumedBySlate());

	// Redundant SetNativeOpenTTDViewportMode(true) while already active must not
	// wipe a same-tick Slate Esc consumption before HandleOpenTtdHotkeys consumes it.
	PC->MarkNativeEscapeConsumedBySlate();
	PC->SetNativeOpenTTDViewportMode(true);
	TestTrue(TEXT("Redundant viewport-mode enable preserves pending same-tick Slate Esc fence"),
		PC->NativeHotkeyFence.IsEscapeConsumedBySlate());

	// HandleOpenTtdHotkeys consumes and clears the fence so future physical Esc is not stranded.
	PC->HandleOpenTtdHotkeys();
	TestFalse(TEXT("HandleOpenTtdHotkeys consumes and clears the per-tick Esc fence"),
		PC->NativeHotkeyFence.IsEscapeConsumedBySlate());

	// Actual viewport mode exit clears any pending fence.
	PC->MarkNativeEscapeConsumedBySlate();
	PC->SetNativeOpenTTDViewportMode(false);
	TestFalse(TEXT("Leaving native viewport mode resets pending Esc fence"),
		PC->NativeHotkeyFence.IsEscapeConsumedBySlate());

	// EndPlay clears any pending fence.
	PC->MarkNativeEscapeConsumedBySlate();
	PC->EndPlay(EEndPlayReason::Destroyed);
	TestFalse(TEXT("EndPlay resets pending Esc fence"),
		PC->NativeHotkeyFence.IsEscapeConsumedBySlate());

	TestWorld->DestroyWorld(false);
	return true;
}

#endif
