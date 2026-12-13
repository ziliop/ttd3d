# Conditional, Shared & Copied Orders Audit (#168 / C09)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `ATtdGameWorldActor::RequestNativeConditionalOrder` (`TtdGameWorldActor.cpp:3941`), `RequestNativeCloneVehicle` (`TtdGameWorldActor.cpp:3983`, `bShareOrders`).
- `VehicleOrderRecord` (`src/ttd3d_bridge_protocol.h`, `sizeof(VehicleOrderRecord) == 32`).
- `tools/ttd3d_bridge_smoke.py --mode singleplayer` verified conditional order fields (`[(5, 1), (6, 5), (7, 37), (8, 1)]`) with native snapshot convergence.

## Discovered Gaps

- `CloneOrder` (`order_cmd.h:35`) and `ClearOrderBackup` (`order_cmd.h:36`) do not yet have dedicated Unreal/bridge entry points (`CloneVehicle` handles clone+share).
- Live Win64 conditional order editing, shared order list propagation, and unsharing UX remain to be verified.
