# Remote & Background Updates Audit (#143 / A09)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Mechanisms

1. **Cross-region construction refresh & eviction**:
   - Candidate `#133` (`abd6df6`) and `#132` (`e2cc8bf`) established dirty-region refresh after construction, camera-refill pacing, and cache eviction/delayed submission tests (`tests/test_native_region_cache_walk.cpp`, `tests/test_native_region_pacing.cpp`).
2. **Generation & revision tracking**:
   - `ttd3d_bridge.cpp:7784-7787` (`NotifyMapReplaced`) guards `map_generation` rollover (`0 -> 1`).
   - `ttd3d_bridge.cpp:3163-3178` tracks `map_sign_revision` + `ordered_map_generation`.
   - `ttd3d_bridge.cpp:3347-3353` invalidates waypoint detail tracking on `map_generation` or `waypoint_id` change.

## Remaining Live Win64 Verification

- Keep the camera stationary in a multiplayer session while a remote player edits a cached neighbor region, and in single-player while town growth changes a cached tile; verify region, entity, economy, and overview reconciliation with bounded traffic, paging, removals, and generation rollover without flicker.
