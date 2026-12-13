# Native Bridge & Package Reproducibility (#144 / A10)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Static & Build-Time Invariants

1. **Vendored OpenTTD source & canonical patch**:
   - `python tools/verify_openttd_integration_patch.py` -> `PASS: already-patched; checked all 45 unique OpenTTD patch paths`.
   - `git remote -v` confirms only `origin https://github.com/ziliop/ttd3d.git` (no external OpenTTD remotes).
2. **Protocol header identity**:
   - `src/ttd3d_bridge_protocol.h` and `third_party/openttd/src/ttd3d_bridge_protocol.h` are byte-for-byte identical, both defining `Ttd3dBridge::VERSION = 168`.
3. **Compile-time ABI & layout assertions**:
   - `src/ttd3d_bridge_protocol.h:1515-1588` enforces `sizeof(...)`, `offsetof(...)`, `std::is_standard_layout_v<SharedState>`, `std::atomic_ref<int32_t>::is_always_lock_free`, and `sizeof(SharedState) == 29304224`.
4. **Runtime handshake & mismatched-helper rejection**:
   - Helper side (`third_party/openttd/src/ttd3d_bridge.cpp:1245-1249`): publishes `version = Ttd3dBridge::VERSION`, increments non-zero `server_epoch`, releases fence, and sets `magic = Ttd3dBridge::MAGIC`.
   - Unreal client (`ue_project/Source/Ttd3dGame/Private/TtdOpenTTDClient.cpp:122-127, 185-199, 209`): rejects connection if `Candidate->magic != Ttd3dBridge::MAGIC || Candidate->version != Ttd3dBridge::VERSION` or `ConnectedServerEpoch == 0`.
5. **Automated check**:
   - Run `python tools/verify_bridge_reproducibility.py` and `python -m unittest tests/test_bridge_reproducibility.py -v`.

## Remaining Live Win64 Verification

- Clean-clone Win64 `openttd.exe` + `Ttd3dGame.exe` build and live mismatched-sidecar startup rejection test before any mutation (coordinated with #223).
