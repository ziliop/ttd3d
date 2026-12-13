# Station Layouts, Platform Removal & Joining Audit (#150 / B06)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `ProcessRailStationCommand` (`third_party/openttd/src/ttd3d_bridge.cpp:1538, 6662, 6664`) supports both `BuildRailStation` and `RemoveFromRailStation` (when `remove == true`), with `TryDecodeRailStationBridgeGeometry` (`ttd3d_bridge.cpp:1503`) and `map_generation` fencing (`RAIL_STATION_MAP_CHANGED`).
- `ATtdGameWorldActor::RequestNativeRailStation` (`TtdGameWorldActor.cpp:4791`), `RequestNativeRailStationJoinCandidates` (`TtdGameWorldActor.cpp:4823`), `ATtdPlayerController::ShowNativeRailStationJoinPicker` (`TtdPlayerController.cpp:648`).
- `tools/ttd3d_bridge_smoke.py --mode singleplayer` and `tools/test_playable_rail_loop.py` verified station build, join picker candidates, quote, and map-generation fencing.

## Remaining Gaps

- Live Win64 Ctrl+distant join with dense candidates, keyboard picker navigation, stale picker rejection, and partial platform removal (`RemoveFromRailStation`) in Unreal UI.
