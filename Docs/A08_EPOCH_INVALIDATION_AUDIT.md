# Stale Entity & Window State Invalidation Audit (#142 / A08)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Invariants

1. **Server epoch (`server_epoch`)**:
   - `EnsureMapping()` (`third_party/openttd/src/ttd3d_bridge.cpp:1242-1249`) increments `server_epoch` (skipping `0`) on helper startup and publishes `magic = Ttd3dBridge::MAGIC` after a release fence.
   - `FTtdOpenTTDClient` (`ue_project/Source/Ttd3dGame/Private/TtdOpenTTDClient.cpp:147-148, 188, 198, 210`) pins `ConnectedServerEpoch` and rejects responses or presence checks if `server_epoch` mismatches or is `0`.
2. **Map generation (`map_generation`)**:
   - `NotifyMapReplaced()` (`ttd3d_bridge.cpp:7784-7787`) increments `map_generation` (wrapping `0 -> 1`) on world load/new-game/replacement.
   - Bridge handlers check `request_expected_map_generation == map_generation` (and non-zero) before resolving map-scoped queries/actions:
     - Picker / construction: `ttd3d_bridge.cpp:1556-1557, 1867-1868, 2738-2739`
     - Map signs: `IsMapSignMapCurrent()` (`ttd3d_bridge.cpp:3148-3152`)
     - Stations & waypoints: `ttd3d_bridge.cpp:3299-3300, 3347-3353, 3378-3380`
     - Vehicle service pending context: `ttd3d_bridge.cpp:3501, 6137, 6334-6335` (`MatchesContext(sequence, server_epoch, map_generation)`).

## Remaining Live Win64 Verification

- Exercise same-size quickload, named load, new world, return to title, and server replacement on the fixed Windows package; verify all selection IDs, signs, vehicle/station/industry lists, cargo, money, overlays, and in-flight replies invalidate cleanly with zero cross-world ID reuse.
