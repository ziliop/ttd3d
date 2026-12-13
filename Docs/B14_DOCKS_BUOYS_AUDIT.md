# Docks, Buoys & Ship Depots Audit (#158 / B14)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Smoke Coverage

- `RequestKind::BuildDock` (`third_party/openttd/src/ttd3d_bridge.cpp:2428, 6755`), `RequestKind::BuildShipDepot` (`ttd3d_bridge.cpp:2438, 6755`), `RequestKind::BuyShip` (`ttd3d_bridge.cpp:6755`).
- `tools/ttd3d_bridge_smoke.py --mode singleplayer` verified `BuildDock` (`quote=277`), `BuildShipDepot` (`quote=525`), `BuyShip`, ship orders/refit/sale, and `--station-waypoint-labels-only` verified neutral buoy readback/rename.

## Discovered Gaps

- `BuildBuoy` (`waypoint_cmd.h:30`) has no Unreal/bridge placement entry point yet in `abd6df6`.
- Live Win64 coastline constraints, depot orientations, dock joins, and ship routing after reload remain to be verified.
