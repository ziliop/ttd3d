# Trees & Object Placement Tools Audit (#147 / B03)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `RequestKind::PlantTreeArea` (`third_party/openttd/src/ttd3d_bridge.cpp:7586`); `tools/ttd3d_bridge_smoke.py --mode singleplayer` verified random tree planting (`quote=15, build=15`).
- `RequestKind::BuildEditorObject` (`ProcessBuildEditorObjectCommand`, `ttd3d_bridge.cpp:2072, 6690`) and `RequestKind::ListObjectSpecs` (`src/ttd3d_bridge_protocol.h:282`); `tools/ttd3d_bridge_smoke.py --file-catalogs-only --scenario-editor-only` verified object catalog (5 registered, 2 available), placement (Transmitter 1x1), and `ClearArea` demolition.

## Discovered Gaps

- `BuildObject` and `BuildObjectArea` (play-mode object placement) do not yet have dedicated play-mode Unreal/bridge entry points (`BuildEditorObject` is Scenario Editor scoped).
- Tree species selection, area drag, random planting, and object orientation in live Win64 Unreal UX remain to be verified.
