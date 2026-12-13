# Vehicle Controls, Details & Breakdown Feedback Audit (#163 / C04)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `ATtdPlayerController::OpenNativeVehicleDetails` (`TtdPlayerController.cpp:1102`), `ATtdGameWorldActor::RequestNativeVehicleStartStop` (`TtdGameWorldActor.cpp:3969`), `RequestNativeTrainReverse` (`TtdGameWorldActor.cpp:3997`), `RequestNativeRenameVehicle` (`TtdGameWorldActor.cpp:4025`), `RequestNativeVehicleServiceChange` (`TtdGameWorldActor.cpp:4312`).
- `tools/ttd3d_bridge_smoke.py --vehicle-service-only calendar` and `--mode singleplayer` verified start/stop, rename/reset, and service policy controls.

## Remaining Gaps

- Live Win64 `ForceTrainProceed`, `TurnRoadVehicle`, `SetVehicleVisibility`, breakdown alerts, and detail window readback across all 4 modes.
