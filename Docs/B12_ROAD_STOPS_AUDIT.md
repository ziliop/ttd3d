# Road Stops, Drive-Through Stations & Waypoints Audit (#156 / B12)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Smoke Coverage

- `RequestKind::BuildRoadStop` (`ProcessBuildRoadStopCommand`, `third_party/openttd/src/ttd3d_bridge.cpp:2501, 6753`).
- `tools/ttd3d_bridge_smoke.py --mode singleplayer` verified `QueryCost quote=322`, owned bus stop catchment classification, and `tools/test_multimodal_transport_loop.py` verified `BuildRoadStop` + `InsertStationOrder`.

## Discovered Gaps

- `BuildRoadWaypoint`, `RemoveFromRoadWaypoint`, and dedicated `RemoveRoadStop` do not yet have Unreal/bridge entry points in `abd6df6`.
- Live Win64 drive-through stops, rotation, distant join, and partial removal remain to be verified.
