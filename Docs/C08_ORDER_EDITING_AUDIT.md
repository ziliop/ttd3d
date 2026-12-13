# Order Editing & Stop Policies Audit (#167 / C08)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `ATtdGameWorldActor::RequestNativeStationOrder` (`TtdGameWorldActor.cpp:3927`), `RequestNativeNearestDepotOrder` (`TtdGameWorldActor.cpp:3955`), `RequestNativeVehicleClearOrders` (`TtdGameWorldActor.cpp:4536`), `RequestNativeMoveVehicleOrder` (`TtdGameWorldActor.cpp:4550`), `RequestNativeDeleteVehicleOrder` (`TtdGameWorldActor.cpp:4564`), `RequestNativeSkipToVehicleOrder` (`TtdGameWorldActor.cpp:4578`), `RequestNativeModifyVehicleOrder` (`TtdGameWorldActor.cpp:4584`).
- `tools/ttd3d_bridge_smoke.py --mode singleplayer`, `tools/test_playable_rail_loop.py`, and `tools/test_multimodal_transport_loop.py` verified station orders, skip-to-order, move/delete/clear, and load/unload flags.

## Remaining Gaps

- Live Win64 order editor UI for stop locations (`FarEnd`/`Middle`/`NearEnd`), full-load/unload/transfer policies, and waypoint/depot orders across all 4 modes.
