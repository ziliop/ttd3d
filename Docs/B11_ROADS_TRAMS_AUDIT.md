# Roads, Trams, Crossings & Upgrades Audit (#155 / B11)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Smoke Coverage

- `RequestKind::BuildSingleRoad` (`ProcessSingleRoadCommand`, `third_party/openttd/src/ttd3d_bridge.cpp:1599, 6645`), `RequestKind::RemoveSingleRoad` (`ttd3d_bridge.cpp:6647`), `RequestKind::BuildRoadDepot` (`ProcessBuildRoadDepotCommand`, `ttd3d_bridge.cpp:2241, 6749`), `RequestKind::ConvertRoadArea` (`ttd3d_bridge.cpp:6675`).
- `tools/ttd3d_bridge_smoke.py --catenary-only` & `--bridge-road-autoconnect-only` verified road/tram types, tram catenary, and bridge road/tram approach auto-connect.
- `tools/test_multimodal_transport_loop.py` verified `BuildSingleRoad` line, `BuildRoadDepot`, `BuyRoadVehicle`, and `QuickSave`/`QuickLoad`.

## Discovered Gaps

- `BuildRoadLong` and `RemoveRoadLong` are routed indirectly via `BuildSingleRoad`/`RemoveSingleRoad` line mode rather than dedicated native long-road commands.
- Live Win64 one-way controls, shared road+tram bits, rail/road level crossings, and town-owned road removals remain to be verified.
