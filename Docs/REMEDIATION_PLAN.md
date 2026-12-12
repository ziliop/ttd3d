# TTD3D remediation plan

## Objective and acceptance model

Use the pinned OpenTTD 16.0-RC2 build as simulation authority. Unreal owns the camera, renderer and input surface; it submits player actions through the bridge and renders results read back from OpenTTD. Do not duplicate game rules in Unreal. Maintain two independent acceptance tracks:

1. **Simulation/workflow parity:** every supported classic action reaches the matching native command, gets the native result, and converges back into the view. Verify success, rejection, authority, persistence, and edge cases.
2. **Presentation/UX parity:** every workflow is discoverable and operable with equivalent information, feedback and recovery paths, while the world is rendered in realistic 3D. Similar-looking buttons or meshes alone do not count as parity.

A literal 100% match is not a testable claim until the feature inventory, platform scope and compatibility contract are fixed. For this phase, NewGRF replacement graphics/assets and their visual fidelity are explicitly out of scope; do not add, download or bundle them. Native OpenTTD metadata and non-asset workflows may remain supported and tracked in the ledger. Treat parity as evidence-backed feature-by-feature coverage against the pinned classic release; retain explicit unsupported and partial rows instead of promoting them by inference.

## Current evidence

- The reference is OpenTTD 16.0-RC2 at `f6c54ba09e4c1d17eaad5fbbc0242beb0773915e`. The classic launcher and client at `D:\Program Files\OpenTTD` were inspected. See [the REA implementation review](REA_IMPLEMENTATION_REVIEW.md) for the original comparison and [the parity matrix](PARITY_MATRIX.md) for the per-system ledger.
- Integration commit `3e43b20` adds v163 overhead wires and fixes duplicate rail and road catalog rows across snapshots. It includes v162 native station joining, rejection of stale selections after replacement in the same helper process, the native title-state fix, and the corrected archive layout. Commit `219001f` adds evidence from visible houses, roads, and facilities to startup camera selection. The camera change passed the Win64 Game build and all 108 Catch2 tests. A same-seed gameplay comparison remains open. See [the remediation progress log](REMEDIATION_PROGRESS.md).
- The matched v163 helper passed native single-player and dedicated smoke, an electrified rail and tram fixture, and the repeated catalog regression check. Both Unreal Win64 Development targets and focused transparency automation passed. Later fixture fixes freeze quote comparisons and retain independent aircraft, engine, and replacement identities across shared-memory refreshes. Three full v163 runs and two v164 runs passed with those fixes.
- A clean cooked package with the v163 title and catenary code connected to its bundled helper without an executable override. Enter opened New Game Setup and the package rendered 16,384 tiles of a 256×256 native world. Town-building transparency visibly changed the 3D scene. The package also loaded an electrified save, and opening Small Map triggered an assertion while closing the viewport outline. The toolbar clipped later categories at 1280×720. The archived game and helper SHA-256 values were `2B9329A065FCA50919BCC4D2AEA68611DD9CFA258F128A1CFE581EE08A552D97` and `C6F1E23972F0EAAC918203E5DBF4CA55F92D422DC8458A900FF89D2F5DD05E01`. The test package preceded the camera merge.
- The canonical OpenTTD patch passed 33 path checks at v163. The packaging tests ran the Unreal build, cook, stage and archive steps with isolated matching sidecar files. The machine's signing policy prevented execution of the unsigned top-level PowerShell wrapper. The approved development helper path stayed intact. See [Windows package contents](WINDOWS_PACKAGE.md).
- Consolidated integration commit `c260ef0` passed the Game and Editor Win64 Development builds, four Unreal automation tests, and the cook and archive with its matching v163 helper. The package is under `dist/verification/c260ef0/Windows` in the integration worktree. The archived game SHA-256 is `E6E77151168704F49CB25872180024764EB091EA8949244AAC2765C0DD93DF06`; the helper is `C6F1E23972F0EAAC918203E5DBF4CA55F92D422DC8458A900FF89D2F5DD05E01`. The test-only follow-up at `39a3064` rebuilt all 110 Catch2 cases successfully.
- The consolidated package found its bundled helper without an override, opened New Game Setup by keyboard and rendered 16,384 tiles in the resulting native world. A rail command at tile `(86,115)` succeeded for 90, and inspection showed native track mask `0x01` and cash 99,910. The new isolated helper path triggered a Windows Firewall dialogue after this check; the test was closed without changing firewall settings.
- The Win64 Development Editor built at `39607c7` connected to the v163 helper on a private station save. F1 paused the native simulation and held the date, Space resumed it, and Tab toggled fast forward. Classic OpenTTD fast-forwards while Tab is held and restores normal speed on release. That behavior is still open.
- In the focused helper lifecycle test, Unreal cleared the world after abrupt helper loss, connected to a replacement process, and sent the quit action from the recovered title. Both processes exited cleanly. Windows loopback fixtures verified server metadata, wrong-password rejection and fresh challenge retry, company creation, joining and spectating, and broadcast, team and direct chat. A server reboot reconnected on the same attempt, cancellation kept a pending retry disconnected, and deliberate shutdown produced a terminal failure.
- The archived v164 helper reached Ready through the public OpenTTD server directory. It published 308 results, with 64 entries on each of the first two pages and no address overlap. Both Internet and LAN checks rejected stale search generations and out-of-range pages. LAN returned no peer servers during this run. A separate native hosting fixture verified start/stop, client and admin listener failure recovery, and company-to-spectator transitions. Live Unreal multiplayer interaction and positive LAN peer discovery remain open.
- Installed classic OpenTTD 16.0-RC2 opened the same private rail-station save used by the TTD3D fixture. Its station list centered on Wrendinghead Mines and the map showed separate station and waypoint labels. TTD3D opened the same station in its inspector. A direct Create New and Join click-through, and native station and waypoint labels in the 3D viewport, remain separate acceptance gaps.
- Rail-picker commit `5814559` passed the Game and Editor Win64 Development builds. Unreal automation exercised mouse-up modifier ordering and the actual Slate row buttons for Create New and named stations. The separate v163 native smoke verified that the selected and automatic adjacent joins retained StationID 2, Create New got its own ID, and the $360 quote left the map and cash unchanged. A desktop Ctrl-drag through the full workflow remains open.
- A diagnostic CSV capture with the `c260ef0` cooked content rendered the 256×256 station save around tile (99, 102) at 1280×720 on the Radeon RX 5700 with D3D12 SM5. Across 1,400 frames after startup, median and 95th-percentile frame times were 20.31 and 22.53 ms, and GPU times were 19.02 and 20.23 ms. Fifteen frames exceeded 33.33 ms and frame-time p99 reached 249.30 ms. The slow frames showed game-thread stalls while GPU time stayed near 18–20 ms. This capture covers one scene. The cause of the stalls and the baseline comparison remain open.
- The fresh v164 Win64 Development archive is at `dist/verification/1b8a7bf/Windows` in the integration worktree. The Game and Editor inputs were built at `e37cdbc`, whose game, bridge, and content sources match `1b8a7bf`. The inner game SHA-256 is `405D95652E4B541E34F276B49847057B64AC5A8849DA84EEF87BECFBF4D56E36` and the bundled helper is `8155EC293B513A6E018B156D8110EBD58636F8722AD6FC70442C810C2E687844`. The normal launcher started that bundled helper and reached the native title. The archive's helper also passed the seeded New Game, Scenario Editor, return-to-menu and dedicated authority smokes.
- The fresh archive exposed a title-screen leak. The v164 runtime publishes Menu mode and a valid intro company together. The company toolbar uses company validity alone, and the Canvas shows its gameplay help overlay. Finance, purchase, and fleet buttons remained visible after the title state arrived. Windows Security intercepted pointer tests on the archive path. Add a regression check for company visibility in Menu, Normal, and Scenario Editor and recheck the existing menu routes on the corrected package.
- The archived v164 helper acknowledged a confirmed quit and exited with code 0. A private single-player profile with exit autosave enabled wrote an 87,092-byte `exit.sav`. Relaunching the helper with that save restored the marker rail at tile (72, 14). Two runs with exit autosave disabled wrote no exit save. This verifies the native exit request and file policy. The cooked Unreal confirmation dialog still needs a click-through.
- The v165 Shipping build at `63a75fe` started from the fixed primary-checkout runtime path `D:/Projects/ttd3d/dist/Windows`, displayed the native title, and launched its bundled helper. Agent Desktop captured the title and gracefully closed the app after more than two minutes. The game SHA-256 is `8ADA0E02DD67B301E28CDA6CF87D6B870A2BF42BB9D630556FEFA8A760ECFD25`; the helper is `8267B96D872B20DFE31CBDE9CED96A57CA3BC9F3DB7672AC73200F9AC220BC5E`. This package precedes the merged town-label/title/generation fixes and the pending held-Tab change. Agent Desktop refused keyboard input to the unfocused window, so gameplay interaction remains open.
- Recent Development startup faults include Unreal's `FBacktracer::AddModule` and the Windows loader. A loaded Warsaw module has invalid entries in its named `.pdata` section, while its PE exception directory points to valid entries elsewhere. The installed Unreal development backtracer reads the named section. Shipping avoids that development tracing path and started successfully in the observed test. Broader startup reliability remains open. The initial Shipping package lacked shaders because the default commandlet returned success without cooking content. Explicit `UnrealEditor.exe` cooking with IoStore produced the required global shader containers and the working package.

