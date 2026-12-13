# Command Parity Plan: Phase A (`#148` Protocol 168 Quotes) & Phase B (Protocol 169 Batch 1)

Derived from the corrected `#137` command coverage ledger (`origin/feature/227-parity-audit-summary` at `92b5071`: `71` named requests, `64` missing, `11` unverified).

## 1. Already-Wired Commands Needing Quote / Ledger Updates Only
- `MoveOrder` (`#167`, cmd 134): already implemented as `RequestKind::MoveVehicleOrder = 35`.
- `RemoveFromRailStation` (`#150`, cmd 14): already implemented as `RequestKind::RemoveRailStation = 11` (Phase A adds `REQUEST_FLAG_QUOTE_ONLY`).
- `RemoveFromRailWaypoint` (`#151`, cmd 19): already implemented as `RequestKind::RemoveRailWaypoint = 80` (Phase A adds `REQUEST_FLAG_QUOTE_ONLY`).
- `BuildRoadLong` / `RemoveRoadLong` (`#155`, cmds 24–25): already implemented as `RequestKind::BuildSingleRoad = 4` / `RequestKind::RemoveSingleRoad = 5` (Phase A adds `road_type` + `REQUEST_FLAG_QUOTE_ONLY` to `RemoveSingleRoad`).

## 2. Phase A — Protocol-168-Compatible Native Quote Adapters (`#148`, Zero ABI Bump)
- `ProcessSingleRailCommand`: honor `REQUEST_FLAG_QUOTE_ONLY` on both `BuildSingleRail` and `RemoveSingleRail`.
- `ProcessRailLineCommand`: honor `REQUEST_FLAG_QUOTE_ONLY` on both `BuildRailLine` and `RemoveRailLine`.
- `ProcessRailStationCommand`: honor `REQUEST_FLAG_QUOTE_ONLY` on both `BuildRailStation` and `RemoveRailStation`.
- `ProcessRemoveRailWaypointCommand`: honor `REQUEST_FLAG_QUOTE_ONLY` (and `0x80u`).
- `ProcessRemoveSingleRoadCommand`: unpack `axis` (`bits 0..7`), optional `road_type` (`bits 8..15`, backwards-compatible with legacy `0`/`1`), and `REQUEST_FLAG_QUOTE_ONLY`.
- UE (`TtdOpenTTDClient`, `TtdGameWorldActor`, `TtdPlayerController`): forward `bQuoteOnly` on single-rail remove, rail-line build/remove drag, rail-station remove, rail-waypoint remove, and road remove drag.

## 3. Phase B — Protocol-169 Batch 1 (`RequestKind` `145..157`, `sizeof(SharedState) == 29304224` Unchanged)
| `RequestKind` | Value | Native Command | Issue | Quote-Capable | Payload Mapping |
|---|---:|---|---|---:|---|
| `RemoveRoadStop` | 145 | `Commands::RemoveRoadStop` | `#156` | Yes | `request_x/y`, `request_width/height` (w/h), `request_argument` (`bit0=truck`, `bit18=remove_road`, `bit16=quote`) |
| `BuildBuoy` | 146 | `Commands::BuildBuoy` | `#158` | Yes | `request_x/y`, `request_argument` (`bit16=quote`) |
| `BuildRoadWaypoint` | 147 | `Commands::BuildRoadWaypoint` | `#156` | Yes | `request_x/y`, `request_width/height` (w/h), `request_station_id`, `request_argument` (`bit0=axis`, `bit17=adjacent`, `bit16=quote`) |
| `RemoveRoadWaypoint` | 148 | `Commands::RemoveFromRoadWaypoint` | `#156` | Yes | `request_x/y` (start), `request_width/height` (end), `request_argument` (`bit16=quote`) |
| `RenameStation` | 149 | `Commands::RenameStation` | `#170` | No | `request_x` (`StationID`), `request_filename` (UTF-8 name) |
| `RenameDepot` | 150 | `Commands::RenameDepot` | `#170` | No | `request_x` (`DepotID`), `request_filename` (UTF-8 name) |
| `CloneOrder` | 151 | `Commands::CloneOrder` | `#168` | No | `request_x` (`dst VehicleID`), `request_argument` (`low16=src VehicleID`, `bits16..23=CloneOptions`) |
| `ForceTrainProceed` | 152 | `Commands::ForceTrainProceed` | `#163` | No | `request_x` (`VehicleID`) |
| `TurnRoadVehicle` | 153 | `Commands::TurnRoadVehicle` | `#163` | No | `request_x` (`VehicleID`) |
| `OpenCloseAirport` | 154 | `Commands::OpenCloseAirport` | `#159` | No | `request_x` (`StationID`) |
| `MassStartStop` | 155 | `Commands::MassStartStop` | `#161` | No | `request_x/y` (depot tile), `request_argument` (`bit0=do_start`, `bit1=list_window`, `bits8..15=VehicleType`) |
| `DepotMassSell` | 156 | `Commands::DepotMassSell` | `#161` | No | `request_x/y` (depot tile), `request_argument` (`VehicleType`) |
| `BuildObjectArea` | 157 | `Commands::BuildObjectArea` | `#147` | Yes | `request_x/y` (start), `request_width/height` (end), `request_argument` (`low16=type`, `bits20..23=view`, `bit19=diagonal`, `bit16=quote`) |

