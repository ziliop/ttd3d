# Cargo Distribution, Routing & Payment Audit (#171 / C12)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Portable Coverage

- `CargoRecord` (`src/ttd3d_bridge_protocol.h`, `sizeof(CargoRecord) == 132`) and `StationCargoRecord` (`sizeof(StationCargoRecord) == 12`).
- Portable cargo economy tests (`tests/test_cargo_economy.cpp`) pass as part of `156/156` CTest.

## Remaining Gaps

- Live Win64 end-to-end cargo pickup, transfer/CargoDist routing, delivery payment, and vehicle/station profit readback against Classic OpenTTD 16.0-RC2.