## Next acceptance gates

1. Verify the bridge underpass across visibility modes on the electrified fixture. Small Map opening, click-to-center, toolbar reachability at 800×600 and 1280×720, and hiding/restoring visible overhead wires passed on the cooked viewport. Check the other visibility combinations and terrain interaction at a close zoom.
2. Recheck queued-command cleanup under a deliberately interrupted native mutation. Repeat the time shortcuts in the cooked build and test their response with multiplayer authority and focused text input. Verify title/in-game return workflows in the same package. Keep package and fixture runs separate from the operator's active game and include no NewGRF replacement assets.
3. Exercise the live station picker, native town editing and catchment via keyboard and pointer. Verify the selected StationID and the resulting native footprint or catchment state. Record the dense-layout candidate limit and use the Windows accessibility tree where it exposes usable controls.
4. Compare the old and new startup cameras with the same map seed, time and viewport dimensions. Measure a representative town, a rail or bridge scene, and a larger map at strategic and close zooms. Record native authority, visible geometry, frame time and unverified cases in the parity ledger.

## Work plan (priority order)

### P0 â€” Lock the reference and conformance contract

- Keep the OpenTTD tag/commit, executable hash, build flags, base content and NewGRF assumptions pinned and recorded. Treat user saves and game settings as fixtures; never use the user's active game for destructive probes.
- Expand the matrix into an ID-based inventory sourced from OpenTTD menus, hotkeys, command registrations, window workflows, settings and lifecycle states. Include launcher, game, editor, multiplayer, online content and error/recovery flows.
- For each inventory item record native command/API, prerequisites, returned state, owning bridge request, Unreal entry point, visual feedback, persistence/authority behavior and evidence status.
- Add deterministic fixture manifests and machine-readable conformance cases. Each case must assert native state before and after, the Unreal-visible result, and dedicated-server/client authority where applicable.
- Define save compatibility, NewGRF/custom-content behavior and platform scope explicitly before using any global parity percentage.

