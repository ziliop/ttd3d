# Groups, Hierarchy & Livery Audit (#165 / C06)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `ATtdGameWorldActor::RequestNativeCreateVehicleGroup` (`TtdGameWorldActor.cpp:4039`), `RequestNativeRenameVehicleGroup` (`TtdGameWorldActor.cpp:4045`), `RequestNativeDeleteVehicleGroup` (`TtdGameWorldActor.cpp:4065`), `RequestNativeAssignVehicleGroup` (`TtdGameWorldActor.cpp:4071`), `RequestNativeSetVehicleGroupFlag` (`TtdGameWorldActor.cpp:4524`), `RequestNativeSetVehicleGroupParent` (`TtdGameWorldActor.cpp:4530`).
- `ProcessVehicleGroupCommand` (`third_party/openttd/src/ttd3d_bridge.cpp:4309, 6716`).
- `tools/ttd3d_bridge_smoke.py --mode singleplayer` verified group hierarchy/flags and group/all/default autoreplace assignment lifecycle.

## Remaining Gaps

- Live Win64 group tree UI, `AddSharedVehiclesToGroup`, `RemoveAllVehiclesGroup`, and `SetGroupLivery` visual verification.
