# Tunnels & Portal Interactions Audit (#154 / B10)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Smoke Coverage

- `RequestKind::BuildTunnel` (`third_party/openttd/src/ttd3d_bridge.cpp:6681`).
- `tools/ttd3d_bridge_smoke.py --mode singleplayer` verified rail tunnel (`QueryCost quote=3329`, built from `(92,8)`, 4 portal tiles, removed) and road tunnel (`QueryCost quote=3349`, built from `(92,8)`, 4 portal tiles, removed).

## Remaining Gaps

- Live Win64 exit prediction & quote vs. actual endpoints across slopes, intersecting routes, wrong terrain, region boundaries, portal selection, and vehicle traversal.