**Exit:** every reference feature has an owner, priority, coverage state and a reproducible acceptance case or a documented reason it cannot be automated.

### P0 â€” Correct first-view composition and realistic world rendering

- Startup framing scores native town population and house count with bounded evidence from observed houses, roads, and nearby facilities. It fits native settlement bounds and sampled elevations, with an overview fallback when the region has no valid town. Verify sparse and edge-of-map view quality in the cooked game.
- Fit the view to scene contents and map scale rather than using a fixed arm distance. Keep a readable strategic camera by default; support user orbit/zoom/pan, recenter and follow without fighting manual camera movement.
- Establish an art pipeline for terrain materials, water transitions, terrain relief, vegetation, houses, industry, roads, rails, stations, bridges/tunnels and vehicles using vanilla/base-set content and TTD3D-authored assets. v297 shares area-weighted normals across continuous land corners while retaining hard normals for water and steep faces; verify the lighting response in a synchronized in-scene capture. Current terrain tint interpolation smooths natural tile boundaries but does not replace tile-aware material blending, detailed authored assets or realistic geometry. Ellipsoid assets use smooth analytic normals and denser tree crowns (v121); the old June capture showed stylized foliage, detached proxy buildings and large flat ground patches, but it is not current verification. Matching house-tile and clear-grass tint (v122) did not remove patches in that earlier capture. UE 5.6 graph inspection now confirms the terrain base-color and normal roots use `T_TerrainDetail_D`, `T_TerrainDetail_N` and `T_MacroNoise`; v174 adds tileable multiscale pigment variation while preserving those connections. v175 separates native water tiles into their own mesh and verified material with low roughness, high specular and a connected normal map; verify actual reflections, shores and readability in a synchronized runtime capture. Next measure both materials in the packaged runtime and inspect house footprints and material texture/macro UV behavior in that capture. Prefer coherent authored or data-driven assets over one-off primitive meshes. Support climate, snow/desert/rainforest, slope, ownership and construction state with vanilla/base-set or TTD3D-authored visuals. NewGRF replacement graphics/assets and their visual fidelity are out of scope for this phase.
- v298 adds snow-colored covers on exposed upper surfaces of vanilla town-building models where OpenTTD marks the native house tile as snow-covered. This is a presentation overlay derived from native flags; it leaves OpenTTD tile state unchanged. Verify snowline transitions and close-range roof silhouette in a synchronized runtime capture.
- Add scale-appropriate LODs, instancing, shadows/lighting and streaming budgets. Verify the native tile topology remains exact and interactive while detailed meshes stream in and out.
- Compare reference and 3D screenshots at strategic and close zooms for equivalent recognizability and useful information; record frame time, memory and streaming seams on minimum supported hardware.

