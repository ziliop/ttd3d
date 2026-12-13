# Station Details, Coverage & Rating Feedback Audit (#170 / C11)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `StationCargoRecord` (`src/ttd3d_bridge_protocol.h`, `sizeof(StationCargoRecord) == 12`) and `NativeEntityRecord` (`cargo_acceptance_mask`, `cargo_rating_mask`).
- `tools/ttd3d_bridge_smoke.py --town-industry-only` and `--station-waypoint-labels-only` verified owned station catchment classification (`total=75, served=6, unserved=69`) and station labels.

## Discovered Gaps

- `RenameStation`, `MoveStationName`, and `RenameDepot` (`station_cmd.h:47-48`, `depot_cmd.h:22`) do not yet have dedicated Unreal/bridge entry points in `abd6df6` (unlike `RenameWaypoint` which is implemented).
- Live Win64 station details window, waiting cargo list, rating updates, and catchment overlay toggle remain to be verified.