Plus `BuildEditorObject` (`95`) relaxed to permit in-game `GameMode::Normal` `Commands::BuildObject` with `REQUEST_FLAG_QUOTE_ONLY`.

## 4. Deferred Commands (Protocol-170+)
- **Secondary gameplay/QoL (26)**: `SetCompanyManagerFace`, `SetCompanyColour`, `SetCompanyMaxLoan`, `BuyCompany`, `GiveMoney`, `SetVehicleVisibility`, `WantEnginePreview`, `EngineControl`, `RenameEngine`, `ClearOrderBackup`, `RemoveAllVehiclesGroup`, `SetGroupLivery`, `MoveStationName`, `MoveSign`, `MoveWaypointNAme`, `ScrollViewport`, `PlaceHouse`, `PlaceHouseArea`, `MoneyCheat`, `ChangeBankBalance`, `ChangeSetting`, `ChangeCompanySetting`.
- **GameScript / Server-only (25)**: `IndustrySetFlags/Exclusivity/Text/Production`, `TownCargoGoal/GrowthRate/Rating/SetText`, `CreateSubsidy`, `CompanyControl`, `CompanyAllowListControl`, `CreateCustomNewsItem`, `CreateGoal..GoalQuestionAnswer` (8), `CreateStoryPage..StoryPageButton` (9), `CreateLeagueTable..RemoveLeagueTableElement` (5).

## 5. Native / Live Verification Plan for `@live-verifier`
All checks run in a private disposable world against `D:\Projects\ttd3d\dist\Windows\Ttd3dGame.exe` (single fixed folder, private IPC) and compared against Classic OpenTTD `16.0-RC2`:
1. **Phase A (`#148` quotes)**:
   - Shift-drag AutoRail build & remove -> verify native `QueryCost` toast shows exact non-zero cost/refund and cash is unchanged; plain drag mutates tiles & cash.
   - Shift-click single-rail remove (`R` + Shift-click) -> verify native refund quote (no "estimates unavailable"), cash unchanged; plain click refunds & removes track.
   - Shift-drag road remove & rail-station remove -> verify native refund quote, cash unchanged.
2. **Phase B (Protocol 169 commands)**:
   - Build bus/truck stop -> Shift-quote `RemoveRoadStop` -> execute `RemoveRoadStop` -> verify stop tile clears & cash refunds.
   - Place `BuildBuoy` on open water -> verify buoy waypoint appears in entity/tile snapshot and ship accepts order to buoy.
   - Place & remove `BuildRoadWaypoint` / `RemoveRoadWaypoint` on road -> verify waypoint created & removed cleanly.
   - `RenameStation` & `RenameDepot` -> verify new UTF-8 name persists in `ListEntities` and across `QuickSave`/`QuickLoad`.
   - `CloneOrder` (Share & Copy) between two trains/buses -> verify target vehicle receives identical orders.
   - `ForceTrainProceed` & `TurnRoadVehicle` -> verify train passes red signal / bus reverses direction in live snapshot.
   - `OpenCloseAirport` -> verify airport toggles closed/open state.
   - `MassStartStop` & `DepotMassSell` -> verify all vehicles in depot start/stop or sell cleanly with cash refund.
   - `BuildObject` / `BuildObjectArea` in normal game -> verify quote + placement succeeds and updates tiles & cash.