**Exit:** startup reliably presents a recognizable settlement and transport context on representative maps; authored assets/materials replace the current checkerboard-like flat patches and faceted foliage; manual camera use is stable; performance and visual evidence meet agreed budgets.

### P0 â€” Complete command adapter semantics and state convergence

- Audit every native action for correct OpenTTD command, flags, company/client context, callback lifetime, error string, affordability and authority. Preserve FIFO ordering under bridge-slot contention, and surface queued/running/rejected/completed states without false success.
- Generalize snapshot invalidation and refresh rules: after each successful native command, update all affected regions, entities, company finances, vehicles, cargo, orders and map overlays. Handle generation changes and map replacement without stale UI or stale IDs.
- Add cancellation, timeout, disconnect, reconnect, server rejection and stale-selection behavior. Verify queue bounds, retry order and no duplicate execution after callback or transport failure.
- Check native-only edge cases: multi-tile roots, slope/rotation, station joining, bridge/tunnel endpoints, ownership, shared orders, refit/consist aggregation and NewGRF-specific command validation.

**Exit:** every exposed command has native success/rejection/authority/persistence conformance and the Unreal state converges to a fresh native read without optimistic drift.

### P0 â€” Finish core company and transport gameplay workflows

- Map and terrain: full tile/slope display, ownership, trees/clear land, terraform, water, dynamite, land purchase and native costs/results.
- Rail: complete track pieces, depots, stations/platform layouts, waypoints, signals and variants, bridges/tunnels, electrification, ownership and build/remove/upgrade workflows.
- Road/tram: road types, tram construction, depots/stops/stations, town authority, traffic/routing, upgrades and vehicle workflows.
- Water/air: canals/locks/docks, ship depots, airport selection/layout/rotation and approach constraints; show native facility metadata and vehicle interactions.
- Vehicles: complete available engine catalogs, purchase/replace/sell/clone, consists/articulation, depot/hangar state, reliability, breakdowns, servicing, refit, cargo, group/replace management and status detail.
- Orders and time: all order kinds, wait/load/unload/refit flags, conditional/shared/depot orders, timetables, start date, pause/speed/fast-forward and feedback.
- Company/economy: finance history, loans, company information, ownership, local-authority ratings, subsidies, cargo production/acceptance, station cargo and relevant town/industry details.

**Exit:** each in-scope workflow matches classic prerequisites and consequences, reports native errors accurately and passes fixture-backed state comparisons. Native non-asset content workflows may remain in the ledger; NewGRF replacement art/assets are excluded from this phase's acceptance.

### P1 â€” Complete launcher, menus, settings and editor UX

