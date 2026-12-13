# Train Consist Editing & Articulation Audit (#162 / C03)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `ATtdGameWorldActor::RequestNativeMoveTrainPart` (`TtdGameWorldActor.cpp:3739`), `RequestNativeDetachTrainPart` (`TtdGameWorldActor.cpp:3753`), `RequestNativeSellTrainPart` (`TtdGameWorldActor.cpp:3767`).
- `ProcessMoveRailVehicleCommand` (`third_party/openttd/src/ttd3d_bridge.cpp:2150, 6696`).
- `VehicleRecord::consist_head_id` and `VehicleRecord::next_vehicle_id` (`src/ttd3d_bridge_protocol.h`).

## Remaining Gaps

- Live Win64 consist drag/reorder, articulated wagon attachment/detachment, whole-chain selling, and visual consist spacing verification.
