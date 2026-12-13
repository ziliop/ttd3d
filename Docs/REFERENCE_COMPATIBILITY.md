# Reference & Compatibility Matrix (#136 / A02)

Pinned at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Classic Reference & Bridge Pinning

| Component | Value | Source / Evidence |
|---|---|---|
| Classic OpenTTD version | `16.0-RC2` | Installed `openttd.exe` |
| Classic pinned source commit | `f6c54ba09e4c1d17eaad5fbbc0242beb0773915e` | `#134` / `#136` audit |
| Classic `openttd.exe` SHA-256 | `68d4259f8f84471b7c6687bb1bd75bcaea48b3c5f7108fa63552f48ef2a383d0` | `D:\Program Files\OpenTTD\openttd.exe` |
| Bridge protocol version | `168` | `src/ttd3d_bridge_protocol.h` & `third_party/openttd/src/ttd3d_bridge_protocol.h` |
| Vendored savegame version | `368` (`SaveLoadVersion::DoubleEndedShips`, `MaxVersion - 1`) | `third_party/openttd/src/saveload/saveload.h` |
| Unreal Engine | `5.6` | `ue_project/Ttd3dGame.uproject` |
| Portable CMake flags | `-G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release -DTTD3D_BUILD_TESTS=ON` | `build_and_test.ps1` |
| Validated portable toolchain | CMake `4.4.4`, MSVC `19.50.35721.0` | Local Win64 build |

## Fixtures & Base Sets

- `tools/fixtures/openttd16rc2_empty.scn` — `820722` bytes, SHA-256 `3e7b67bf8929d36dbf336006287231daac1ac5417fadd3bb8be26743c4fa99ee`.
- Smoke test base-set request (`tools/ttd3d_bridge_smoke.py:1442-1443`): `OpenGFX2 Classic` (`shortname = 6f676678`), `NoSound`, `NoMusic`.
- Core installed base files (`no_music.obm`, `no_sound.obs`, `openttd.grf`, `opntitle.dat`, `orig_extra.grf`) are recorded by SHA-256 in `Docs/REFERENCE_COMPATIBILITY_MANIFEST.json`. Third-party/copyrighted assets are never committed to the repository.

## Save-Version Compatibility Boundaries

| Save Source | Savegame Version Range | Supported | Notes |
|---|---|---|---|
| Classic OpenTTD 16.0-RC2 (`f6c54ba`) | `<= 368` | Yes | Vendored `SAVEGAME_VERSION` is `368` (`DoubleEndedShips`). |
| Newer upstream OpenTTD (`> 368`) | `> 368` | No | Rejected by `saveload.cpp:3175` (`STR_GAME_SAVELOAD_ERROR_TOO_NEW_SAVEGAME`). |
| Legacy TTD / OpenTTD (`0..368`) | `0..368` | Yes (native) | Handled by OpenTTD saveload migration; Unreal reads live state via bridge protocol `168`. |

## Verification

Run `python tools/verify_reference_manifest.py` from the repository root to verify:
1. `Docs/REFERENCE_COMPATIBILITY_MANIFEST.json` schema and required keys.
2. `tools/fixtures/openttd16rc2_empty.scn` exact byte size and SHA-256.
3. Matching `Ttd3dBridge::VERSION` (`168`) in both `src/ttd3d_bridge_protocol.h` and `third_party/openttd/src/ttd3d_bridge_protocol.h`.
4. Vendored `SaveLoadVersion::MaxVersion` in `third_party/openttd/src/saveload/saveload.h` matches `savegame_max_version` (`368`).
5. `ue_project/Ttd3dGame.uproject` `EngineAssociation` matches `5.6`.

## Remaining Scope (Coordinated with #138)

- Deterministic seeded gameplay fixture (fixed date, company, seed, camera target).
- Runtime capture of effective `OpenGFX2 Classic` (`6f676678`) file hashes.
- Synchronized classic vs. Unreal replay comparison.
