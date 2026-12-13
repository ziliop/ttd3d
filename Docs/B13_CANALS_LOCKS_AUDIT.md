# Canals, Locks, Aqueducts & Shore Transitions Audit (#157 / B13)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Smoke Coverage

- `RequestKind::BuildCanalLine` (`third_party/openttd/src/ttd3d_bridge.cpp:7627`) and `RequestKind::BuildLock` (`ttd3d_bridge.cpp:7670`).
- `tools/ttd3d_bridge_smoke.py --canal-only` and `--lock-only` verified diagonal canal (`quote=11295, build=11295, remove=11250`) and lock (`quote=13170, build=13170, removal=1500`, 3 part codes, shared orientation=1).

## Remaining Gaps

- Aqueduct bridge approaches in Unreal UI, ship navigation across locks/aqueducts, and removal with/without a ship present.
