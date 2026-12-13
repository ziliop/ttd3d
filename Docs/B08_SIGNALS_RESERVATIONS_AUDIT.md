# Signal Placement, Conversion & Reservations Audit (#152 / B08)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `ProcessSignalCommand` (`third_party/openttd/src/ttd3d_bridge.cpp:1370, 6654, 6656`) and `ProcessSignalTrackCommand` (`ttd3d_bridge.cpp:1427, 6658, 6660`).
- `ATtdGameWorldActor::RequestNativeSignal` (`TtdGameWorldActor.cpp:4643`), `RequestNativeSignalLine` (`TtdGameWorldActor.cpp:4666`), `ATtdPlayerController::HandleLeftReleased` (`TtdPlayerController.cpp:3231, 3256`).
- `tools/ttd3d_bridge_smoke.py --mode singleplayer` verified live OpenTTD path reservations reaching the native tile snapshot (`TrackBits mask=0x01`) and `tools/test_playable_rail_loop.py` verified signal placement.

## Remaining Gaps

- Live Win64 verification of block/path/one-way/presignal variants, drag spacing/density, opposing trains through junctions, and clearing blocked routes.
