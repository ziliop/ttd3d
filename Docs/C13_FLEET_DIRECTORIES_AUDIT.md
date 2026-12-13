# Fleet Directories & Map Navigation Audit (#228 / C13)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Bridge & Unreal Entry Points

- `RequestKind::FleetSnapshot` (`src/ttd3d_bridge_protocol.h:218`) and `RequestKind::ListEntities` (`src/ttd3d_bridge_protocol.h:232`).
- Focused Unreal automation tests `Ttd3d.OpenTTD.NativeAircraftFleetRows` and `Ttd3d.OpenTTD.NativeMapFinanceWindows` passed (`-NullRHI`).

## Remaining Gaps

- Live Win64 fleet directories for all 4 vehicle modes (filtering, sorting, group scoping), station/town/industry directories, and click-to-jump camera navigation.
