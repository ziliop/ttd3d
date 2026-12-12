# Native vehicle service interval contract

Protocol 168 adds a selected-vehicle service record. The 40-byte fleet vehicle record and v167 bridge candidate layout are unchanged.

## Requests

Both requests take the vehicle ID in `request_argument`, the current nonzero map generation in `request_expected_map_generation`, and the current nonzero server epoch in `request_height`. The client must correlate each reply with the submitted sequence, server epoch and map generation. A service record belongs to the requested vehicle only when its `valid` flag is set and its `vehicle_id` matches.

- `QueryVehicleService` (143) returns `VehicleServiceReady` (27). It is read-only and supports primary trains, road vehicles, ships and aircraft, including foreign vehicles and dedicated-server readback. A successful response sets `command_result` to one. Invalid or unsupported targets return an empty record with `valid = 0` and `vehicle_id = UINT32_MAX`.
- `ChangeServiceInterval` (144) returns `CommandComplete` (4). Send a number in the unsigned 16-bit range in `request_x` and mode bits in `request_y`. Bit 0 selects custom and bit 1 selects percent. When switching to a custom mode, send the current interval unchanged. The bridge clamps that value to the new units using the stock dropdown rule. Other interval edits pass unchanged to native validation. Default mode derives the current value and percent setting from the vehicle owner's company, including a disabled interval of zero. The bridge runs the stock command and returns its native result, cost and errors. Re-query after success. Dedicated servers reject changes.
- An absent or stale epoch or map generation returns `VEHICLE_SERVICE_CONTEXT_CHANGED` (`0xFFFFFFF8`) and no service record. A failed query can be recognized by its sequence and surrounding session token even though its empty record carries no vehicle ID.

## Selected service record

The mapping is `Local\TTD3D.OpenTTD.16.0-RC2.v168.VehicleService`, with `.RequestMutex` and `.ServerMutex` suffixes for the mutexes. The record starts at offset 29,303,928 and is 292 bytes. Shared state is 29,304,224 bytes.

| Field | Meaning |
|---|---|
| `interval` | Current native interval in calendar days, wall-clock minutes or percent. |
| `company_default` | Native company default for this vehicle type. Zero disables the adjust buttons for this type. |
| `flags` | Bits 0–6 respectively indicate custom, percent, can select mode, wall-clock units, primary, can adjust interval, and company default uses percent. |
| `min_interval`, `max_interval` | Native clamp bounds for the current units. |
| `step`, `ctrl_step` | Native normal and Ctrl increment. Both apply to the current units. |
| `display_label` | Localized interval and last-service line. |
| `mode_labels` | Localized Default, Days or Minutes, and Percent entries, in that order. |

The mode selector is editable by the local owner. A disabled company interval suppresses the increment/decrement controls but leaves the mode selector editable. The native command independently enforces owner, primary-vehicle and interval rules. Time mode uses days or minutes according to the economy setting, and percent mode takes precedence. Normal/Ctrl steps are 10/5 for days or percent, and 5/1 for minutes.

Win64 native runtime and Unreal UI acceptance remain separate gates.

## Network completion

The bridge posts the stock command with the stock null network callback. In pinned OpenTTD 16.0-RC2 both classic service writes use `STR_ERROR_CAN_T_CHANGE_SERVICING`. The bridge uses the distinct, parameter-free stock service dropdown tooltip as its network command summary. OpenTTD echoes that unsigned string ID unchanged. The bridge accepts a completion only for its owned network reply with that summary, the same company and typed command arguments, and the outstanding sequence, epoch and generation. The bridge publishes the command's actual error with its original parameters.

## Focused native verification

Run the smoke script with `--mode singleplayer --vehicle-service-only calendar` and `--mode singleplayer --vehicle-service-only wallclock` to exercise all four vehicle types. Provide `--vehicle-service-fixture-save <new.sav>` in either run and re-use it in dedicated mode with the same units option to test dedicated readback and write denial. Use `--mode singleplayer --vehicle-service-only hosted` for owned network completion and foreign-company rejection. The portable `[vehicle_service]` tests cover the wire layout and command identity filter, including an otherwise identical stock service reply.
