# Command Execution, Quotes & Company Authority Audit (#139 / A05)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Invariants

1. **Quote-only vs. Execute flag separation**:
   - Bridge handlers check `quote_only = (arg & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0` (e.g., `third_party/openttd/src/ttd3d_bridge.cpp:3100`) and run `DoCommandFlag::QueryCost` (`ttd3d_bridge.cpp:3130`) without posting `Command<...>::Post` when `quote_only` is set (`ttd3d_bridge.cpp:3131-3141`).
2. **Company & mode authority checks**:
   - Handlers guard against dedicated-server mode (`_networking && _network_dedicated`, returning `Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED` at `ttd3d_bridge.cpp:3110-3114`) and invalid game mode / spectator / invalid company (`_game_mode != GameMode::Normal || !Company::IsValidID(_local_company) || !Company::IsValidID(_current_company)`, returning `Ttd3dBridge::INVALID_REQUEST` at `ttd3d_bridge.cpp:3115-3119, 6310, 7714`).
   - Vehicle/engine queries check `IsEngineBuildable(..., _current_company)` (`ttd3d_bridge.cpp:2127, 2391, 2454, 2493`).
3. **Callback lifetime & completion correlation**:
   - `PostNativeCommand` (`ttd3d_bridge.cpp:1167-1193`) records `active_command_sequence = sequence`, passes `nullptr` for network commands and `&TTD3DBridge::OnCommandComplete` for local commands (`ttd3d_bridge.cpp:1180`), handles synchronous completion (`active_command_sequence != sequence` at `ttd3d_bridge.cpp:1183`), and falls back cleanly if `!posted` (`ttd3d_bridge.cpp:1186-1192`).
4. **Error & localization propagation**:
   - `SetCommandErrorText` (`ttd3d_bridge.cpp:1151-1164`) decodes `GetEncodedErrorMessage()` and `GetExtraErrorMessage()`, strips OpenTTD control codes, and populates `command_error_text` / `command_extra_error_text` on failure.
   - `RejectPausedLoanCommand` (`ttd3d_bridge.cpp:1195-1203`) rejects disallowed commands while paused with `STR_ERROR_NOT_ALLOWED_WHILE_PAUSED`.
5. **No optimistic state mutation on client**:
   - `FTtdOpenTTDClient` (`ue_project/Source/Ttd3dGame/Private/TtdOpenTTDClient.cpp:207-230`) correlates `response_sequence == OutstandingSequence` and `status == CommandComplete` before reading `command_result` and clearing `OutstandingSequence`.

## Discovered Gaps & Remaining Verification

1. **Shift-quote reliability & unsupported quote paths (#148)**:
   - Live Shift-click testing in #148 showed long-track and removal quote paths still need native adapter parity, and pointer modifier capture (`PR #232`) is under active fix/validation.
2. **Spectator, wrong-owner, and multiplayer server refusal matrix**:
   - Automated live Win64 tests for spectator (`COMPANY_SPECTATOR`), wrong-owner tile/vehicle commands, insufficient cash, and multiplayer server refusal remain to be executed against the fixed Windows build.
3. **Exhaustive handler audit across all 144 `RequestKind`s**:
   - Coordinated with `#137` (`Docs/COMMAND_COVERAGE_LEDGER.csv`) to ensure every mutating `RequestKind` enforces the same `GameMode`, `Company::IsValidID`, and `quote_only` invariants without exception.
