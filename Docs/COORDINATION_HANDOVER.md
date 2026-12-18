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

1. Fetch the designated integration branch and record the exact base before claiming files. Preserve newer fixes when combining branches.
2. Record the completed head SHA, PRs, owned files, build and test commands, evidence locations, failures and remaining cases in issue #134 and this document.
3. Identify the installed manifest SHA and any active game or helper session. Record who owns that session before handing over runtime access.
4. Codex reviews the actual diff and evidence, then posts findings and the next task allocation in the same places. Antigravity reads those updates before its next batch.
5. Keep all executable launches at the fixed project installation beneath `D:\Projects\ttd3d\dist\Windows`. Publish a matched client/helper package with an exact manifest after checking runtime ownership.

Full acceptance includes fresh-world construction, purchase, orders, service, revenue and save/load journeys for every transport mode, plus visible placement direction, footprint, camera behavior and accessible controls. Build and bridge results support their respective checks. Player and scene acceptance remains open until independently exercised on the integrated package. NewGRF replacement assets remain outside the current scope.
