# B09 bridge selection and underpass audit

Base: `abd6df6`. Issue #153. Status: audit only; no implementation changes.

## Data path

- Bridge candidate query kind: `RequestKind::QueryBridgeCandidates` at `src/ttd3d_bridge_protocol.h:328`.
- Build kind: `RequestKind::BuildBridge` at `src/ttd3d_bridge_protocol.h:244`.
- Candidate record and status: `src/ttd3d_bridge_protocol.h:181` (`BridgeCandidatesReady`), `src/ttd3d_bridge_protocol.h:1211` (`BridgeCandidateRecord`).
- Catenary bits for rail/road/tram and low-bridge constraints: `src/ttd3d_bridge_protocol.h:409-412`.
- Chooser UI is the native bridge picker in `TtdPlayerController.cpp` (sort mode and quote-only handling around lines 921-968, `SubmitNativeBridgeChoice` at line 1009).
- Build submission goes through `ATtdGameWorldActor` bridge request path (see `RequestNativeBridge` usage in the actor).
- Road/tram approach auto-connect is part of the bridge build request; the inventory marks `BuildBridge` as having a direct bridge reference.
- Electrified underpass catenary is published on the tile record (`rail_catenary_track_bits`, `road_catenary_bits`, `tram_catenary_bits`, `catenary_flags`).

## What is present

- Candidate query and chooser UI (related to #94/#103).
- Selected bridge build request.
- Quote-only (Shift) path in the chooser.
- Catenary bits on tiles for rail, road, and tram.

## Gaps

- Live confirmation that the chooser selection is the type actually built is not proven in this audit.
- Road/tram approach auto-connect behaviour under a bridge is not separately traced beyond the build request.
- Electrified underpass catenary visibility (wires under a low bridge) is published as bits but not proven to render correctly.
- No dedicated underpass visibility request; it rides on the region snapshot.

## Win64 manual verification

1. Open the bridge chooser and confirm candidates match OpenTTD for a rail and a road span.
2. Select a type and build; confirm the built type matches the selection.
3. Shift-quote a bridge and confirm no construction occurs.
4. Build a road and a tram approach and confirm they connect to the bridge.
5. Build an electrified rail under a low bridge and confirm catenary visibility matches OpenTTD.
6. Pan so the bridge crosses a region boundary and confirm candidates and catenary still match.