- Match the OpenTTD launcher lifecycle: New Game, Heightmap, Scenario, Load, Highscore, Multiplayer, Game Options, Online Content, Scenario Editor, Help and Exit, with keyboard navigation and correct return paths.
- Complete map setup: scenarios/heightmaps with subdirectory browsing and preview, map size, seed, dates, generator, climate, terrain, water borders, town/industry density, rivers and other native controls.
- Complete in-game menus, toolbar/tooltips, shortcuts, window movement/stacking/closing, dialogs, query tools, confirmations, error presentation and accessibility scaling. Native finance/fleet/vehicle-purchase controls now honor the native company-valid state (v124); verify in a live editor and company session, then reconcile each native toolbar and shortcut against OpenTTD. Preserve Unreal-native camera controls without stealing classic shortcut semantics.
- Complete scenario editor and multiplayer discovery/connect/settings/lobby workflows, with OpenTTD authority kept on server for multiplayer. New-world Scenario Editor entry/transition (v119) and existing-scenario edit picker/load transition (v123) now work. Remaining editor work: native editor construction/property tools and keyboard workflows, scenario metadata/preview, test play, scenario Save/Save As/export, and reliable transitions between editor, game and launcher.
- Ensure local config/content/save paths are explicit and compatible with classic user expectations.

**Exit:** scripted keyboard-only and mouse workflows can traverse launcher, start/load a game, operate core systems and return/save/exit without dead ends; multiplayer and editor work under their defined scope.

### P1 â€” Reliability, scale and lifecycle

- Exercise small and maximum maps, large vehicle/company/entity counts, long-running saves, load/new-game transitions and repeated chunk eviction/reload.
- Establish memory, frame-time, bridge latency, command latency and convergence budgets. Profile hotspots and build region/asset LOD and pooling where measurements identify problems.
- Verify clean shutdown, reconnect, corrupt/missing save handling, incompatible content, unavailable assets, graphics settings, input devices and window/display changes.
- Add automated smoke tiers: protocol/unit, command contract, single-player fixtures, dedicated authority, Unreal UI automation and periodic visual baseline captures.

**Exit:** reliability/performance budgets pass on agreed hardware and failures recover without corrupting native state or leaving stale UI/world data.

## Execution cadence

1. Keep each change scoped to one workflow or root cause; update `Docs/PARITY_MATRIX.md`, progress log and REA review in the same change.
2. Add/extend deterministic conformance fixtures when behavior changes; run requested build/smoke/authority checks and record exact artifacts/results.
3. For visual changes capture synchronized reference and Unreal frames at matching state, map area, zoom and time. Never rate an early-loading frame as a gameplay result.
4. Re-audit partial rows against native source and runtime; do not turn an implementation description into a parity claim.
5. Continue the highest-priority P0 work: capture a clean synchronized Unreal/reference visual baseline and improve the terrain/foliage/material pipeline, while closing one native workflow gap at a time with command and authority conformance.

## Known current blockers to the requested outcome

- Current visual style is procedural and low-poly, with coarse flat terrain patches; it does not meet â€œrealistic 3D view.â€
- The native title launcher passed keyboard entry into new-game setup and live world entry. Full keyboard traversal, modal return paths, pending-command behavior and Online Content remain open.
- The parity matrix has many still-partial or missing workflows, especially editor/multiplayer, groups/autoreplace, timetable/shared/conditional orders and complete transport structures. NewGRF replacement graphics/assets and their visual fidelity are explicitly out of scope for this phase.
- A shared command bridge adds asynchronous request-slot, stale-snapshot and authority boundaries that must be proven workflow by workflow.
- No evidence currently supports 100% simulation/workflow, usability or realistic-3D presentation parity. Progress claims must remain scoped to verified behaviors; NewGRF replacement assets are excluded.






## v125-v127 scenario transition follow-up (historical status, superseded)

The v125 Play-then-Edit timeout and the absence of completed native load status were historical findings. v126 added completion reporting through OpenTTD's SafeLoad/mode-transition callback, including native failure text. v127 then verified both Editor-to-Play and Play-to-Editor using a playable 256x256 scenario fixture with a town. Continue to test native load result and transition recovery for new cases, but do not list missing LoadNamed completion or the old fixture timeout as current open defects. Broad launcher, save/load, editor, multiplayer and transport parity remain incomplete; realistic 3D presentation remains a separate open goal.
## v126 native load-completion finding

The named-load bridge holds the request slot through OpenTTD's `SafeLoad` and mode transition, then publishes native success/failure plus loader text. This is logic-only and retains the v77 shared-memory layout. Unreal reports completed loads accurately and displays OpenTTD's loader explanation on failure. OpenTTD Release and Unreal Development builds pass; Python syntax and dedicated authority smoke pass. The focused empty-scenario Editor smoke passes its catalog, terrain, dimension, company and bounds checks. Play Scenario is correctly rejected for this fixture because it has no town; the prior v125 editor-to-play claim was a false positive from accepting the queued request and map-generation change as proof. A distinct scenario with at least one town is required to verify successful play and both mode transition orders. The full single-player bridge suite also has an unrelated ship-start rejection and is not currently green.

