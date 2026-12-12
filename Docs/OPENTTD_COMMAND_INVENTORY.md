# OpenTTD command inventory

`OPENTTD_COMMAND_INVENTORY.csv` is generated from the pinned OpenTTD checkout at
`third_party/openttd/src/command_type.h`, the `*_cmd.h` command trait headers,
`ttd3d_bridge_protocol.h`, and `ttd3d_bridge.cpp`.

For the current checkout, the inventory contains 146 native command IDs and
142 non-`None` TTD3D bridge request kinds. The bridge source directly references
75 native command IDs; 71 have no direct `Commands::...` reference in the bridge
source. The CSV records each native numeric ID, source description, command
type, flags, trait declaration location, and bridge reference line numbers.

The reference count is a lexical indicator only. It does not establish that an
action is exposed in Unreal, that arguments/flags/authority match OpenTTD, or
that the native result converges into the UI. Some workflows use non-command
OpenTTD APIs, while one bridge request can execute several native commands.
Every row therefore remains an audit target rather than a parity claim.

Regenerate and validate with:

```powershell
python tools/generate_openttd_command_inventory.py
python tools/generate_openttd_command_inventory.py --check
```

The script fails if command IDs no longer have exactly one declared command
trait or if the command sentinel changes, so source changes prompt inventory
review rather than silently producing an incomplete list. `--check` also compares
the CSV against the current source-derived rows and fails for a missing, stale or
malformed inventory. It does not rewrite the artifact. Re-run generation after
bridge changes, including changes that move its recorded source line numbers.
