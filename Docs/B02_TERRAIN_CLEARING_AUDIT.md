# Clearing, Terrain Shaping & Land Purchase Audit (#146 / B02)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `RequestKind::ClearArea` (`third_party/openttd/src/ttd3d_bridge.cpp:7520`), `RequestKind::BuyLandArea` (`ttd3d_bridge.cpp:7547`), `RequestKind::LevelLand` (`ttd3d_bridge.cpp:7726`), `RequestKind::TerraformLand` (`ttd3d_bridge.cpp:7753`).
- `ATtdGameWorldActor::RequestNativeTerraform` (`ue_project/Source/Ttd3dGame/Private/TtdGameWorldActor.cpp:4953`), called from `ATtdPlayerController::HandleLeftPressed` (`TtdPlayerController.cpp:2889`).
- Native bridge smoke (`tools/ttd3d_bridge_smoke.py --mode singleplayer`): verified `LevelLand`, corner raise/lower round trip, `BuyLandArea` quote & purchase, and `ClearArea` demolition across tree, rail, and road tiles.

## Remaining Gaps

- Drag raise/lower/level/clear/buy over mixed slopes, water, and occupied ground in live Win64 Unreal UX, partial-failure feedback, and undo-by-cancel before execution.
