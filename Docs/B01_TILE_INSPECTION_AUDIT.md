# B01 tile inspection audit

Base: `abd6df6`. Issue #145. Status: audit only; no implementation changes.

## Data path

Tile inspection does not have a dedicated query request. The inspect tool reads the current region snapshot.

- Protocol `TileRecord` carries slope, owner, and four corner heights: `src/ttd3d_bridge_protocol.h:383-392`.
- Reserved byte packs water/house/tunnelbridge kind data: `src/ttd3d_bridge_protocol.h:400`.
- Catenary and infrastructure bits are on the same record: `src/ttd3d_bridge_protocol.h:409-412`.
- Native fill writes slope from `GetTileSlope` and corner heights from `TileHeight`: `third_party/openttd/src/ttd3d_bridge.cpp:5491-5499`.
- Owner is published for non-house/industry tiles: `third_party/openttd/src/ttd3d_bridge.cpp:5500-5502`.
- Unreal consumes the snapshot tiles in `TtdGameWorldActor.cpp` (region tile span around line 3081; height bounds around 3225-3228).
- Inspect tool mode is `ETtdToolMode::Inspect` in `TtdPlayerController.cpp:1178` and `TtdPlayerController.cpp:3057`.
- HUD uses owner and slope for the minimap colour: `TtdHudWidget.cpp:214-219`.

## What is present

- Corner heights (north/east/south/west).
- Slope byte.
- Owner byte.
- Tile type, rail/road bits, station type, catenary bits.
- Water/lock/house packing in the reserved byte.

## Gaps

- No dedicated build-date or cost field on `TileRecord`. Costs come from quote requests, not from inspection.
- Foundation type is not a separate published field.
- Picking under raised structures is not proven; the snapshot is a flat tile grid.
- Region seams: inspection only sees the currently loaded region snapshot.
- Zoom levels: the HUD minimap uses the snapshot; a live zoomed tile inspector is not proven.
- House and industry tiles publish `INVALID_OWNER` rather than the tile owner.

## Win64 manual verification

1. Open a native view and select the Query/Inspect tool.
2. Hover tiles with different slopes and confirm corner heights match OpenTTD.
3. Check owner on rail, road, and station tiles; confirm house/industry show as neutral.
4. Pan across a region boundary and confirm the inspected tile updates after the new snapshot.
5. Zoom in and out and confirm the inspected tile still matches the cursor.
6. Try picking a tile under a raised bridge or station and record whether the ground or the structure is reported.
