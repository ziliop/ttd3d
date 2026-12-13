# Depot & Hangar Fleet Operations Audit (#161 / C02)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `ATtdGameWorldActor::RequestNativeCloneVehicle` (`TtdGameWorldActor.cpp:3983`), `RequestNativeSellTrainPart` (`TtdGameWorldActor.cpp:3767`), `RequestNativeSellRoadVehicle` (`TtdGameWorldActor.cpp:3885`), `RequestNativeSellShip` (`TtdGameWorldActor.cpp:3899`), `RequestNativeSellAircraft` (`TtdGameWorldActor.cpp:3879`), `RequestNativeSendTrainToDepot` (`TtdGameWorldActor.cpp:4011`), `RequestNativeVehicleStartStop` (`TtdGameWorldActor.cpp:3969`).
- `ProcessCloneVehicleCommand` (`third_party/openttd/src/ttd3d_bridge.cpp:2213`), `ProcessSellTrainVehicleCommand` (`ttd3d_bridge.cpp:2185`).
- `tools/ttd3d_bridge_smoke.py --mode singleplayer` verified ship & aircraft depot/hangar purchase, start/stop, and sale; `test_playable_rail_loop.py` & `test_multimodal_transport_loop.py` verified train & road vehicle depot operations.

## Remaining Gaps

- Live Win64 depot/hangar window mass start/stop (`MassStartStop`), mass sell (`DepotMassSell`), and nested follow-up checks before closing `#161`.
