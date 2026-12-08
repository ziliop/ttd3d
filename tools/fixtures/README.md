# OpenTTD conformance fixtures

`openttd16rc2_empty.scn` is a blank 256x256 scenario saved with the pinned OpenTTD 16.0-RC2 scenario editor. The bridge smoke copies it into the built runtime's scenario folder, loads it into Scenario Editor, creates a small town with OpenTTD's native `FoundTown` command, and saves the result as a playable scenario through OpenTTD's scenario save path. It then loads that generated `.scn` in both Editor-to-Play and Play-to-Editor order and checks terrain parity, Editor company state and tile bounds. The smoke removes both temporary scenarios and the heightmap afterward.

Run the Scenario Editor-only check with:

```powershell
python tools\ttd3d_bridge_smoke.py build\openttd-windowed\Release\openttd.exe --mode singleplayer --file-catalogs-only --scenario-editor-only
```

Run either complete scenario transition order with `--scenario-order editor-to-play` or `--scenario-order play-to-editor` in place of `--scenario-editor-only`.

The executable and its installed baseset remain external runtime dependencies; the fixture contains scenario data only.
