# Autorail, Track Variants & Conversions Audit (#149 / B05)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `ATtdGameWorldActor::RequestNativeRail` (`ue_project/Source/Ttd3dGame/Private/TtdGameWorldActor.cpp:3263`), `RequestNativeRailLine` (`TtdGameWorldActor.cpp:4628`), `RequestNativeRailConversion` (`TtdGameWorldActor.cpp:4903`).
- `ATtdPlayerController::HandleLeftPressed` (`TtdPlayerController.cpp:3033`), `HandleLeftReleased` (`TtdPlayerController.cpp:3305`).
- `ProcessConvertRailAreaCommand` (`third_party/openttd/src/ttd3d_bridge.cpp:1692, 6674, 6678`).
- `tools/ttd3d_bridge_smoke.py --catenary-only` and `tools/test_playable_rail_loop.py` verified rail line placement, electric rail catenary, unavailable rail type rejection, and removal.

## Remaining Gaps

- Live Win64 autorail all-direction/curve/junction placement, connected rail conversion across depots/stations, and unavailable-vehicle checks.
