# Airports, Hangars & Air Traffic Controls Audit (#159 / B15)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Smoke Coverage

- `RequestKind::BuildAirport` (`third_party/openttd/src/ttd3d_bridge.cpp:2473, 7044`) and `RequestKind::BuyAircraft` (`ttd3d_bridge.cpp:7044`).
- `tools/ttd3d_bridge_smoke.py --mode singleplayer` verified `BuildAirport` (`QueryCost quote=5580`), 9 airport types (1 available in 1950), `BuyAircraft`, orders, timetable, refit, and hangar sale.

## Remaining Gaps

- `OpenCloseAirport` closure/reopening, noise limits, town authority, rotation, holding/servicing, and removal while occupied in live Win64 Unreal UX.
