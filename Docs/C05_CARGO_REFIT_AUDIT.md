# Cargo Refit & Capacity Readback Audit (#164 / C05)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `ATtdGameWorldActor::RequestNativeRefitVehicle` (`TtdGameWorldActor.cpp:3913`), `ProcessRefitVehicleCommand` (`third_party/openttd/src/ttd3d_bridge.cpp:2626, 6764`).
- `RefitOptionRecord` (`src/ttd3d_bridge_protocol.h`, `sizeof(RefitOptionRecord) == 160`).
- `tools/ttd3d_bridge_smoke.py --mode singleplayer` verified ship & aircraft cargo refit, `OrderRefit` cargo/auto/clear, and OpenTTD-derived refit masks.

## Remaining Gaps

- Live Win64 refit picker UI, capacity/cost readback, and cargo body visual updates on purchase, refit, and reload (`#92`).