## v127 playable scenario and Editor town workflow

The bridge adapter now supports the OpenTTD-native FoundTown command in Scenario Editor and saves named scenarios through the native Scenario directory. Unreal exposes town placement from Editor with E followed by a tile click; Save As selects scenario output when in Editor, including overwrite confirmation. The focused smoke creates the temporary playable scenario through OpenTTD itself, verifies the town entity and scenario catalog entry, then passes both Editor-to-Play and Play-to-Editor transition orders with matching 256x256 terrain. The standalone empty fixture remains Editor-only. OpenTTD Release, Unreal Development and dedicated-authority smoke pass; Python syntax passes. The full single-player smoke remains non-green at native ship start/stop, and the Unreal Editor town-placement/save workflow has compile plus native smoke coverage but still needs live in-scene verification. Broad game/editor UX parity and realistic 3D presentation remain incomplete.

## v128 verification update
The full single-player bridge smoke is green after refreshing the native fleet snapshot following clone sales; both scenario transition orders also pass. Continue with outstanding parity rows and live Unreal presentation verification. Bridge conformance remains a scoped subset, not evidence of 100% parity.

## v129 visual investigation
The live post-build view reconfirms square bright ground around houses. The adjacent-clear-tile color inference experiment had no convincing visible effect and was removed. Next isolate M_TtdTerrain texture/vertex-color contribution from house footprint geometry using a controlled capture before altering tint rules.

## v130 launcher audit (historical status, superseded by v299)
The installed classic 16.0-RC2 runtime confirmed eleven main-menu routes. At that time TTD3D went directly into a live map and lacked an equivalent launcher. v299 later added a native title launcher routing to setup, scenarios, heightmaps, editor, load, multiplayer, high scores, options, help and quit. Current launcher gaps are runtime click-through, keyboard traversal, file/options/multiplayer return paths, pending-command behavior, and the unavailable Online Content browser; see the v299 entry and current parity matrix.

## v131 completed remediation slice

- Add native custom world seed transport/readback and deterministic repeat checks: complete for new-game setup, with smoke coverage of 128x128 Arctic maps.
- Close the app-owned hidden OpenTTD helper on Unreal actor shutdown: implemented and compiled; a clean app-relaunch/file-handle check remains to be repeated after packaged runtime validation.
- Rebuild and reverify both OpenTTD modes after protocol changes: complete for windowed and dedicated Release builds, full single-player bridge smoke, focused repeat-seed smoke, and dedicated authority smoke.
- Continue P0/P1: implement launcher/start-new/load/highscore/multiplayer/settings/content/editor/help/exit navigation and return lifecycle; finish native load/save workflows and verify the v302 heightmap export dialog in a live Unreal session; expand parity inventory for all OpenTTD actions/settings; improve native data coverage, town/building footprint composition, terrain material and environmental assets; measure large-map rendering and interaction performance. Current green bridge suite is bounded and does not prove 100% game/UX parity.
## v132 launcher lifecycle slice (historical implementation notes)

- Start OpenTTD in its native intro/menu mode without creating a game: implemented through `-x` and protocol v79 mode reporting.
- Provide mode polling while no map is active and a return-to-menu transition: implemented and conformance-smoked across Menu, Normal and Editor.
- Validate deterministic seed, full single-player workflows and dedicated authority after ABI change: all pass on v79; Unreal Development, windowed OpenTTD Release and dedicated OpenTTD Release build.
- Continue launcher work: live-check the Unreal menu and every route; add multiplayer join/host, online-content discovery/download, and manuals/help; verify v301 quit confirmation, keyboard focus/navigation, OpenTTD autosave-on-exit behavior and accessible scaling; verify heightmap, scenario, save/load and editor return cases.
- Continue visual work: the native intro state currently presents no title map tiles to the Unreal renderer. Build a title-world/background path, then progress toward data-driven terrain/building/transport assets and realistic materials; measure map-size coverage and performance.
## v133 menu-state follow-up
Menu presentation was corrected to report the real native intro state and suppress in-game HUD controls. Rebuild verification and live workflow verification remain tracked separately; title world rendering, route coverage, and realistic 3D rendering remain planned.

