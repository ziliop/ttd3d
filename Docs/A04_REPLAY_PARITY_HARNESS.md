# Deterministic Classic vs. Unreal Replay Diff Harness (#138 / A04)

Implemented at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Purpose

Provides a deterministic trace schema and CLI/library diff tool (`tools/replay_parity_diff.py`) for comparing recorded action sequences between Classic OpenTTD 16.0-RC2 and the bridged Unreal runtime:
- **Metadata checked**: `fixture_sha256`, `seed`, `map_width`, `map_height`, `start_date`, `company_id`.
- **Per-step fields checked**: `action_id`, `tick`, `date`, `before_cash`, `after_cash`, `loan`, `command_cost`, `error_code`, `ui_feedback`, `entity_snapshot`.

## Usage & Verification

```powershell
python -m unittest tests/test_replay_parity_diff.py -v
python tools/replay_parity_diff.py <classic_trace.json> <unreal_trace.json>
```

`tests/test_replay_parity_diff.py` proves:
1. An identical repeat run exits `0`.
2. Intentional mismatches (`command_cost`, `after_cash`, `error_code`, `metadata.seed`) exit `1` with field-level diagnostics.
3. Malformed traces and duplicate `action_id`s are rejected.

## Remaining Live Work (Coordinated with #136)

- Capture live recorded traces on a private seeded world (`1024x512`, seed `13129393`) from both Classic OpenTTD 16.0-RC2 and the fixed Windows bridged build (`Ttd3dGame.exe`) and run `replay_parity_diff.py` against both traces.
