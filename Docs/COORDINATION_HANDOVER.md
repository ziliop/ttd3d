# TTD3D shared coordination handover

Updated 18 December 2026. Master plan and work claims live in [issue #134](https://github.com/ziliop/ttd3d/issues/134).

## Current ownership

Antigravity is implementing its current batch. Codex will review the completed batch, consolidate the branches and continue verification. Each agent records its handoff here and in issue #134 before yielding ownership.

## Current state

- The installed manifest identifies `49334f0d242236d8ba1fd3a056ce7d41e46aff27`, protocol 170. Its branch is `integration/ttd3d-consolidated-hud`. A game session was running when Codex checked on 18 December at 14:56 London time.
- That branch contains the consolidated HUD correction `ead828d` and native dock-preview work `96ffe7b`. Its newer commits add icons, finance and construction presentation, station catchment, tunnel portals and signal variants. These additions await Codex review and independent acceptance.
- Codex's branch `codex/vehicle-visual-qualification` contains the reviewed evidence checker, large-map dock and aircraft/depot regression fixtures, and the acceptance checklist. Integrate these commits when consolidating the current Antigravity batch.
- Grok PR #293 was reviewed and merged into its development base. All 24 Python tests passed in a complete checkout. Visual-comparison evidence is still unsupported, so full qualification remains blocked by the checker.
- Antigravity PR #297, commit `9d9b4c3`, adds explicit clone destinations, train-chain selling, mass depot sending and depot names. Client wiring and live verification remain open.

## Compatibility correction for PR #297

Codex approved protocol 171 in [issue #161](https://github.com/ziliop/ttd3d/issues/161#issuecomment-7836139452). Update both protocol headers and their mapping and mutex names before shipping callers for the new flags. An older 170 helper can interpret a mass-list request as a single-vehicle service request, or ignore an explicit clone destination. Verify mismatch rejection through the normal client entry point.

Preserve existing zero-flag behavior, native ownership checks, query-only immutability and native error messages. Validate unsupported flags and list identifiers before mutation. Keep depot rows bounded by the region entity capacity.

## Verified evidence to retain

- Native primary-aircraft and both ship-depot-axis checks passed for a plane, helicopter and both depot halves. The fixture was integrated into the Codex branch.
- Dock quotes passed on a verified 4096×64 map above coordinate 2047 in normal and optimized execution. Quoted footprint, cost and executed station matched.
- Combined native protocol-170 helper `A783057F54AFACCC305003F8EFE1F6B00343501D2789752F176DCE0F53DF100A` passed normal and optimized smoke, dock, large-map dock, eight road-stop cases and aircraft/ship-depot checks. Its bridge source matched `517af44` exactly. Logs are under `D:\Temp\ttd3d-unified-native-*`.
- Codex's packaged HUD review at 1280×720 and 1024×600 found clipped captions, timetable overflow and enabled empty-fleet actions. Screenshots and the private save are under `D:\Temp\ttd3d-9eb-hud-review`. Recheck the corrected integrated build against these cases, including standalone wagon actions.

## Handoff procedure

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

## Handoff procedure

1. Fetch the designated integration branch and record the exact base before claiming files. Preserve newer fixes when combining branches.
2. Record the completed head SHA, PRs, owned files, build and test commands, evidence locations, failures and remaining cases in issue #134 and this document.
3. Identify the installed manifest SHA and any active game or helper session. Record who owns that session before handing over runtime access.
4. Codex reviews the actual diff and evidence, then posts findings and the next task allocation in the same places. Antigravity reads those updates before its next batch.
5. Keep all executable launches at the fixed project installation beneath `D:\Projects\ttd3d\dist\Windows`. Publish a matched client/helper package with an exact manifest after checking runtime ownership.

Full acceptance includes fresh-world construction, purchase, orders, service, revenue and save/load journeys for every transport mode, plus visible placement direction, footprint, camera behavior and accessible controls. Build and bridge results support their respective checks. Player and scene acceptance remains open until independently exercised on the integrated package. NewGRF replacement assets remain outside the current scope.
