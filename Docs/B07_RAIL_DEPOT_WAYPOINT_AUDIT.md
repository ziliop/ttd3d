# Rail Depots & Waypoint Routes Audit (#151 / B07)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `ProcessBuildRailDepotCommand` (`third_party/openttd/src/ttd3d_bridge.cpp:1652, 6666`), `ProcessBuildRailWaypointCommand` (`ttd3d_bridge.cpp:2282, 6668, 6672`), `ProcessRemoveRailWaypointCommand` (`ttd3d_bridge.cpp:2332, 6670`).
- `ATtdGameWorldActor::RequestNativeRailDepot` (`TtdGameWorldActor.cpp:3354`), `RequestNativeRailWaypoint` (`TtdGameWorldActor.cpp:4836`), `RequestNativeRailWaypointPreview` (`TtdGameWorldActor.cpp:4859`), `RequestNativeWaypointDetail` (`TtdGameWorldActor.cpp:4175`), `RequestNativeWaypointRename` (`TtdGameWorldActor.cpp:4218`).
- `tools/ttd3d_bridge_smoke.py --station-waypoint-labels-only` and `tools/test_playable_rail_loop.py` verified rail depot build, waypoint detail/rename/UTF-8, ghost labels, and train orders.

## Discovered Gaps

- `MoveWaypointNAme` (`waypoint_cmd.h:32`) has no Unreal/bridge entry point yet.
- Live Win64 all-4 depot orientation checks, waypoint expansion/partial removal, and route persistence after reload remain to be verified.