Verification update: the v133 HUD correction builds successfully with Unreal Engine 5.6 Win64 Development. The live click-through remains blocked at the helper's Windows Firewall dialog; no permission was granted.

## v134 verified slice
Native highscore data and a launcher display are implemented and smoke-checked on protocol v80. Next launcher work remains multiplayer discovery/connect/host, online-content discovery/download, Help/manuals, navigation/focus/scale and live route validation. The full goal still requires broad gameplay/editor workflows and realistic 3D world presentation.

## v135 verified file-workflow slice
Nested OpenTTD FIOS browsing, native-path loading, scenario-mode Save As and nested scenario save/load have compiled and fixture-backed smoke coverage. Remaining file UX work includes preview/metadata, search/filter, page navigation beyond the 128-record page, save overwrite edge cases in nested paths, keyboard navigation, and synchronized live Unreal verification. v302 now covers native nested heightmap export, safe-name and stale-directory rejection, directory-bound overwrite confirmation, and native writer failure reporting; its bridge smoke passes, while live Unreal dialog acceptance remains open.

## v136 verified settings slice
One OpenTTD Game Options setting (`difficulty.vehicle_breakdowns`) now uses native read/write state via bridge protocol v81; single-player change/readback/restore and dedicated rejection conformance pass. Unreal Development and dedicated OpenTTD Release builds pass. Continue with a descriptor-driven native settings catalog and editable controls, including correct native editability/authority/persistence semantics, then expand the launcher workflows and live view verification. Full settings and UX parity remain incomplete.



## v137 verified file-catalog paging
OpenTTD FIOS lists now expose offset/total paging at 128 records per page, full exact native paths (up to 2047 UTF-8 bytes), and navigable Unreal page controls. Fixture smoke verifies 144 heightmaps without gaps or duplicates and nested paths; scenario editor load, full single-player bridge suite, dedicated authority suite, native Release builds, Unreal Development build and Python syntax pass. Keep preview/metadata, filtering/search, full save/load result reporting and live Unreal interaction in the remaining file workflow work.


## v138 visual verification correction
REA confirms native base graphics and TTD3D material/texture assets are present, but not that TTD3D resolves or uses those assets in its packaged runtime. Treat the saved June screenshot as historical. Current desktop inspection is occluded by a system firewall dialog and reports a disconnected bridge. `SetupProceduralVisuals` now logs chosen material paths and fallback flags; its changed translation unit compiles. The running Ttd3dGame process blocks full relink, so the diagnostic is not yet in the active executable. Next visual step is a clean relink/runtime material-resolution check and synchronized comparison; keep presentation quality unverified until that evidence exists.


## v139 diagnostic build path
A separate `Ttd3dGameDiag` Game target now links to `Ttd3dGameDiag.exe` without replacing a running production executable. Its Win64 Development build succeeded with the material-binding log compiled in. Use this target for the next runtime check; it does not yet verify which assets the engine resolves or how the scene looks.

## v140 OpenTTD news snapshot path

Protocol v83 adds a bounded 64-entry news feed to runtime and map snapshots. The OpenTTD bridge copies the native `GetNews()` ordering and decoded headline, calendar date, news type and style; Unreal bounds-checks and copies those records into its native snapshot. Unreal now exposes a scrollable News History panel in the native HUD with an N shortcut and native event-type labels. The smoke ABI mirror validates count, non-empty headlines and date bounds. Windowed and dedicated OpenTTD Release builds, Unreal `Ttd3dGameDiag` Win64 Development, the updated single-player new-game smoke, and dedicated authority smoke pass. Event references and click-to-object navigation, popup frequency/display/dismissal parity, disaster state/object workflows, and live Unreal interaction remain incomplete. Next, serialize news references and route history selections to native objects, then inventory and implement disaster workflows; maintain this as Partial.
Protocol v83 adds a bounded 64-entry news feed to runtime and map snapshots. The OpenTTD bridge copies the native `GetNews()` ordering and decoded headline, calendar date, news type and style, plus safe resolved tile positions for both references. Unreal bounds-checks and copies those records; the native HUD has a scrollable history and row buttons jump the camera to a valid first reference. The smoke ABI mirror validates count, non-empty headlines, date bounds, and reference tile bounds. Windowed and dedicated OpenTTD Release builds, Unreal `Ttd3dGameDiag` Win64 Development, the full single-player bridge smoke, and dedicated authority smoke pass. Alert frequency/display/dismissal parity, disaster state/object workflows, exact native click semantics, and live Unreal interaction remain incomplete; maintain this as Partial.

