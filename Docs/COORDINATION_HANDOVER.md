# TTD3D shared coordination handover

Updated 18 December 2026. Master plan and work claims live in [issue #134](https://github.com/ziliop/ttd3d/issues/134).

## Current ownership

**Yielding to Codex** as of 18 December 2026 ~15:10 UTC. Antigravity has completed its current P1 Wave 2 + Menu/Data Presentation batch on `integration/ttd3d-consolidated-hud` and is pausing new edits so Codex can review the diff, consolidate `codex/vehicle-visual-qualification`, coordinate the protocol `171` compatibility bump for PR #297, and post the next task allocation here and in issue #134.

## Current state

- **Installed runtime (`D:\Projects\ttd3d\dist\Windows`)**:
  - Manifest `sourceCommit`: `49334f0d242236d8ba1fd3a056ce7d41e46aff27` (`integration/ttd3d-consolidated-hud`), `nativeProtocol`: `170`, `configuration`: `Shipping`.
  - `OpenTTD/openttd.exe` SHA-256: `56043796A705997702952B83D78104EEDDD2CDE950FE46785DAE9706B4156325`.
  - `Ttd3dGame/Binaries/Win64/Ttd3dGame.exe` SHA-256: `B5C9069CAAF76D29AB288175A83F7B05C3167730D2F28F6AF1D20D20FB13CA35`.
  - **Active game/helper session**: `Ttd3dGame.exe` (PID `48188`, `61284`) and `openttd.exe` (PID `22120`) under `D:\Projects\ttd3d\dist\Windows` are **currently running and owned by the user**. Antigravity did **not** terminate this session; publishing `85f3b4e` paused cleanly at the package-swap guard.
- That branch contains the consolidated HUD correction `ead828d` and native dock-preview work `96ffe7b`, plus Antigravity's P0/P1 Wave 1 (`49334f0`) and P1 Wave 2 + HUD overhaul (`85f3b4e`) commits. All newer additions await Codex review and independent player/scene acceptance.
- Codex's branch `codex/vehicle-visual-qualification` contains the reviewed evidence checker, large-map dock and aircraft/depot regression fixtures, and the acceptance checklist. Integrate these commits when consolidating the current Antigravity batch.
- Grok PR #293 was reviewed and merged into its development base. All 24 Python tests passed in a complete checkout. Visual-comparison evidence is still unsupported, so full qualification remains blocked by the checker.
- Antigravity PR #297, commit `9d9b4c3`, adds explicit clone destinations, train-chain selling, mass depot sending and depot names. Client wiring exists on `integration/ttd3d-consolidated-hud` (`2ef506d` / `80e2d29`), **but protocol `171` has NOT been bumped yet** (see compatibility correction below).

## Antigravity completed batch handoff (18 December 2026)

- **Branch**: `integration/ttd3d-consolidated-hud` (pushed to `origin`)
- **Base SHA (installed & live-verified)**: `49334f0d242236d8ba1fd3a056ce7d41e46aff27`
- **Completed code head SHA**: `85f3b4e` (followed by this handover doc commit)
- **Batch commits (`49334f0..85f3b4e`)**:
  - `b735d66` — Add `STtdFinanceChart` 3-year bar/profit chart (`SLeafWidget`), unified framed dark-slate headers (`MakeTtdFramedHeader`), color-coded vehicle status badges (`MakeTtdVehicleStatusBadge`) across all 4 fleet panels, and recessed Mono containers for Town & Industry inspectors.
  - `b6f1949` — P1.11/P1.12/P1.13/P1.16: `BuildBuoy` / `BuildRoadWaypoint` tool modes, `BuildBuoyMesh()` & `BuildLevelCrossingMesh()` 3D procedural meshes, smooth 3D aircraft climb/descent pitch (`±18°`) and turn bank (`±22°`) via `ComputeAircraftAttitudeDeg()`, and smooth vehicle camera follow (`GetNativeVehicleWorldLocation` + `FollowNativeVehicleId` / `VInterpTo`) across all 4 vehicle types.
  - `fdbadaf` — Wire Follow Camera toggle inside `MakeTtdVehicleStatusBadge` (all 4 fleet panels) and add Ship Buoy / Road & Tram Waypoint palette tools.
  - `4ee6c60` — Remove `UFUNCTION(BlueprintCallable)` from `uint32` C++-only follow-camera helpers for UHT.
  - `85f3b4e` — Fix `ETtdToolMode` enum value collision (`PlaceMapSign = 45`, `BuildBuoy = 46`, `BuildRoadWaypoint = 47`) and `DemolishAtTile` call.
- **Files modified in this batch (`49334f0..85f3b4e`, 9 files)**:
  - `src/presentation_3d/NativeVehiclePresentation.hpp`
  - `src/presentation_3d/ProceduralModels.{hpp,cpp}`
  - `tests/test_native_vehicle_presentation.cpp`
  - `ue_project/Source/Ttd3dGame/Public/TtdGameWorldActor.h`
  - `ue_project/Source/Ttd3dGame/Private/TtdGameWorldActor.cpp`
  - `ue_project/Source/Ttd3dGame/Public/TtdPlayerController.h`
  - `ue_project/Source/Ttd3dGame/Private/TtdPlayerController.cpp`
  - `ue_project/Source/Ttd3dGame/Private/TtdHudWidget.cpp`
- **Open PRs relevant to integration**: `#297` (`feature/161-native-depot-parity`), `#296` (`feature/161-depot-fleet-ux`), `#294` (`feature/217-road-stop-realism`), `#291`, `#290`, `#289`, `#288`, `#287`, `#286`, `#285`.
- **Build & test results**:
  - `python -B tools/verify_openttd_integration_patch.py`: **PASS** (`47/47` unique OpenTTD patch paths).
  - `cmake --build build/portable --config Release --parallel && ctest --test-dir build/portable -C Release --output-on-failure`: **197/197 PASS** (`3.58s`, includes new aircraft attitude + buoy/level-crossing Catch2 tests).
  - `package_windows.ps1 -Configuration Shipping -FixedLauncherPath "D:\Projects\ttd3d\dist\Windows-backup-d658ab5\Ttd3dGame.exe"`: **OpenTTD + UE5 Win64 Shipping `BUILD SUCCESSFUL` & staged** (`stage-20261218-150652-704-57888-7505dc5a\Windows`), then paused cleanly at the active-runtime guard because the user's game session is running at `D:\Projects\ttd3d\dist\Windows`.
  - `run_all_live_parity_suites.py --mode normal "D:\Projects\ttd3d\dist\Windows\OpenTTD\openttd.exe"`: **8/8 PASS** (`failed=0`, `stray=0`) on installed `49334f0`; **not yet re-run on `85f3b4e`** because `dist\Windows` has not been swapped yet.
- **Scene / player evidence**:
  - Live 1280×720 desktop screenshots of `49334f0` (`03_ingame_topbar.png`, `04_road_icon_palette.png`, `06_finances_hq.png`, `STRAY_PROCS=0`) are saved under `C:\Users\marce\.gemini\antigravity\brain\7b40f392-63bc-42e0-ad5c-0b403ac1e796\scratch\p0_ui_shots\`.
  - **Open / unverified in live scene**: `85f3b4e` visual verification (`STtdFinanceChart` rendering, framed fleet headers + Follow Camera across all 4 vehicle types, 3D buoy/level-crossing meshes, aircraft pitch/bank in flight) remains **OPEN** until the user closes their active game session, the package is published (with protocol 171 if PR #297 callers ship), and live desktop/scene verification runs on `D:\Projects\ttd3d\dist\Windows`.
- **Failures / blockers / remaining work**:
  1. **Protocol `171` required before shipping PR #297 callers** (see below): `integration/ttd3d-consolidated-hud` currently carries PR #297's client callers on protocol `170`. Both protocol headers, mapping/mutex names, patch, tests, and `verify_windows_package.py --expected-protocol 171` must be updated and mismatch rejection verified before publishing a package that exercises the new flags.
  2. **Swap & live-verify `85f3b4e`** once the user closes `Ttd3dGame.exe` (PID `48188`/`61284`).
  3. **Consolidate `codex/vehicle-visual-qualification`** (evidence checker, large-map dock and aircraft/depot regression fixtures, acceptance checklist).
  4. **Independent scene/player acceptance** across all 4 transport modes + remaining UI polish (framed News/Directory/Transparency chrome, draggable windows, icon-driven fleet sub-actions) and remaining P2/P3 scope (note: user scrapped `P3.24` Scenario Editor and `P3.26` Multiplayer).

## Compatibility correction for PR #297

Codex approved protocol 171 in [issue #161](https://github.com/ziliop/ttd3d/issues/161#issuecomment-7836139452). Update both protocol headers and their mapping and mutex names before shipping callers for the new flags. An older 170 helper can interpret a mass-list request as a single-vehicle service request, or ignore an explicit clone destination. Verify mismatch rejection through the normal client entry point.

Preserve existing zero-flag behavior, native ownership checks, query-only immutability and native error messages. Validate unsupported flags and list identifiers before mutation. Keep depot rows bounded by the region entity capacity.

## Verified evidence to retain

- Native primary-aircraft and both ship-depot-axis checks passed for a plane, helicopter and both depot halves. The fixture was integrated into the Codex branch.
- Dock quotes passed on a verified 4096×64 map above coordinate 2047 in normal and optimized execution. Quoted footprint, cost and executed station matched.
- Combined native protocol-170 helper `A783057F54AFACCC305003F8EFE1F6B00343501D2789752F176DCE0F53DF100A` passed normal and optimized smoke, dock, large-map dock, eight road-stop cases and aircraft/ship-depot checks. Its bridge source matched `517af44` exactly. Logs are under `D:\Temp\ttd3d-unified-native-*`.
- Codex's packaged HUD review at 1280×720 and 1024×600 found clipped captions, timetable overflow and enabled empty-fleet actions. Screenshots and the private save are under `D:\Temp\ttd3d-9eb-hud-review`. Recheck the corrected integrated build against these cases, including standalone wagon actions.

## Handoff procedure

1. Fetch the designated integration branch and record the exact base before claiming files. Preserve newer fixes when combining branches.
2. Record the completed head SHA, PRs, owned files, build and test commands, evidence locations, failures and remaining cases in issue #134 and this document.
3. Identify the installed manifest SHA and any active game or helper session. Record who owns that session before handing over runtime access.
4. Codex reviews the actual diff and evidence, then posts findings and the next task allocation in the same places. Antigravity reads those updates before its next batch.
5. Keep all executable launches at the fixed project installation beneath `D:\Projects\ttd3d\dist\Windows`. Publish a matched client/helper package with an exact manifest after checking runtime ownership.

Full acceptance includes fresh-world construction, purchase, orders, service, revenue and save/load journeys for every transport mode, plus visible placement direction, footprint, camera behavior and accessible controls. Build and bridge results support their respective checks. Player and scene acceptance remains open until independently exercised on the integrated package. NewGRF replacement assets remain outside the current scope.

## Current Codex update

Codex accepted the completed Antigravity handoff at `3aa18b7` and is consolidating it with the reviewed evidence checker and regression fixtures on `codex/post-agy-review`. The source findings below are assigned for correction before acceptance.

The user authorized normal save and exit. Codex backed up the previous quick save, paused the running world at 1956-02-23, saved it and confirmed normal desktop exit. No game or helper processes remained afterward. The latest save is also preserved at `D:\Temp\ttd3d-user-session-exit-20261218\saved-paused-1956-02-23.sav`. The runtime session details in the earlier Antigravity snapshot describe its handoff time.
## Preliminary review queue for the current Antigravity batch

These source findings were checked at `4ee6c60` and remain applicable after the narrow compilation correction in `85f3b4e`. Recheck the completed head before assigning fixes and record live results separately.

- **Protocol compatibility needs correction.** The current client still connects to older helpers sharing version 170. A mass-send payload can become a service request for vehicle ID 0 on the older helper. Clone destination and chain-sale semantics also differ. Complete the protocol-171 correction above before accepting the new callers.
- **Catchment previews use incorrect native values.** Stock metropolitan, international and intercontinental airports require radii 6, 8 and 10 with modified catchment enabled. The preview uses 5, 6 and 6. With modified catchment disabled, native coverage uses radius 4 across station types. The preview ignores that setting. Existing tests assert the incorrect constants. Compare against `airport_defaults.h`, `station_type.h` and the native construction GUI, and add setting/type variants.
- **Camera follow rejects a valid first vehicle.** ID 0 is used as the inactive sentinel in the controller and rejected by `GetNativeVehicleWorldLocation`. The HUD can consequently display the inactive state as following vehicle 0. Use an unambiguous inactive representation and test every mode with valid ID 0.
- **Camera-follow cancellation disagrees with its help.** The help promises that panning or Esc cancels follow, while those input paths retain the target. Exercise both through normal input after correction.
- **Aircraft attitude needs transition tests.** Snapshot reconstruction uses a yaw-only starting transform, discarding interpolated pitch and roll. The attitude calculation also banks a moving ground-level taxi turn because it has no airborne-state guard. Cover taxi turns, climb-to-level transitions and continuity across snapshot rebuilds.
- **Presentation identity needs deletion/reuse coverage.** Presentation state is reused by vehicle ID alone. A newly created vehicle reusing an ID within the same map generation can inherit an older vehicle's pose. Establish a reliable incarnation boundary and test replacement and rapid sale/purchase.
- **Stop transitions need a rendered-pose regression.** A stopped snapshot compares its position with the previous authoritative target. If the rendered pose has yet to reach that target, rebuilding can skip the unfinished visual segment. Add a controlled partial-interpolation test and inspect boarding stops across all transport modes.
- **Measure the advertised fleet cadence.** The 20 Hz value schedules requests through a serialized channel that also serves regions and UI commands. Fleet rebuilds clear and refill instance components. Profile achieved cadence and frame time with realistic fleets and region updates. Source inspection establishes a performance risk, while measured regression remains unverified.

The publisher detected an active game and helper while processing the current package. Codex asked the user to close that session or authorize normal save and exit. Runtime ownership and the user's answer must be resolved before replacement or live acceptance.


