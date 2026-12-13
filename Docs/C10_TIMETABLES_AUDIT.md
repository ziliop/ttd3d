# C10 timetables and lateness audit

Base: `abd6df6`. Issue #169. Status: audit only; no implementation changes.

## Proven paths

- `ChangeTimetable`: `RequestKind::ChangeVehicleTimetable` at `src/ttd3d_bridge_protocol.h:237`.
  Client `FTtdOpenTTDClient::RequestChangeVehicleTimetable` at `TtdOpenTTDClient.cpp:1929`.
  Actor `ATtdGameWorldActor::RequestNativeChangeVehicleTimetable` at `TtdGameWorldActor.cpp:4590`.
  HUD timetable edit at `TtdHudWidget.cpp:6619` and `TtdHudWidget.cpp:6638`.

- `ChangeTimetableBulk`: `RequestKind::BulkChangeVehicleTimetable` at `src/ttd3d_bridge_protocol.h:274`.
  Client `FTtdOpenTTDClient::RequestBulkChangeVehicleTimetable` at `TtdOpenTTDClient.cpp:1937`.
  Actor `ATtdGameWorldActor::RequestNativeBulkChangeVehicleTimetable` at `TtdGameWorldActor.cpp:4596`.
  HUD bulk edit at `TtdHudWidget.cpp:7113` and `TtdHudWidget.cpp:7136`.

- `SetVehicleOnTime`: `RequestKind::SetVehicleOnTime` at `src/ttd3d_bridge_protocol.h:276`.
  Client `FTtdOpenTTDClient::RequestSetVehicleOnTime` at `TtdOpenTTDClient.cpp:1953`.
  Actor `ATtdGameWorldActor::RequestNativeSetVehicleOnTime` at `TtdGameWorldActor.cpp:4608`.
  HUD on-time button at `TtdHudWidget.cpp:7203`.

- `AutofillTimetable`: `RequestKind::SetVehicleTimetableAutofill` at `src/ttd3d_bridge_protocol.h:275`.
  Client `FTtdOpenTTDClient::RequestSetVehicleTimetableAutofill` at `TtdOpenTTDClient.cpp:1945`.
  Actor `ATtdGameWorldActor::RequestNativeSetVehicleTimetableAutofill` at `TtdGameWorldActor.cpp:4602`.
  HUD autofill toggle at `TtdHudWidget.cpp:7168`.

- `SetTimetableStart`: `RequestKind::SetTimetableStart` at `src/ttd3d_bridge_protocol.h:277`.
  Client `FTtdOpenTTDClient::RequestSetTimetableStart` at `TtdOpenTTDClient.cpp:1960`.
  Actor `ATtdGameWorldActor::RequestNativeSetTimetableStart` at `TtdGameWorldActor.cpp:4615`.
  HUD start-date control at `TtdHudWidget.cpp:7233`.

- `native_timetable_mode` is published on the snapshot: `TtdOpenTTDClient.cpp:2504` (`Snapshot.TimetableMode = SharedState->native_timetable_mode`).

## Gaps

- Calendar versus wallclock timetable mode is published but not proven to switch the HUD labels.
- Shared-orders / shared-vehicles flags are accepted but not live-verified.
- Lateness display and "on time" feedback after a change are not proven.
- Bulk change of travel versus wait time is not separately audited beyond the flag argument.

## Win64 manual verification

1. Open a vehicle timetable and change a wait and a travel time; confirm OpenTTD matches.
2. Bulk-change wait and travel for the shared orders; confirm all orders update.
3. Toggle autofill and confirm the timetable fills after a trip.
4. Set a start date and confirm it appears in OpenTTD.
5. Mark a late vehicle on time and confirm the lateness clears.
6. Switch between calendar and wallclock mode and confirm the HUD labels follow `native_timetable_mode`.
