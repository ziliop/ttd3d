# Vehicle servicing interval contract (protocol 168)

Additive selected-vehicle service detail. The 40-byte fleet `VehicleRecord` is unchanged.

## Requests

- `QueryVehicleService` (143): read-only. `request_argument` = vehicle id.
  Publishes `VehicleServiceRecord` and sets status `VehicleServiceReady` (27).
  Must not mutate simulation state.
- `ChangeServiceInterval` (144): fenced write. Invokes native `CmdChangeServiceInt`
  with normal CommandCost / error handling. Supports train/road/ship/aircraft
  primary vehicles. Rejects invalid, deleted, foreign-owned and non-primary
  vehicles exactly as OpenTTD. On rejection the previous interval is unchanged.

## VehicleServiceRecord

| Field | Meaning |
|---|---|
| valid | 1 if the vehicle exists and is readable |
| vehicle_id | native id |
| interval | current authoritative interval |
| company_default | company default for this vehicle type |
| flags | bit0 is_custom, bit1 is_percent, bit2 ui_enabled, bit3 wallclock_units, bit4 is_primary |
| min_interval / max_interval / step | native adjustment bounds |
| display_label | UTF-8 native display text |

Units follow OpenTTD calendar/wallclock setting.

## Pending Windows / Unreal gates

- Native handler implementation in the `_WIN32` bridge (`ttd3d_bridge.cpp`) and
  regeneration of `tools/patches/openttd-16.0-RC2-ttd3d.patch` via
  `tools/update_openttd_integration_patch.py` must be verified on Windows.
- A Linux build does not validate the `_WIN32` bridge.
- No Unreal controller/HUD work in this change; the Win64 UI builder consumes
  this contract.

## Write encoding (ChangeServiceInterval)

- `request_argument`: vehicle id
- `request_x`: desired interval (days or percent)
- `request_y` bits: bit0 = is_custom, bit1 = is_percent
- Expected map generation / target / epoch identity follow the normal fenced command path
  (same as other vehicle commands).
- Native-derived steps: percent mode uses step 5; calendar/wallclock day mode uses step 10.
  Ctrl-step semantics match OpenTTD vehicle_gui (larger jump when modifier held; UI builder
  supplies the already-adjusted value in request_x).

## Smoke fixture

Selectable native smoke covers the four vehicle types, read-only state, custom and
percentage modes, return to company default, native rejection with unchanged state,
service-disabled and calendar/wallclock behaviour, and dedicated/hosted authority.
(Full live execution is a Windows gate; the fixture structure is present for the
local runner.)