## v143 native new-game starting year

Protocol v84 adds `starting_year` to the native new-game request and publishes OpenTTD's configured start year in runtime state. The Unreal new-game panel accepts years 0–5,000,000 and sends the value to `_settings_newgame.game_creation.starting_year`; OpenTTD's own CalendarTime bounds reject invalid values. The full single-player smoke checks rejection of 5,000,001 and readback of 1955, and confirms the generated game date begins at 1955-01-01. The intro/menu lifecycle smoke also confirms starting-year readback while transitioning Menu -> Normal -> Scenario Editor -> Menu. Windowed/dedicated OpenTTD Release builds, Unreal Win64 Development and single-player/dedicated bridge smoke pass. Water borders, climate surface coverage, previews, and complete scenario/setup UX remain absent.

## v144 native climate coverage and water borders

Protocol v85 adds OpenTTD's 0–100 snow/desert coverage, water-border preset, four-edge mask, freeform-edge state and pending map-size exponents to new-game requests and runtime readback. Unreal initializes controls from native menu state, allows exact percentage entry plus 10% steps, gates coverage controls by climate and supports Random, Manual, Infinite Water and per-edge Manual selection. The bridge validates ranges and preset/mask/freeform consistency. Windowed/dedicated native builds, Unreal Win64 Development, full single-player smoke, dedicated authority smoke and intro/menu lifecycle smoke pass. Previews, water-border visual review, complete climate rendering and full scenario/setup UX remain open.

## v145 native economy inflation setting

Extend the native Game Options slice with `economy.inflation`, retaining OpenTTD's setting descriptor validation and snapshot as authority. At the time of this entry, a descriptor-driven catalog was still the next step. This historical follow-up was superseded by protocol v91 and the later catalog implementation; see the correction below. Key bindings, UI scale, audio, language, content, and unsupported native setting types remain open.

## v146 native disaster setting

The Game Options surface now reads and changes `difficulty.disasters` through OpenTTD and enables a native-backed user control. Smoke covers the value change/readback/restore and dedicated rejection. At the time of this entry, the descriptor catalog was still planned. It was subsequently implemented (see protocol v91 and the settings row below); remaining settings gaps are documented in the correction below. Disaster events, alerts, and response workflows remain separate work.

## v146 native disaster setting

Game Options now reads and changes OpenTTD's `difficulty.disasters`; native snapshots drive the Unreal toggle label. Smoke verifies change/readback/restore and dedicated rejection. This historical next step was superseded by the protocol v91 descriptor catalog, which currently publishes 360 integer/boolean settings and native dropdown labels. Disaster objects, alert behavior and response commands remain separate work.

## v147 runtime verification gate

Do not use the current foreground Unreal process as evidence for recent source: its executable digest predates the separate diagnostic build and its HUD identifies the legacy custom simulation. The running installed OpenTTD executable is unmodified. Validate runtime only after launching the current diagnostic target, confirming the bridge-enabled companion at the configured project build path connects with the matching protocol, and observing the native Game Options surface. A Windows Security firewall prompt appeared during the attempted capture; the agent left it untouched.


## Settings catalog follow-up correction

The v145/v146 entries above preserve the plan as it stood at that time; their descriptor-catalog follow-up is complete. The merged catalog publishes 360 integer/boolean descriptors across game, client and company scopes, including native current/default/new-game values, localized title/help, bounded dropdown labels, native editability and authority semantics. The remaining typed-catalog gap is native string/list/key-binding handling. The current bounded string slice adds only `network.client_name`; other string descriptors (including credentials and server identity), list settings, key-binding persistence, and complete reset/apply/persistence workflows remain follow-ups.


## v304 Scenario Editor town rename

Protocol v156 adds bridge support for town rename/reset through OpenTTD RenameTown, preserving the native Deity+Server command contract. The bridge accepts the action only in the local Scenario Editor and rejects networked sessions. Unreal enables the town name field only in editor mode; successful commands refresh native town detail and the directory. Smoke verifies exact name readback, a long multibyte name whose UTF-8 detail snapshot is byte-bounded, blank reset to a generated name, normal-game rejection without mutation, and dedicated-server rejection. The UI keeps the requested value until the native detail response arrives, then displays that authoritative bounded value. Live Unreal text entry and broader editor workflows remain open.
