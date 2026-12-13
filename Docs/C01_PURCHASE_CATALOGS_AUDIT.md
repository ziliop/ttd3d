# Purchase Catalogs & Engine Availability Audit (#160 / C01)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `EngineRecord` (`src/ttd3d_bridge_protocol.h:1132+`, `sizeof(EngineRecord) == 176`).
- `ATtdGameWorldActor::RequestNativeBuyTrain` (`ue_project/Source/Ttd3dGame/Private/TtdGameWorldActor.cpp:3718`), `RequestNativeBuyRoadVehicle` (`TtdGameWorldActor.cpp:3795`), `RequestNativeBuyShip` (`TtdGameWorldActor.cpp:3837`), `RequestNativeBuyAircraft` (`TtdGameWorldActor.cpp:3873`).
- `tools/ttd3d_bridge_smoke.py --mode singleplayer`, `tools/test_playable_rail_loop.py`, and `tools/test_multimodal_transport_loop.py` verified rail/road/ship/air engine catalogs, availability filtering by year/company, and vehicle purchase.

## Remaining Gaps

- Live Win64 purchase UI sorting, filtering, engine preview offers (`WantEnginePreview`), running cost, and refit-on-purchase checks across all 4 modes.
