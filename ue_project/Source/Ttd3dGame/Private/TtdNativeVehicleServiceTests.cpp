#include "TtdNativeVehicleServiceState.h"
#include "TtdOpenTTDClient.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtd3dNativeVehicleServiceControlsTest,
	"Ttd3d.OpenTTD.NativeVehicleServiceControls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtd3dNativeVehicleServiceControlsTest::RunTest(const FString& Parameters)
{
	using namespace Ttd3dBridge;
	using namespace TtdNativeVehicleService;
	VehicleServiceRecord R{};
	R.valid = 1;
	R.vehicle_id = 70001;
	R.flags = VEHICLE_SERVICE_PRIMARY;
	R.interval = 150;
	R.company_default = 150;
	R.min_interval = 30;
	R.max_interval = 800;
	R.step = 10;
	R.ctrl_step = 5;
	TtdNativeVehicleService::FChange Change;
	TestEqual(TEXT("Target comes from argument, never interval or station"),
		Ttd3dNativeCommandTargetEntityId(RequestKind::ChangeServiceInterval, 150, 23, R.vehicle_id), 70001u);
	TestEqual(TEXT("Native rejection preserves command detail"),
		RejectionText(TEXT("Rejected"), TEXT("Paused")), FString(TEXT("Rejected: Paused")));
	TestEqual(TEXT("Secondary rejection alone remains visible"),
		RejectionText(FString(), TEXT("Native reason")), FString(TEXT("Native reason")));
	TestFalse(TEXT("Empty rejection has fallback"), RejectionText({}, {}).IsEmpty());
	TestFalse(TEXT("Read-only vehicles cannot change modes"), MakeChange(R, EAction::Percent, false, Change));
	TestFalse(TEXT("Read-only vehicles cannot adjust"), MakeChange(R, EAction::Increase, false, Change));

	R.flags |= VEHICLE_SERVICE_CAN_SELECT_MODE | VEHICLE_SERVICE_CAN_ADJUST_INTERVAL;
	TestTrue(TEXT("Send retained interval to native target-unit clamp"),
		MakeChange(R, EAction::Percent, false, Change) && Change.bCustom && Change.bPercent && Change.Interval == 150);
	TestTrue(TEXT("First click from default becomes custom"),
		MakeChange(R, EAction::Increase, false, Change) && Change.bCustom && !Change.bPercent && Change.Interval == 160);
	TestTrue(TEXT("Ctrl step follows native metadata"),
		MakeChange(R, EAction::Decrease, true, Change) && Change.Interval == 145);
	R.interval = 31;
	TestTrue(TEXT("Clamp to minimum"), MakeChange(R, EAction::Decrease, false, Change) && Change.Interval == 30);
	R.interval = 30;
	TestFalse(TEXT("At minimum avoid sending no-op"), MakeChange(R, EAction::Decrease, false, Change));

	R.flags |= VEHICLE_SERVICE_CUSTOM | VEHICLE_SERVICE_WALLCLOCK | VEHICLE_SERVICE_COMPANY_DEFAULT_PERCENT;
	R.interval = 29;
	R.min_interval = 1;
	R.max_interval = 30;
	R.step = 5;
	R.ctrl_step = 1;
	TestEqual(TEXT("Custom time mode"), ModeIndex(R), uint8{1});
	TestTrue(TEXT("Minute upper clamp"), MakeChange(R, EAction::Increase, false, Change) && Change.Interval == 30);
	TestTrue(TEXT("Minute Ctrl step"), MakeChange(R, EAction::Decrease, true, Change) && Change.Interval == 28);
	TestTrue(TEXT("Default follows company units"),
		MakeChange(R, EAction::Default, false, Change) && !Change.bCustom && Change.bPercent);

	R.flags |= VEHICLE_SERVICE_PERCENT;
	R.interval = 85;
	R.max_interval = 90;
	R.min_interval = 5;
	R.step = 10;
	R.ctrl_step = 5;
	TestEqual(TEXT("Percent overrides wall-clock"), ModeIndex(R), uint8{2});
	TestTrue(TEXT("Percent increment"), MakeChange(R, EAction::Increase, false, Change) && Change.bPercent && Change.Interval == 90);
	TestTrue(TEXT("Switch to minutes passes previous percent for native clamping"),
		MakeChange(R, EAction::Time, false, Change) && !Change.bPercent && Change.Interval == 85);

	R.flags = VEHICLE_SERVICE_PRIMARY | VEHICLE_SERVICE_CAN_SELECT_MODE | VEHICLE_SERVICE_PERCENT;
	R.company_default = 0;
	R.interval = 0;
	TestEqual(TEXT("Company percent still displays Default"), ModeIndex(R), uint8{0});
	TestFalse(TEXT("Disabled default blocks adjustment"), MakeChange(R, EAction::Increase, false, Change));
	TestTrue(TEXT("Disabled default still allows custom mode"),
		MakeChange(R, EAction::Time, false, Change) && Change.bCustom && !Change.bPercent && Change.Interval == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtd3dNativeVehicleServiceStateTest,
	"Ttd3d.OpenTTD.NativeVehicleServiceState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtd3dNativeVehicleServiceStateTest::RunTest(const FString& Parameters)
{
	using namespace TtdNativeVehicleService;
	const FTarget A{70001, 2, 3, 4};
	const FTarget B{70002, 2, 3, 4};
	FState State;
	Ttd3dBridge::VehicleServiceRecord Reply{};
	Reply.valid = 1;
	Reply.vehicle_id = A.VehicleId;
	Reply.flags = Ttd3dBridge::VEHICLE_SERVICE_PRIMARY;
	State.Select(A);
	const auto Original = State.Selected;
	State.QuerySequence = 11;
	State.Select(B);
	State.QuerySequence = 12;
	TestFalse(TEXT("A cannot overwrite B"), State.Accept(A, 11, Reply, 1.0));
	TestTrue(TEXT("B still pending"), State.QuerySequence == 12 && !State.Record.valid);
	State.Select({});
	TestFalse(TEXT("Closing discards late reply"), State.Accept(B, 12, Reply, 1.0));
	State.Select(A);
	TestTrue(TEXT("A reopened invalidates previous menu and queued actions"), State.Selected != Original);
	State.QuerySequence = 13;
	TestFalse(TEXT("Old sequence"), State.Accept(A, 11, Reply, 2.0));
	TestFalse(TEXT("Old map"), State.Accept({70001, 1, 3, 4}, 13, Reply, 2.0));
	TestFalse(TEXT("Old epoch"), State.Accept({70001, 2, 1, 4}, 13, Reply, 2.0));
	TestFalse(TEXT("Other company"), State.Accept({70001, 2, 3, 1}, 13, Reply, 2.0));
	TestTrue(TEXT("Current reply publishes"), State.Accept(A, 13, Reply, 2.0) && State.Record.valid && !State.Busy());
	State.ChangeSequence = 14;
	TestFalse(TEXT("Other vehicle completion"), State.CompleteChange(B, 14));
	TestFalse(TEXT("Other command completion"), State.CompleteChange(A, 15));
	TestTrue(TEXT("Matching edit requires readback"), State.CompleteChange(A, 14) &&
		!State.Record.valid && !State.Busy() && State.RefreshAt == 0.0);
	State.QuerySequence = 16;
	Reply.vehicle_id = B.VehicleId;
	TestTrue(TEXT("Mislabeled payload rejected"), State.Accept(A, 16, Reply, 2.0) && !State.Record.valid);
	State.QuerySequence = 17;
	Reply.vehicle_id = A.VehicleId;
	State.Accept(A, 17, Reply, 3.0);
	State.QuerySequence = 18;
	Reply.valid = 0;
	Reply.vehicle_id = UINT32_MAX;
	TestTrue(TEXT("Deletion clears previous record"), State.Accept(A, 18, Reply, 5.0) &&
		State.bMissing && !State.Record.valid && !State.Busy());
	State.Select(B);
	State.QuerySequence = 19;
	TestTrue(TEXT("Timeout permits retry without declaring deletion"),
		State.Accept(B, 19, {}, 6.0) && !State.bMissing && !State.Record.valid && State.RefreshAt > 6.0);
	State.bChangeQueued = true;
	State.Select({70001, 2, 4, 4});
	TestFalse(TEXT("Restart drops queued edit"), State.Busy());
	return true;
}
#endif
