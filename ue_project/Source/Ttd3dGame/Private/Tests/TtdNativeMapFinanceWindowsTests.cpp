#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "TtdPlayerController.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativeMapFinanceWindowsTest,
	"Ttd3d.OpenTTD.NativeMapFinanceWindows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativeMapFinanceWindowsTest::RunTest(const FString& Parameters)
{
	UWorld* TestWorld = UWorld::CreateWorld(EWorldType::Game, false,
		FName(TEXT("TTD3D_NativeMapFinanceWindowsTestWorld")));
	if (!TestNotNull(TEXT("Transient test world can be created without starting a helper"), TestWorld))
	{
		return false;
	}

	ATtdPlayerController* PC = TestWorld->SpawnActor<ATtdPlayerController>();
	if (!TestNotNull(TEXT("Transient player controller can spawn without starting a helper"), PC))
	{
		TestWorld->DestroyWorld(false);
		return false;
	}

	// Initial state: both windows start closed.
	TestFalse(TEXT("Native map window starts closed"), PC->bShowNativeMapWindow);
	TestFalse(TEXT("Finances window starts closed"), PC->bShowFinancesWindow);

	// Order 1: Map -> Finances.
	PC->SetNativeMapWindowVisible(true);
	TestTrue(TEXT("Opening native map window shows map window"), PC->bShowNativeMapWindow);
	TestFalse(TEXT("Opening native map window keeps finances window closed"), PC->bShowFinancesWindow);

	// Repeat open on map window keeps map open and finances closed.
	PC->SetNativeMapWindowVisible(true);
	TestTrue(TEXT("Repeatedly opening native map window keeps map window open"), PC->bShowNativeMapWindow);
	TestFalse(TEXT("Repeatedly opening native map window keeps finances window closed"), PC->bShowFinancesWindow);

	// Closing finances while map is open leaves map open.
	PC->SetFinancesWindowVisible(false);
	TestTrue(TEXT("Closing finances window while map is open leaves map window open"), PC->bShowNativeMapWindow);
	TestFalse(TEXT("Closing finances window keeps finances window closed"), PC->bShowFinancesWindow);

	// Opening finances closes map.
	PC->SetFinancesWindowVisible(true);
	TestTrue(TEXT("Opening finances window shows finances window"), PC->bShowFinancesWindow);
	TestFalse(TEXT("Opening finances window closes native map window"), PC->bShowNativeMapWindow);

	// Repeat open on finances window keeps finances open and map closed.
	PC->SetFinancesWindowVisible(true);
	TestTrue(TEXT("Repeatedly opening finances window keeps finances window open"), PC->bShowFinancesWindow);
	TestFalse(TEXT("Repeatedly opening finances window keeps native map window closed"), PC->bShowNativeMapWindow);

	// Closing map while finances is open leaves finances open.
	PC->SetNativeMapWindowVisible(false);
	TestTrue(TEXT("Closing native map window while finances is open leaves finances window open"), PC->bShowFinancesWindow);
	TestFalse(TEXT("Closing native map window keeps map window closed"), PC->bShowNativeMapWindow);

	// Closing finances leaves both closed.
	PC->SetFinancesWindowVisible(false);
	TestFalse(TEXT("Closing finances window hides finances window"), PC->bShowFinancesWindow);
	TestFalse(TEXT("Native map window remains closed after closing finances window"), PC->bShowNativeMapWindow);

	// Order 2: Finances -> Map.
	PC->SetFinancesWindowVisible(true);
	TestTrue(TEXT("Opening finances window first shows finances window"), PC->bShowFinancesWindow);
	TestFalse(TEXT("Opening finances window first keeps native map window closed"), PC->bShowNativeMapWindow);

	// Repeat open on finances window in Order 2.
	PC->SetFinancesWindowVisible(true);
	TestTrue(TEXT("Repeatedly opening finances window in reverse order keeps finances open"), PC->bShowFinancesWindow);
	TestFalse(TEXT("Repeatedly opening finances window in reverse order keeps map closed"), PC->bShowNativeMapWindow);

	// Closing map while finances is open leaves finances open.
	PC->SetNativeMapWindowVisible(false);
	TestTrue(TEXT("Closing map while finances is open preserves finances window"), PC->bShowFinancesWindow);
	TestFalse(TEXT("Map remains closed after closing map while finances is open"), PC->bShowNativeMapWindow);

	// Opening map closes finances.
	PC->SetNativeMapWindowVisible(true);
	TestTrue(TEXT("Opening native map window after finances shows map window"), PC->bShowNativeMapWindow);
	TestFalse(TEXT("Opening native map window after finances closes finances window"), PC->bShowFinancesWindow);

	// Repeat open on map window in Order 2.
	PC->SetNativeMapWindowVisible(true);
	TestTrue(TEXT("Repeatedly opening map window in reverse order keeps map open"), PC->bShowNativeMapWindow);
	TestFalse(TEXT("Repeatedly opening map window in reverse order keeps finances closed"), PC->bShowFinancesWindow);

	// Closing finances while map is open leaves map open.
	PC->SetFinancesWindowVisible(false);
	TestTrue(TEXT("Closing finances while map is open preserves map window"), PC->bShowNativeMapWindow);
	TestFalse(TEXT("Finances remains closed after closing finances while map is open"), PC->bShowFinancesWindow);

	// Closing map leaves both closed; redundant closes keep both closed.
	PC->SetNativeMapWindowVisible(false);
	TestFalse(TEXT("Closing native map window hides map window"), PC->bShowNativeMapWindow);
	TestFalse(TEXT("Finances window remains closed after closing map window"), PC->bShowFinancesWindow);

	PC->SetNativeMapWindowVisible(false);
	PC->SetFinancesWindowVisible(false);
	TestFalse(TEXT("Redundant map close keeps map window closed"), PC->bShowNativeMapWindow);
	TestFalse(TEXT("Redundant finances close keeps finances window closed"), PC->bShowFinancesWindow);

	TestWorld->DestroyWorld(false);
	return true;
}

#endif
