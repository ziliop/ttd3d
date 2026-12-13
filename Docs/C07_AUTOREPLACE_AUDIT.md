# C07 automatic replacement and renewal audit

Base: `abd6df6`. Issue #166. Status: audit only; no implementation changes.

## Proven paths

- `SetAutoreplace`: `RequestKind::SetAutoreplace` at `src/ttd3d_bridge_protocol.h:262`.
  Client `FTtdOpenTTDClient::RequestSetAutoReplace` at `TtdOpenTTDClient.cpp:1843`.
  Actor `ATtdGameWorldActor::RequestNativeSetAutoReplace` at `TtdGameWorldActor.cpp:4112`.
  HUD autoreplace buttons call it at `TtdHudWidget.cpp:2575` and `TtdHudWidget.cpp:2582`.

- `AutoreplaceVehicle` / `ReplaceVehicle`: `RequestKind::ReplaceVehicle` at `src/ttd3d_bridge_protocol.h:294`.
  Client `FTtdOpenTTDClient::RequestReplaceVehicle` at `TtdOpenTTDClient.cpp:1145`.
  Actor `ATtdGameWorldActor::RequestNativeReplaceVehicle` at `TtdGameWorldActor.cpp:4077`.
  HUD replace button at `TtdHudWidget.cpp:4868`.

- `DepotMassAutoreplace` / `ReplaceDepotVehicles`: `RequestKind::ReplaceDepotVehicles` at `src/ttd3d_bridge_protocol.h:297`.
  Client `FTtdOpenTTDClient::RequestReplaceDepotVehicles` at `TtdOpenTTDClient.cpp:1152`.
  Actor `ATtdGameWorldActor::RequestNativeReplaceDepotVehicles` at `TtdGameWorldActor.cpp:4096`.
  HUD depot-mass path at `TtdHudWidget.cpp:4867`.

- `ListAutoReplaceCandidates`: `RequestKind::ListAutoReplaceCandidates` at `src/ttd3d_bridge_protocol.h:107` area (enum value 107).
  Client `FTtdOpenTTDClient::RequestAutoReplaceCandidates` exists; actor `RequestNativeAutoReplaceCandidates` at `TtdGameWorldActor.cpp:4118`.

## Gaps

- Quote-only (Shift) replace is wired but not live-verified.
- When-old flag on `SetAutoreplace` is not separately audited.
- Candidate list truncation and empty-list UX are not proven.
- Group-scoped versus vehicle-scoped replace is not fully distinguished in the HUD.
- No live confirmation that a replacement changes the vehicle and the cash correctly.

## Win64 manual verification

1. Open a group and set an autoreplace rule; confirm OpenTTD shows the same rule.
2. Clear the rule and confirm it is removed.
3. Replace one vehicle and confirm the new engine and the cash change.
4. Replace all vehicles in a depot and confirm each is replaced.
5. Shift-quote a replace and confirm no construction occurs.
6. Check the candidate list for a group with no valid replacements.
