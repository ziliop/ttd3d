# TTD3D implementation review and parity plan

Date: 2026-12-09
Scope: Installed OpenTTD reference at `D:\Program Files\OpenTTD`; TTD3D workspace source, Unreal integration, catalogs, and saved visual output.

## Executive assessment

TTD3D now includes a bridge-enabled OpenTTD 16.0-RC2 runtime as the gameplay authority, with Unreal receiving native snapshots and submitting a growing set of native commands. The older deterministic C++ simulation core still exists as a separate path and is not evidence of OpenTTD parity. The bridge and Unreal UI cover substantial but bounded workflows; the parity matrix still lists major missing or partial areas. The current procedural 3D presentation also remains far from realistic and asset-complete. The engine-adapter architecture recommended here is now implemented in part, so the main work is to close feature and interaction gaps, validate state convergence and multiplayer boundaries, and replace the placeholder presentation with reviewed 3D art. Literal 100% parity remains unproven.

**Current maturity:** substantial integration prototype with an OpenTTD-authoritative single-player bridge, broad native command families and Unreal input/HUD/rendering; incomplete for full gameplay, editor, launcher and multiplayer parity.  
**Parity status:** partial by system; no global percentage or evidence of full equivalence.  
**Visual status:** procedural world presentation with native terrain, transport and entity data. Terrain and water now have separate materials, but neither the latest terrain texture update nor the new water surface has a synchronized live visual review. Models, shoreline, vegetation, structures, animation, large-map LOD and title-world reproduction remain incomplete.  
**Architecture:** retain OpenTTD as the sole gameplay authority for the parity path; keep the standalone core explicitly separated from claims or UI that imply native behavior.

## Reference identity and evidence limits

- REA opened `D:\Program Files\OpenTTD\openttd.exe` and identified a PE x86-64 executable, SHA-256 `68d4259f8f84471b7c6687bb1bd75bcaea48b3c5f7108fa63552f48ef2a383d0`.
- REA inventoried the complete installed directory (455 filesystem entries examined; 148 content nodes, 154 occurrences, no integrity contradictions), root tree SHA-256 `9541258e4b793f0c7d72ac7f4b7a03ce9a6e136b4b3a647d75a27accf78e9898`. This confirms the shipped files and content boundary, not their runtime semantics.
- The installed folder contains `baseset`, `game`, `ai`, `lang`, and `scripts` alongside the executable. The workspaceÃ¢â‚¬â„¢s existing [OpenTTD asset catalog](OPENTTD_2D_TO_3D_CATALOG.md) identifies the inspected version as 16.0-RC2 and records base graphics/NewGRF inventory and menu strings.
- REA native function/string analysis was attempted, but provider selection failed local readiness checks: Ghidra, IDA, Hopper, and Kuna were unavailable or unconfigured. Thus this review does **not** claim binary-decompiled behavior. Its implementation findings come from the checked-in TTD3D source/catalog; reference behavior is bounded by the existing extracted catalog and OpenTTD upstream references, which should be revalidated in a configured REA session before freezing compatibility specs.
- Runtime review on 2026-12-07 corrected the initial screenshot interpretation: the startup `HighResShot` was taken at frame 6 before the native OpenTTD snapshot arrived, so that flat gray image is not valid evidence about the synchronized game view. A delayed live Unreal window capture showed the actual connected 3D scene and native status. The Unreal log confirms protocol 77, a 2048 by 2048 map, generation 3, 16,384 streamed tiles, one vehicle and 17 entities. The visible scene is still prototype-quality; camera framing, scene density, environmental depth, and materials need substantial work. The overlay in the first synchronized capture was triggered by the capture key, and a fresh startup capture showed no debugger overlay. This runtime sample validates only startup, bridge connection and rendering, not feature or visual parity.
- Fresh REA inspection on 2026-12-08 again identified the installed openttd.exe as the pinned x86-64 PE, 20,132,688 bytes, SHA-256 68d4259f8f84471b7c6687bb1bd75bcaea48b3c5f7108fa63552f48ef2a383d0. REA PE import evidence ev_ae3bd7855395eb0035c9a779e3741103e58ec6c82bdc74ced7965e4643d69f40 parsed 14 DLLs and 345 imports, including OpenGL, Winsock and WinHTTP declarations. Import tables do not establish which APIs are loaded or called at runtime.
- A fresh artifact-graph scan (ev_c2d4e7724576df92022dd0bfefbac99b92a7e019028213c72a2e913cb6061fd6) covered 153 directory entries; its bounded file probes do not establish every shipped file's byte identity.
- The current desktop capture shows the installed OpenTTD title screen with its detailed classic world backdrop and logo, but a Windows Security firewall prompt obscures its menu. That prompt was left untouched. No TTD3D game window was open for synchronized comparison, and an existing bridge-enabled workspace OpenTTD process owns the single-writer runtime path, so no destructive smoke was run against it. This pass updates reference/UI evidence but does not validate the new water material in-scene.

## What is implemented today

| Area | Evidence in workspace | Assessment |
|---|---|---|
| Deterministic core primitives | `src/sim_core/Types.hpp`, `DeterministicRng.hpp`, `CommandQueue.*` | Good foundations: strong IDs, integer tick, seeded PRNG, serialization hooks. |
| World and terrain | `WorldMap.*`, `TerrainMeshBuilder.*` | Procedural compact map and mesh generation; not OpenTTD map generation, climates, scenario rules, or scale. |
| Rail | `TrackNetwork.*`, `TrainKinematics.*`, `SignalPathfinder.*` | Basic directed edges, trains/orders, simplified block occupancy/signals and A* routing. |
| Economy/stations | `CargoEconomy.*`, `StationManager.*` | Selected cargo payout, inflation and station rating/catchment behaviors. |
| Road | `SimulationEngine.*` road state and road rendering | Basic tile route and bus/truck entities; not complete road pathfinding, traffic, collision, congestion, or full road-stop semantics. |
| Save/load | `SimulationEngine` serialization and tests | Own TTD3D binary format; not OpenTTD save compatibility, migration, autosave workflow, or established safety guarantees. |
| Unreal presentation | `ue_project/Source/Ttd3dGame`, `src/presentation_3d` | Procedural models, instancing, camera, placement tools, Slate windows, starter map. The UI and game loop are custom and partial. |
| Tests | `tests/` | Broad unit coverage of the implemented model; tests establish internal consistency, not equivalence to OpenTTD. No tests were run for this review. |

## High-priority correctness and architecture findings

1. **A separate simulation guarantees drift unless every edge case is reproduced.** The core owns simplified data models and formulas. NewGRF-defined vehicles, cargo, industries, callbacks, town rules, orders, pathfinding and vehicle-specific physics cannot be covered by a handful of hardcoded tables. The asset catalog itself lists downloaded NewGRFs (UK train/road sets, stations, tracks, industries), but TTD3D does not load those as authoritative gameplay definitions.
2. **The published compatibility catalog is stale or internally inconsistent.** [OPENTTD_2D_TO_3D_CATALOG.md](OPENTTD_2D_TO_3D_CATALOG.md) labels several items missing while later source now contains BusStop/TruckStop/TownPark/TallFlats/Broadleaf models and UI lists for options/towns/industries/road vehicles. Conversely, Ã¢â‚¬Å“implementedÃ¢â‚¬Â visual meshes do not mean the corresponding simulation actions or behaviors exist. Replace binary status labels with separate simulation, command, UI, rendering, and verification status.
3. **Multiple presentation integrations create split-brain risk.** There is a game application in `ue_project/Source/Ttd3dGame` and another Unreal plugin bridge in `src/presentation_3d/unreal`. Pick one supported integration and make the other a thin module or remove it from the build; otherwise fixes and features can diverge.
4. **Feature breadth is far below classic OpenTTD.** The catalog explicitly defers ships/aircraft, while current source is centered on train and road vehicles. Complete parity also requires airports/aircraft, docks/ships, rail variants, bridges/tunnels/waypoints, full stations, landscape tools, towns/industries, company/competitor logic, events, settings, scenarios, AI/script support, multiplayer/network commands, and broad management windows.
5. **UI parity is not achieved by adding more buttons.** OpenTTDÃ¢â‚¬â„¢s interaction model depends on dense, persistent, resizable information windows, toolbar/tool semantics, context menus, vehicle orders and details, map views, directories, alerts, keyboard shortcuts, transparency/highlight overlays, and localization. The current Slate HUD is a custom subset; several directory views are text dumps, and the options panel is not proof of settings parity.
6. **Ã¢â‚¬Å“Realistic 3DÃ¢â‚¬Â is still a prototype visual.** The captured scene has sparse repeated buildings, simple geometry, flat terrain, no visible transport network, and no environmental depth. Models in code are procedural primitives; visual presence is not yet content identity, animation, scale accuracy, material quality, lighting, weather, vegetation variety, or readable large-map behavior.
7. **The clean-room spec is not a sufficient source of truth.** `Docs/TTD_SIM_SPEC.md` claims exact reference formulas, but it is a hand-maintained narrow slice with no attached per-claim REA evidence or versioned reference mapping. Constants can vary by game settings, vehicle type, cargo definitions and NewGRF. Every claimed equivalence needs an executable oracle comparison against the installed version and an explicit scope.

## Parity model to adopt

Track each feature through five independent layers:

1. **State/rules:** authoritative state transitions and save representation.
2. **Command:** valid actions, validation, cost, errors, determinism and multiplayer ordering.
3. **Information/UI:** every view, field, selection, shortcut, navigation path and feedback message.
4. **Presentation:** 3D asset/animation plus overlays and interaction affordances that preserve the 2D viewÃ¢â‚¬â„¢s information density.
5. **Evidence:** reference version, scripted comparison, runtime observation, automated test and unresolved cases.

Ã¢â‚¬Å“100%Ã¢â‚¬Â should be defined as feature-matrix completion plus behavioral conformance for a named OpenTTD release, content set, settings profile and platform. NewGRF compatibility and multiplayer parity need explicit inclusion or exclusion. An unbounded Ã¢â‚¬Å“all OpenTTD everÃ¢â‚¬Â target is not testable.

## Full remediation plan

### Phase 0 Ã¢â‚¬â€ Freeze the target and measure the gap

- Decide whether parity or an independent transport sim is the product. For the stated 100% goal, select the engine-adapter route.
- Pin the reference build (installed 16.0-RC2 per the existing catalog), base graphics, NewGRFs, config, scenario, language, resolution and input device. Hash all reference files.
- Configure a supported REA native provider and continue the binary/runtime investigation. Prefer instrumented/source-level analysis of the exact matching OpenTTD source revision if available; compare that source to the installed executable and retain REA Evidence IDs.
- Create a feature matrix from OpenTTD menus, commands, vehicle types, windows, settings, save/scenario paths, content sets and multiplayer. Give each row owner, priority, expected behavior, test case, evidence and status.
- Capture reproducible workflows in the classic client: new game, save/load, map generation, rail and road construction, orders, cargo delivery, finance, station/industry/town windows, settings, failures, pause/speed, and content/NewGRF setup.

### Phase 1 Ã¢â‚¬â€ Choose and stabilize the authoritative engine

- **Recommended:** integrate the matching OpenTTD core and preserve its command/tick/state machinery. Build a narrow adapter that consumes immutable game-state snapshots and translates UI actions into native commands.
- Keep OpenTTD state mutation on its simulation thread. Publish versioned snapshots/events to Unreal; never allow rendering code to mutate game state directly.
- Build an adapter boundary for tiles, slopes, tracks, roads, stations, industries, towns, vehicles, cargo, signals, ownership, commands and errors. IDs must be stable across snapshot frames and save/load.
- Record/license the upstream GPL obligations and asset licenses before distributing a derivative. Keep provenance and version notices with every bundled asset.
- If the team rejects OpenTTD engine integration, formally reset the goal to Ã¢â‚¬Å“inspired-by subsetÃ¢â‚¬Â; continue the custom core only with a bounded, prioritized feature set, since parity cannot be promised.

### Phase 2 Ã¢â‚¬â€ Establish a conformance harness

- Run both reference and candidate from the same seed/settings/scenario and command log. Compare per-tick dates, money, construction results, vehicle positions/orders, station cargo/ratings, industry production and save/load state.
- Capture command acceptance/rejection, costs, error text, affected tiles and UI outcomes. Use golden scenarios and minimized reproductions for each mismatch.
- Add save/load continuation checks, deterministic replays, long-run economy/industry tests and multiplayer synchronization checks where included.
- Separate tests into engine semantics, adapter mapping, UI workflows, visual readability, performance and content compatibility. A passing mesh/unit test must never imply game feature parity.

### Phase 3 Ã¢â‚¬â€ Complete gameplay breadth

- Inventory and expose every native game system through the adapter: rail/road/water/air, stations and orders, depots, signals and path reservations, vehicles and consists, cargo, industries, town growth, finance, company management, construction/terraforming, disasters/events, settings, scenarios, AI/scripts, multiplayer and NewGRF.
- Remove placeholder fixed assumptions from `SimulationEngine` if it remains: fixed cargo table, map size, starter layout, basic vehicle types, route model and simplified economy must be data-driven and settings-aware.
- Implement the full command surface, including preview/build/remove, drag, autorail, bridges, tunnels, waypoints, depots, station variants, airport/dock, demolition, ownership/permissions and scenario/editor operations.
- Add complete searchable/sortable directories and detailed windows for every vehicle/station/company/town/industry plus history, cargo, ratings, orders, schedules, timetables, finances and graphs.

### Phase 4 Ã¢â‚¬â€ Rebuild the 3D world as a faithful presentation

- Preserve OpenTTDÃ¢â‚¬â„¢s tile grid and discrete track geometry as canonical; render 3D meshes from authoritative tile/track state. Use splines only as a visual interpolation layer that cannot change route semantics.
- Cover terrain/climates, water/coast, all track and road pieces, bridges/tunnels, stations/stops, airports/docks, industries, town building stages, landmarks, trees, vehicles and cargo with recognizable, varied, animated assets.
- Match scale, orientation, slopes, clearances, vehicle consists, signal states, cargo loading, smoke/lights, day/night and weather while keeping text/icons crisp and readable.
- Provide camera modes: classic isometric-like strategic angle, free orbit, top-down, vehicle follow and first-person/near-ground optional. Add map-wide minimap, zoom levels, visibility culling/LOD, transparent obstruction controls and overlays for ownership, routes, cargo, station catchment, signals and terrain height.
- Profile large worlds early. Replace full-world per-frame mesh rebuilds with chunked terrain, dirty-region updates, instancing, async generation and distance-based LOD. Keep simulation deterministic and independent of render frame rate.

### Phase 5 Ã¢â‚¬â€ Reproduce user experience and product workflows

- Port the toolbar/window vocabulary and task sequences, adapting layout only after users can complete the same tasks with the same number of decisions and equivalent feedback.
- Implement settings persistence, key rebinding, localization, accessible text scaling, tooltips, context menus, window stacking/docking, notifications, confirm/cancel, undo where available, screenshots, autosaves, save dialogs, scenario/new-game dialogs and content manager.
- Preserve keyboard shortcuts and pointer semantics; add controller support only as an additional layer. Ensure camera gestures do not conflict with tile selection/build tools.
- Add tutorial/help and error feedback for blocked/invalid placement, ownership, affordability, slope, clearance, pathing and vehicle order failures.

### Phase 6 Ã¢â‚¬â€ Content, performance, release gates

- Decide NewGRF compatibility scope. For parity, load definitions and callbacks through OpenTTD, and map graphics to 3D replacements or faithful fallbacks without changing gameplay IDs/rules. Keep user-selected content order and save metadata intact.
- Define low/medium/high visuals and measure frame time, simulation tick time, memory, load/save time and input latency on representative small and maximum worlds.
- Release only when every in-scope feature-matrix row has reference evidence, automated conformance coverage, a UI workflow check, and visual validation. Publish known gaps and unsupported content rather than presenting a prototype checklist as completion.

## First implementation backlog (ordered)

1. Decide on OpenTTD-core integration; write the engine/Unreal adapter contract and thread/snapshot ownership rules.
2. Fix the inventory/catalog so every row distinguishes simulation, command, UI, render and verified status; reconcile it with current code.
3. Generate a version-pinned reference behavior package with REA evidence and controlled classic-client captures.
4. Build the command-log differential harness and one end-to-end rail cargo scenario, including build errors, orders, delivery, finances, save/load and replay.
5. Implement state snapshot/render adapter for terrain, rail, road, stations, industries and all vehicle classes without gameplay approximation.
6. Replace the starter-only scene with full-world chunked rendering, minimap, overlays, LOD and robust selection/build feedback.
7. Complete management UI and all transport types, settings, scenario/save workflows, content support and localization.
8. Run the complete conformance matrix and performance pass; do not claim full parity before every declared scope is green.

## Acceptance criteria for a 100% claim

- A pinned reference build and content/config profile are named.
- Every in-scope feature is enumerated and has no missing/partial rows.
- The same scripted command sequences produce equivalent state changes, costs, errors, dates, vehicle behavior, cargo/economy and save/load continuation.
- All classic task workflows can be completed with equivalent information and feedback, including accessibility and keyboard paths.
- Every world entity/state has an intentional 3D representation and all gameplay-critical overlays remain readable at every camera/zoom mode.
- NewGRF, multiplayer, scenario/editor and save compatibility are either verified or explicitly excluded from the claim.
- Large-world performance meets published frame/tick/load/save budgets on supported hardware.

## REA and reference source notes

- REA target open: installed `openttd.exe`, SHA-256 above, PE x86-64.
- REA installed-directory inventory: Evidence `ev_de18a236a1c04963e5798e5c9945194e5afdb6870abec06f598bd8ecff7c67de` (complete directory inventory projection); root inventory Evidence `ev_42fcf2d904605bc461fedc007fc715f5bb56e6121e9f639abad5c83062d92c6b`.
- REA `search_strings` attempt: provider unavailable because no native provider passed readiness checks; no executable-string/function analysis was completed.
- Existing extracted reference data: `tools/extracted_openttd_ref/openttd_inspection_summary.json` and [OPENTTD_2D_TO_3D_CATALOG.md](OPENTTD_2D_TO_3D_CATALOG.md). Their claims are prior workspace artifacts, not a substitute for retained REA evidence in this review.
- Upstream references used to sanity-check two version-sensitive implementation assumptions: [OpenTTD ground vehicle speed update](https://github.com/OpenTTD/OpenTTD/blob/master/src/ground_vehicle.hpp), [ground vehicle acceleration](https://github.com/OpenTTD/OpenTTD/blob/master/src/ground_vehicle.cpp), and [tick duration issue/merge history](https://github.com/OpenTTD/OpenTTD/issues/10205). Verify against the pinned installed build before treating upstream `master` as the installed version.

## Remediation execution status (2026-12-06)

The approved remediation has pinned and built OpenTTD 16.0-RC2 (commit `f6c54ba09e4c1d17eaad5fbbc0242beb0773915e`), added a v20 game-thread shared-memory snapshot protocol, and connected an Unreal native viewport prototype with a native status strip showing OpenTTD date, local-company finance, pause and speed. Native command responses now use OpenTTD's registered command callback for executed commands and final cost. The repeatable [bridge smoke harness](../tools/ttd3d_bridge_smoke.py) verifies a live generated map, typed 128x128 snapshot, date/company/pause/speed metadata, server restart epoch change, native pause/resume and fast-forward/normal-speed behavior, successful native construction and removal workflows, and dedicated-mode rejection of local controls and construction. A named mutex serializes clients; server epochs handle process restart, map generations invalidate same-dimension cache after map replacement, and the viewport retains a bounded 3x3 chunk neighborhood. The Unreal Editor target compiles, but the Unreal actor has not yet been verified consuming a live OpenTTD process, full save/load dialogs and an end-to-end gameplay trace have not been verified. The fallback 3D asset mapping is generic and major game systems/workflows remain unsupported. This does not establish gameplay or UX parity. See [REMEDIATION_PROGRESS.md](REMEDIATION_PROGRESS.md) and [PARITY_MATRIX.md](PARITY_MATRIX.md) for measured progress and remaining work.





## Current execution status (2026-12-07, v94)

The earlier progress record above is a historical checkpoint. The current implementation pins and builds the matching OpenTTD 16.0-RC2 source and uses OpenTTD as the native simulation authority in the Unreal viewport. The bridge has advanced to protocol v77 and now exposes a broad but incomplete native command/workflow slice: map generation settings and scenario/heightmap loading; terrain modification and demolition; selected rail, road, station, signal, dock and airport construction; vehicle catalogs, purchase, refit, orders, timetable, lifecycle and sale; finance and entity directories. Single-player smoke covers these bridged flows and dedicated smoke checks that local operations are rejected. Protocol v76 additionally carries clear-ground subtype/density and snow/desert/rainforest surface metadata. Windowed/dedicated OpenTTD builds and Unreal Development builds pass, as do focused climate metadata and full bridge smoke traces. Live Unreal inspection confirms that an Arctic map presents snow-colored clear terrain, and native construction palette actions are visible; live checks switch Rail, Road, Water/Air and Terrain lists and select Road Tunnel.

The v91 live view also provides direct evidence that the visual goal is not met: tile surfaces remain large and flat, forest ground can remain green against snow, trees and buildings are simple procedural meshes, and the map lacks the material, environmental and animation detail expected of a realistic 3D presentation. The custom TTD3D simulation remains in the repository as a prototype/fallback and must never become a second authority in native mode. The shared-memory adapter is a working vertical slice, not yet a complete event/state contract: viewport snapshots are bounded/paged, many state domains and command families are absent, and full OpenTTD windows, inputs, content setup, save/editor, multiplayer, AI/GameScript and NewGRF behavior are not represented.

### Next execution gates

1. **Stabilize the adapter contract:** document thread ownership, snapshot freshness/completeness, stable IDs, map-generation invalidation, command results and restart behavior; add exhaustive schema/version checks and entity/tile pagination before widening workflows.
2. **Close state/command parity by subsystem:** extend the parity matrix into executable cases and implement missing state plus native command translation for every in-scope system. Prioritize construction/preview, full rail topology, road/tram, water/air, vehicle/consist/depot, station/cargo, company/economy, settings, save/load and scenario/editor paths; add multiplayer, AI/GameScript and NewGRF only with explicit scope and native authority preserved.
3. **Match task workflows:** use classic-client captures and a task checklist for each toolbar, window, shortcut, directory and error path. The current compact Unreal panels are not equivalent to OpenTTD's information-dense, resizable windows; build navigation, sorting/filtering, persistence, localization, tooltips and cancel/error handling alongside the adapter.
4. **Replace prototype presentation:** render the complete native world in dirty-region chunks; add accurate tile/corner geometry, climate and water materials, terrain detail, vegetation/building/facility/vehicle assets, animations, LOD/culling and critical overlays. Validate each asset and gameplay-readable overlay against the same OpenTTD scenario at strategic and close camera distances.
5. **Gate scope claims on conformance:** compare identical seed/settings/scenario plus command logs, state snapshots, costs/errors, vehicle/order/cargo/economy outcomes and save/load continuation. Add classic-vs-3D UI task checks, representative maximum-map performance budgets, and documented NewGRF/multiplayer/content boundaries. Full parity remains unproven until every declared in-scope row passes.

v92 adds Unreal rail/road tunnel tools calling OpenTTD's native BuildTunnel command; both OpenTTD targets, Unreal Development, full single-player smoke and dedicated authority smoke pass. Smoke constructs valid rail and road tunnels, verifies both portal tiles from native state, removes each through native ClearArea, and confirms dedicated rejection. Unreal does not yet model or render the 3D tunnel portal/track continuation, and bridge construction remains absent. Current machine evidence is recorded in [REMEDIATION_PROGRESS.md](REMEDIATION_PROGRESS.md); the subsystem coverage and priority table is [PARITY_MATRIX.md](PARITY_MATRIX.md). The approved goal remains active and these gates are unfinished.


v93 follow-up: live runtime showed the classic construction toolbar hidden on native-view entry, making v92 tunnel buttons unreachable despite being present in that toolbar. Added direct Rail Tunnel and Road Tunnel actions to native HUD. Unreal Development compile succeeds. Live native-view screenshot confirms both direct tunnel buttons are visible; clicking Rail Tunnel selects the native Build Rail Tunnel tool while the native connection remains live. The rest of the construction toolbar remains inaccessible in native view. Screenshot also confirms the 3D view remains low-detail, with flat surfaces, sparse faceted foliage, blocky buildings and no tunnel portal geometry.


v94 adds a persistent native-view construction entry point with dynamic Rail, Road, Water/Air and Terrain lists for currently bridged actions. Live Unreal inspection confirms all category lists populate, category switching works, and Road Tunnel selection updates the native tool status. The palette sits below the native-view guidance text. Unreal Development compiles. Bridge/waypoint parity, native previews, NewGRF transport variants, remaining construction UI, and realistic infrastructure/world presentation are still outstanding.


v95 adds tunnel endpoint metadata to the existing v77 tile ABI and a separate Unreal procedural portal mesh. The bridge publishes each paired endpoint's native tile index and direction/transport/tunnel/climate flags. The full single-player smoke passed reciprocal endpoint and rail/road type assertions, tunnel removal, and the complete existing bridge workflows; windowed OpenTTD Release and Unreal Development builds succeeded. The portal is arched masonry with a dark aperture and does not yet include a tunnel throat or track/road continuation. It has not yet been inspected in a live Unreal scene, so geometry, orientation, terrain contact and occlusion remain unverified visually. It does not close realistic world presentation or full construction/gameplay/UX parity.


v96 adds a slope-aware visual approach on native tunnel entrance tiles: paired rails with sleepers for rail tunnels and asphalt for road tunnels. The direction comes from the paired native endpoint; edge height comes from native tile corner heights. Unreal Development compiles. Live Unreal inspection confirms the 3D viewport is active and connected, but its visible region contained no tunnel, so the new portal/approach contact remains unverified. The capture also confirms that broad low-detail terrain tiles, simple houses and sparse stylized foliage still fall short of realistic presentation. Tunnel interiors, full-span presentation, bridge rendering and broader visual parity remain open.


v97 removes synthetic lawn display pads and three raised hedge borders from the fallback town-house meshes, replacing them with a small muted foundation. The regression suite passes all 50 cases / 263,717 assertions, Unreal Development compiles, and a live native town view confirms that the bright green platforms are gone. This improves contact with native terrain but does not provide realistic or OpenTTD-authentic architecture: visible houses remain low-detail procedural forms, and broad terrain patches, stylized foliage, and missing NewGRF assets remain major gaps.


v98 publishes OpenTTD field stage, farm ownership and all four fence-edge codes using the existing v77 tile-record fields. Unreal renders crop-stage colors, farm-aligned furrows and fence geometry matched to tile-edge heights. Both OpenTTD Release targets and Unreal Development compile; single-player bridge smoke passes with stage/fence range checks and dedicated smoke confirms local authority rejection. The first single-player attempt tripped the existing expected-rail fixture check, while retry passed. Field visuals have not been inspected in a representative live Unreal view. The work remains a procedural presentation layer: native crop sprites, slope-specific fence assets and realistic land detail are absent, and the broad terrain/material, world asset, complete UX and parity gaps identified above remain unresolved.


v99 adds native rail and road bridge workflows through `Commands::BuildBridge`, including drag endpoints, transport and selectable native bridge ID. OpenTTD remains authoritative for placement, availability, cost and validation. The bridge endpoints now publish reciprocal links, transport and bridge type without changing protocol v77; Unreal builds a procedural deck from paired endpoints in the current snapshot. Single-player smoke successfully builds and clears both transport types and checks endpoint/type metadata; dedicated smoke confirms local requests are rejected. The live UI pass exposed an unreachable drag path in the native input handler; after repair the selected tool reaches OpenTTD placement validation. The manual attempt used endpoints snapped to one tile and was rejected, so bridge geometry has not been visually confirmed in a successful live scene. Bridge-span completeness across region snapshots, exact bridge/NewGRF assets, the native bridge picker/preview and broad functionality/UX parity remain unresolved.
### v99 bridge adapter and authority follow-up

Rail and road bridge requests now reach OpenTTD's `BuildBridge` command with native endpoints, bridge type and transport. OpenTTD remains authoritative for availability, placement, affordability and construction. Smoke coverage verifies both transports' reciprocal endpoints/type metadata and native removal, and dedicated mode rejects bridge construction. Unreal shows procedural bridge spans from native tile state; the result is still an approximation without native/NewGRF bridge graphics or classic cost/speed preview. A live successful Unreal span render remains unverified. The dedicated harness now refuses to attach when another process owns the single-writer bridge mutex, preventing false authority results caused by a stale windowed OpenTTD process.

### v100 native world streaming

Unreal now prefetches missing 128x128 tile regions within the camera's 3x3 neighborhood before requesting the fleet snapshot. Chunk eviction follows camera focus, rather than the prefetch request origin, so a far-corner request does not evict the opposite visible neighbor. This addresses the obvious adjacent-region boundary in the previous streaming path and enables complete local bridge-span pairing when both endpoints are inside that neighborhood. The Unreal Development target compiles. The runtime interaction and performance still need measurement; this is a local streaming improvement, not whole-map 3D rendering, LOD, or validated large-map performance.

### v101 native house roots and footprints

OpenTTD tile snapshots now expose each house's construction stage, north/root tile, footprint class and church/stadium flags using the existing v77 TileRecord. Unreal only instantiates at root tiles, offsets the instance to the center of 1x1/2x1/1x2/2x2 buildings, scales it to the footprint, maps stage to vertical scale, and uses the existing special church/stadium models. This removes duplicate full-sized models on multi-tile house subtiles and keeps building class/footprint tied to native state. The conformance harness checks root metadata; both native builds, Unreal Development, single-player and dedicated traces pass. A live standalone review confirms the connected native town scene is rendering. Existing house meshes remain stylized, and exact OpenTTD/NewGRF graphics, real building-stage geometry and realistic architecture remain unimplemented.

### v102 road/tram presentation

OpenTTD exposes road and tram as separate four-bit `RoadBits` masks. The previous bridge exported only their union, so the renderer could show the asphalt topology but not identify tram track. The existing tile record's `signal_reserved` field now carries the tram mask on road tiles; its meaning is disjoint from rail signal data, and record size/version remain unchanged. Unreal draws inset twin rails along those native segments and drapes asphalt endpoints to native tile-edge corner heights. The native and Unreal builds plus single-player/dedicated bridge smokes pass. Vanilla smoke snapshots had zero tram tiles, so tram packing/rendering still lacks a content-backed in-game comparison; realistic road and tram materials, markings, crossings and NewGRF road sets remain unimplemented.

### v114 native vehicle cloning

The classic vehicle depot workflow's clone action delegates to OpenTTD `Commands::CloneVehicle`, with `share_orders` controlling whether the new primary vehicle copies or shares the order list. TTD3D adds request kind 60 without changing the shared record layout/version and submits through the normal asynchronous command callback. Its fleet panels enable copy-orders/share-orders actions for a selected vehicle only while OpenTTD reports it inside a depot/hangar. The smoke confirms copied order records, identifies the shared clone by mutating its orders and observing the source list change, restores the order list, and sells the clones; dedicated mode rejects the command. This verifies the core native semantics for a vanilla ship. UI discoverability/interaction, train consist details, callback errors, NewGRF vehicle edge cases and precise classic window parity still need live review.


### v115 startup overview framing

The startup map overview is an independent bridge response, so waiting for a later tile update could leave the initial camera on its first local chunk. The response handler now applies the overview focus immediately when native tiles are present, scoring town/industry/station/rail/road content and honoring sampled elevation. A featureless overview centers on the map. Standalone runtime evidence: protocol 77, native map 2048x2048, 16,384 tiles, 4096 overview cells, selected cell (32,32), features 0x015d, score 1205. Both Unreal targets compile. This is a camera/framing correction only; no claim of realistic asset quality or full OpenTTD parity.

### v116 live camera composition finding

Screenshot inspection after the v115 successful overview response shows that selecting a feature-bearing overview cell is not sufficient: cell (32,32) still presents mostly shoreline and trees, with repeated flat terrain patches and faceted tree assets. A set house bit means only one or more sampled tiles contain that type, not useful town density. Next camera work should target nearby native town/entity coordinates or score local feature density and frame the whole cluster. This reinforces the larger gap: the current scene is a procedural low-poly renderer, not yet a realistic world presentation.

### v117 native town-centered startup view

The native nearby entity snapshot already carries town center tile, population, and house count. Startup reframe now prefers the nearby town with the greatest population/house score and uses overview elevation for its center; overview feature selection remains a fallback when the active chunk has no town. Fresh standalone log: Brondinghead, population 2,270, 48 houses, tile (103,111). The synchronized live screenshot shows the town grid and nearby fields/football ground, correcting the previous shoreline-dominated composition. Editor and standalone targets build. The visual result remains low-poly and tile-like and does not satisfy realistic 3D fidelity.

### v118 native terrain tint continuity

A synchronized Brondinghead capture showed hard colored squares around native house tiles. Terrain vertex color is now interpolated from adjacent native natural-ground/house/tree/industry/object classes at shared tile corners. Rail, road, station and water preserve their hard boundaries. An initial interpolation of every class made road tiles visually collapse, so transport/water colors are excluded. The final live screenshot retains legible native roads while softening land/house boundaries. Both Unreal targets build; live protocol-77 snapshot and town focus remain healthy. Unreal's Python `get_used_textures` returned an empty list for `M_TtdTerrain`, but the Material Editor graph visibly contains existing texture sample nodes; the attempted asset edit was reverted byte-for-byte, so it is not treated as a finding or code change. Remaining art quality is low-poly and not realistic.

### v119 native Scenario Editor transition

TTD3D's native game menu now submits `StartScenarioEditor`, and the bridge requests OpenTTD's `SwitchMode::Editor` so OpenTTD creates the editor world. Conformance evidence: single-player new-game smoke observed generation 4 to 5, a populated tile snapshot, and no active company; dedicated mode rejected the local editor request. The Arctic terrain assertion was moved before the mode transition because editor world replacement invalidates the prior generated map's surface metadata. Windowed/dedicated OpenTTD and Unreal standalone/editor Development targets compile; smoke Python syntax passes. This is an editor entry and mode transition only. Scenario editing tools, metadata, test play, save/export, return paths, and the complete launcher remain partial or absent. It does not materially close the realistic-3D or full UX parity gap.

### v120 REA reference inventory and native tree rendering

REA re-inspected the installed OpenTTD directory. Coverage is complete for 455 entries with root digest `9541258e4b793f0c7d72ac7f4b7a03ce9a6e136b4b3a647d75a27accf78e9898` and no integrity contradictions; this is inventory evidence, not runtime semantics. The native tile bridge already preserves the tree type, growth/count/ground and climate flags. The renderer previously reduced type selection to its low bit and rendered only evergreen/broadleaf fallback meshes. It now routes desert tree records to a cactus silhouette, rainforest/subtropical families to a palm fallback, subarctic types to conifer, and remaining types to broadleaf/evergreen choices. New meshes have geometry validity coverage; all 50 C++ cases (331,559 assertions) and Unreal standalone/Editor builds pass. Limitation: silhouettes remain stylized procedural geometry; there is no screenshot review, texture/material variation, native sprite reconstruction, NewGRF model mapping or per-tree animation. This improves climate readability but is a small visual increment, not realistic 3D parity.

### v121 live renderer review and smooth normals

The live Unreal build connected to the bridge-enabled OpenTTD simulation and was captured at strategic and closer zoom. The scene showed a settlement/field context, but faceted tree crowns, square ground patches, low-detail detached house proxies and weak road markings remain clear mismatches. `AppendEllipsoid` was producing flat normals because its UV triangles duplicate their vertices; it now computes analytic ellipsoid normals and the evergreen/broadleaf crown meshes have higher tessellation. A mesh regression assertion checks smooth crown-pole normals. C++ tests pass (50 cases, 346,920 assertions), and both Unreal Development targets build. A post-build screenshot confirms smoother rounded foliage in the live native view. This is a shading improvement only; the screenshot still does not meet the realistic world target.

### v122 house plot investigation

A hypothesis that the conspicuous house-tile ground pads came from the small difference between house and clear-grass base tints was tested by making the two colors identical. Both Unreal targets compile, but a synchronized live capture still shows tile-sized green pads beneath houses. The mismatch remains open and the tint edit is not credited as a visual fix. Further tracing must separate house footprint geometry, color blending and terrain texture/macro variation using captured native tile/color data at isolated and multi-tile house sites.

### v123 existing scenario edit workflow

The Unreal game menu and live picker were inspected through the native window. Ã¢â‚¬Å“Edit Existing ScenarioÃ¢â‚¬Â¦Ã¢â‚¬Â opens a scenario-only catalog headed Ã¢â‚¬Å“Edit OpenTTD ScenarioÃ¢â‚¬Â; selecting the 64x64 fixture is accepted by the connected OpenTTD process. The bridge request distinguishes edit from play without changing protocol layout: edit requests resolve to `SwitchMode::LoadScenario`, while play requests retain `SwitchMode::LoadGame`. The fixture smoke asserts a readable populated map and no company after editor load. Both Unreal targets and bridge-enabled OpenTTD build; the file-catalog smoke passes. This does not implement editor tools, scenario metadata/preview, test play, Save/Save As/export, editor/game return flow or full launcher parity. The 3D scene remains far below realistic world fidelity.

### v124 no-company HUD authority

The live native editor view reports no active company but the side rail still exposed company finances, vehicle purchase actions and train/road fleet actions. Those native HUD controls now derive visibility from OpenTTD's `bCompanyValid` snapshot; company-only purchase entries are also hidden in the rail/road toolbar and native construction palette, while map, terrain and infrastructure tools remain. Standalone and Unreal Editor Development targets compile. The fixture-backed native smoke continues to pass the scenario edit transition and asserts no company. Runtime presentation after rebuild remains unverified: the restarted standalone client stayed on its custom simulation screen with Ã¢â‚¬Å“Connecting to bridge-enabled OpenTTD,Ã¢â‚¬Â so it did not reach the updated native HUD. The prior screenshot establishes the mismatch before the change, not successful visual verification after it.

### v125 scenario-load conformance correction

The former fixture README incorrectly described the scenario as 64x64; its native dimensions are 256x256. The initial harness also treated request acceptance plus generation change/nonempty tiles as a successful load. It now checks dimensions, editor company validity, tile bounds and a terrain fingerprint. With LibLZMA, ZLIB and LZO configured, the OpenTTD Release build succeeds. In the bridge smoke, loading the fixture into Scenario Editor from an editor state passes at 256x256, differs from the generated heightmap, and has no company/out-of-bounds tiles; starting Play Scenario then reproduces the fixture terrain. Python syntax and the smoke pass. Reversing the order (Play then Edit) timed out at request 13 while response remained 8/status 4; unrestricted mode switching remains unverified. LoadNamed still acknowledges a queued transition rather than publishing eventual SafeLoad success/failure to Unreal.
## v126 native load-completion finding

The named-load bridge holds the request slot through OpenTTD's `SafeLoad` and mode transition, then publishes native success/failure plus loader text. This is logic-only and retains the v77 shared-memory layout. Unreal reports completed loads accurately and displays OpenTTD's loader explanation on failure. OpenTTD Release and Unreal Development builds pass; Python syntax and dedicated authority smoke pass. The focused empty-scenario Editor smoke passes its catalog, terrain, dimension, company and bounds checks. Play Scenario is correctly rejected for this fixture because it has no town; the prior v125 editor-to-play claim was a false positive from accepting the queued request and map-generation change as proof. A distinct scenario with at least one town is required to verify successful play and both mode transition orders. The full single-player bridge suite also has an unrelated ship-start rejection and is not currently green.

## v127 playable scenario and Editor town workflow

The bridge adapter now supports the OpenTTD-native FoundTown command in Scenario Editor and saves named scenarios through the native Scenario directory. Unreal exposes town placement from Editor with E followed by a tile click; Save As selects scenario output when in Editor, including overwrite confirmation. The focused smoke creates the temporary playable scenario through OpenTTD itself, verifies the town entity and scenario catalog entry, then passes both Editor-to-Play and Play-to-Editor transition orders with matching 256x256 terrain. The standalone empty fixture remains Editor-only. OpenTTD Release, Unreal Development and dedicated-authority smoke pass; Python syntax passes. The full single-player smoke remains non-green at native ship start/stop, and the Unreal Editor town-placement/save workflow has compile plus native smoke coverage but still needs live in-scene verification. Broad game/editor UX parity and realistic 3D presentation remain incomplete.

## v128 full single-player conformance restored

The earlier v127 note about ship start/stop is superseded. The smoke had checked a stale fleet snapshot after selling cloned ships; it now requests a fresh authoritative fleet snapshot before validating the original ship. Full single-player bridge smoke passes, including ship start/stop, additional ship purchase/sale, native construction, orders/timetable, airports/aircraft, and vehicle workflows. The playable scenario tests pass in both Editor-to-Play and Play-to-Editor order, and dedicated authority rejects local commands. No Unreal runtime verification or 3D fidelity claim follows from bridge smoke; the broad parity and realistic-presentation gaps remain.

## v129 house-ground artifact remains unresolved

A live, synchronized Unreal capture of the native town still shows bright tile-shaped ground around houses. An attempted neighborhood tint inference from adjacent native grass-clear tiles compiled, but the next live capture showed no convincing improvement, so that code was removed. The cause is not established by source color logic alone; inspect the terrain material's texture/vertex-color composition and the native house footprint records separately before another visual change. No visual parity claim is made; building and terrain remain stylized.

## v130 classic launcher runtime comparison

A live read-only view of the installed OpenTTD 16.0-RC2 main menu shows eleven launcher routes: New Game, Play Heightmap, Play Scenario, Load Game, Highscore Table, Multiplayer, Game Options, Online Content, Scenario Editor, Help & Manuals, and Exit. The native TTD3D runtime currently starts directly into a running map and exposes an in-game pause menu instead of a launcher hub. That menu has partial new/load/save/options/editor actions, but no equivalent highscore, multiplayer, online-content or help routes and no return-to-launcher lifecycle. The classic main menu is now confirmed by runtime observation; the parity row already records the missing navigation. Launcher lifecycle and route-specific workflows remain a P0/P1 implementation gap.

## v131 protocol and process lifecycle review

Protocol v78 adds generation_seed to new-game settings and native_generation_seed to native state. The UI supports numeric seeds through the full uint32 range and Random/empty via OpenTTD's random sentinel. The conformance script verifies effective seed readback and repeatable sampled terrain/entity overview for the tested 128x128 Arctic configuration. Full single-player and dedicated authority bridge smokes pass. Clean dedicated and incremental windowed OpenTTD builds plus Unreal Development compile successfully. ATtdGameWorldActor::EndPlay terminates and closes the helper process only when its own stored process handle is still running. The launcher comparison remains unchanged: TTD3D starts directly into a game and lacks several classic destinations and return paths. Rendering also remains stylized and sparse; this result is not full feature or presentation parity.
## v132 startup and mode control

REA safe artifact inventory was run against `D:\Program Files\OpenTTD`; it observed an x64 native PE executable, 20,132,688 bytes, while the directory inventory was capped at 100 entries with only two files probed. The earlier live runtime capture supplies the eleven-route main-menu oracle; the partial artifact graph must not be used to claim complete binary or source coverage. Implementation change: v79 reports native GameMode, adds `QueryRuntimeState` for Menu (where map snapshots are unavailable), and adds `ReturnToMenu`; Unreal now launches with `-x` only and displays its home panel once Menu mode is reported. `--intro-startup` smoke passed Menu -> custom-seeded Normal -> Editor -> Menu, and deterministic seed, full single-player bridge, and dedicated authority smokes all pass. Windowed/dedicated Release and Unreal Development builds succeed. The HUD interaction itself remains unverified in a live Unreal session, and the menu currently has no 3D title-world background; highscore, multiplayer, online content/help routes and full presentation parity remain open.
## v133 menu-state presentation
The live capture exposed stale date, 0x0 map, and running-speed text while OpenTTD was in Menu. HUD copy and visibility now use the reported native mode. Firewall prompt prevented a full live route click-through; no firewall permission was granted.

## v134 native highscore data path
Highscore route progress is backed by OpenTTD's _highscore_table, not a duplicate Unreal ranking store. Runtime snapshots copy the four saved profiles and five slots per profile into fixed-width UTF-8 records; Unreal bounds-checks count and displays the native names/scores. v80 intro lifecycle smoke checks 20 records and profile values. Full single-player and dedicated authority smokes, both OpenTTD builds and Unreal Development build pass. This verifies the data path, not live visual parity or sorting/interaction fidelity.

## v135 FIOS path convergence
File browsing now preserves OpenTTD's own current FIOS path rather than projecting a flat list. Directory selection is restricted to an exact parent/directory/drive record returned by a fresh native FileList; loads are restricted to an exact file in that current catalog. Save As combines a validated basename with FiosGetCurrentPath and writes through the native save/load path. Editor Save As now lists Scenarios. The file-catalog conformance fixture verifies nested BMP loading, nested playable SCN saving/loading and parent navigation; the scenario mode-transition checks also pass. Windowed/dedicated OpenTTD Release, Unreal Win64 Development, Python syntax and dedicated authority smoke pass. Do not infer live UI visual parity, directory previews, search/filter, or complete save/load workflow parity from these tests. v137 later verifies full catalog paging.

## v136 Game Options setting path

OpenTTD setting `difficulty.vehicle_breakdowns` is exposed in protocol v81 and changed through `GetSettingFromName`/`SetSettingValue`; Unreal shows native None/Reduced/Normal state and submits the cycle action. The full single-player smoke verifies accepted change, snapshot convergence and restoration. Dedicated smoke passes with its command rejection assertion. Unreal Development and dedicated OpenTTD Release builds pass. This is a representative vertical slice, not general settings coverage; other settings, keyboard bindings, sound/language, persistence workflows and live visual click-through remain open.


## v137 paged FIOS ABI review
Protocol v82 adds catalog offset and total count and grows the fixed path field to 2048 bytes. The producer counts all valid native FIOS entries and returns a 128-record page while retaining exact native item paths. Unreal tracks offsets per file type, provides previous/next controls and uses full paths for native load/browse; the picker display stays concise. Python's ABI mirror and page-fixture coverage agree with the native layout. Focused paging/editor load, full single-player and dedicated authority smokes pass after the ABI change, as do windowed/dedicated Release builds and the Unreal Development build. Catalog previews/search/filter, full workflow semantics and live visual verification remain unproven.


## v138 REA renderer and reference content evidence
REA's retained installation graph identifies the pinned installed executable as x64 PE SHA-256 `68d4259f8f84471b7c6687bb1bd75bcaea48b3c5f7108fa63552f48ef2a383d0` and confirms `baseset/openttd.grf` in the installed content inventory (verified 676,074-byte resource; view `ev_0859d01385e629ee52b481876b9637e283f2c03c5b179653ffb62cb05a6b759f`). The complete Unreal Content inventory view `ev_0424bc500e4ba147274f263b4a7d52be34ae7944ef98ea423fdf11ca19c2c835` finds terrain diffuse/normal, macro-noise, asphalt diffuse/normal and architecture diffuse/normal textures and their material packages. Source confirms `M_TtdTerrain` is bound when present and vertex-color material is the fallback. Static inventory cannot establish that the standalone build resolved those assets or sampled them correctly. Attempts to inspect the material graph through the available Unreal Python commandlet hit the API's protected `Material.Expressions` property; this was read-only and made no asset changes. Current desktop observation is blocked by the Windows firewall security prompt; the last saved Unreal screenshot predates current source by months. Do not rate it as current renderer evidence. Source now logs selected runtime material paths and fallback state from `SetupProceduralVisuals`; compile-only UnrealBuildTool validation passes for the edited translation unit. Full target link is blocked because the running Ttd3dGame process holds the executable open. Next: build after that process exits, validate material resolution and graph inputs in a clean runtime/editor session, then compare synchronized OpenTTD and Unreal views before changing the art pipeline.


## v139 diagnostic target build
The separate `Ttd3dGameDiag` target links the same `Ttd3dGame` module to an independent executable. UnrealBuildTool completed all 28 Win64 Development actions and linked `ue_project/Binaries/Win64/Ttd3dGameDiag.exe` while the production executable remained open. This removes the link-lock obstacle but does not constitute runtime or visual evidence; use the new binary for material-path/fallback logging and synchronized scene review.
# v162 follow up — owned-land purchase gap

Source comparison against the installed OpenTTD 16.0-RC2 workflow found the classic landscaping button uses `Commands::BuildObjectArea` with `OBJECT_OWNED_LAND`, and forwards Ctrl diagonal selection and Shift quote mode. Before this change, the TTD3D native view had no owned-land tool. Protocol v93 now posts the native area command, and Unreal adds a `U` drag tool with rectangular/Ctrl-diagonal selection. OpenTTD remains responsible for command validation and account/ownership changes; the view is expected to update from native snapshots. Dedicated smoke now asserts that network authority rejects this local command.

The patched OpenTTD 16.0-RC2 windowed target and Unreal production/diagnostic Win64 Development targets compile and link, and the root CMake suite passes 50/50. A smoke attempt against the freshly built OpenTTD executable timed out waiting for it to publish the v93 mapping; no command exchange occurred. Therefore single-player ownership/cost convergence, dedicated execution of the new authority assertion, and live input/render verification remain unestablished. Shift estimate-only behavior is also not wired. Continue by diagnosing v93 mapping startup in the clean native build, then run protocol smoke for success/rejection/ownership and costs, add the Shift quote path, and verify the tool is discoverable in the native-view HUD and map selection works at edges and on mixed ownership. This remains a small P0 construction gap in a much larger partial-parity project; no global parity claim is warranted.

## v163 runtime evidence update

The bridge smoke harness's private config now selects OpenGFX2 Classic and silent audio; this resolves the earlier startup wait without touching the user's installed OpenTTD config. Dedicated authority smoke passes, including owned-land rejection. Single-player smoke verifies native owned-land purchase success, reported cost 300, owner snapshot convergence and company cash debit. Python syntax check and both smoke modes pass. Shift quote semantics and live Unreal interaction remain open.

## v164 quote-only follow-up

Buy Land now passes Shift as a quote-only request flag, separate from Ctrl diagonal selection. OpenTTD evaluates `BuildObjectArea` with `QueryCost` and the bridge returns the estimate/error without posting the command. Smoke confirms the native quote cost and no ownership/cash side effects. The native windowed target rebuilt and full single-player conformance passed. Unreal compilation and live quote feedback remain pending; overall parity stays partial.

## v165 quote feedback and runtime inspection

`FTtdOpenTTDCommandResult` now preserves the quote-only flag for Buy Land, and the HUD explicitly labels the returned amount as an estimate and says no land was purchased. Production and diagnostic Unreal targets linked successfully. Dedicated and full single-player native smoke passed. Starting the diagnostic build allowed a screenshot observation, but the Windows Firewall permission dialog for OpenTTD covered the game window; the prompt was not accepted or dismissed. No current 3D rendering quality or click-through parity claim is supported by that observation.

## v166 Landscaping toolbar discovery

Added Buy Land to the landscaping toolbar, gated to native OpenTTD view. Tooltip text explains drag selection and the Ctrl/Shift modifiers. Production and diagnostic Unreal Development targets link successfully. Source gating is verified; live visibility, click selection and quote feedback remain unverified because the OpenTTD Firewall dialog obscures the active desktop.

## v167 native tree planting command path

The previously unsupported native-view Plant Trees action now submits OpenTTD's `PlantTree` command. It supports rectangular and Ctrl-diagonal drag; Shift performs a quote-only query. Random native species are selected according to OpenTTD climate/terrain rules. Single-player smoke verifies quote/no side effects and successful native tree tile/cash readback; dedicated smoke verifies authority rejection. Both Unreal targets and the patched OpenTTD windowed Release target compile. Tree-type/forest-mode chooser, live input and visual verification remain open.

## v168 conformance repeatability note

The full single-player v94 smoke passed once through tree quote, tree planting and the remaining suite. Later reruns have surfaced intermittent failures in earlier ship/clone checks before reaching the tree section. A pause-based attempt to stabilize the cash assertion was rejected because OpenTTD will not execute PlantTree while paused; the harness was returned to normal command semantics. Stabilize the existing scenario-dependent vehicle checks before using repeat runs as a global suite gate.


## v172 REA identity checkpoint and native lock oracle

REA opened the installed reference executable at `D:\Program Files\OpenTTD\openttd.exe` and validated it as an x86_64 PE with SHA-256 `68d4259f8f84471b7c6687bb1bd75bcaea48b3c5f7108fa63552f48ef2a383d0`; the REA binary session was closed after preserving the identity. This was an artifact identity check, not a claim that this installed binary contains the TTD3D bridge. The gameplay oracle for this increment was the pinned OpenTTD 16.0-RC2 source: classic lock selection is a single sloped-tile click, the command derives orientation from the incline and constructs three native lock parts; native clearing of any part removes the complete lock. The isolated patched v98 build was then exercised through the bridge smoke rather than modifying the installed reference or its user data.

TTD3D now routes click/Shift-estimate to `Commands::BuildLock`, publishes native water subtype/part/orientation, and renders approximate stone sidewalls and endpoint gates. Focused conformance checked quote/build/debit/part codes/orientation/removal, dedicated authority rejected local mutation, and the full single-player bridge subset passed. The reference executable identity and source contract do not establish visual fidelity: no synchronized Unreal frame or live click was captured, the procedural lock geometry is approximate, and all remaining matrix gaps stay open. See `REMEDIATION_PROGRESS.md` v172.


## v173 OpenTTD Scenario Editor water command comparison

The pinned 16.0-RC2 source comparison follows the installed artifact identity retained in v172; the installed executable was not modified. OpenTTD's `dock_gui.cpp` distinguishes the editor canal button's Ctrl-to-Sea behavior from drag-diagonal selection, gives River its own Editor-only placement route, and keeps the lock as a single sloped-tile click. `water_cmd.cpp` owns the WaterClass restrictions, native terrain clearing, water-class creation, random river details and Sea-to-Canal fallback above sea level. TTD3D v99 now submits those native water classes and publishes native WaterClass metadata.

REA's v172 executable Evidence identifies the x86_64 PE at `D:\Program Files\OpenTTD\openttd.exe` (SHA-256 `68d4259f8f84471b7c6687bb1bd75bcaea48b3c5f7108fa63552f48ef2a383d0`); that artifact identity alone does not establish water behavior. Runtime evidence comes from the isolated patched source build: River quote/build/removal converged as River; an above-sea-level Sea request converged as Canal, matching source fallthrough. There is not yet a verified zero-height Sea placement or live Unreal editor interaction.

## v277 Source-based native vehicle presentation check

The installed OpenTTD executable identity and scope are unchanged; this increment uses the vendored OpenTTD 16.0-RC2 source as the native behavior reference and does not claim new binary-decompilation or live-runtime evidence. In `third_party/openttd/src/vehicle.cpp`, `GetNewVehiclePos()` indexes the N..NW direction table with `Vehicle::GetMovingDirection()` and yields the eight map-coordinate deltas. TTD3D places native `x/y` directly on Unreal X/Y (`TtdGameWorldActor.cpp` tile-corner and vehicle transforms), while `BuildShipMesh()` and other vehicle meshes face local +X. The previous yaw helper therefore did not match those deltas. The corrected helper is statically asserted for all eight directions and covered by Catch2 unit tests.

For vertical placement, OpenTTD initializes ship `z_pos` from `GetSlopePixelZ()` and moves ships through lock elevations in native pixels (`third_party/openttd/src/ship_cmd.cpp`); the bridge publishes that native Z. TTD3D water corners use the configured height step, with eight native pixels per height level. The ship model's midship waterline is at local Z=58 cm, so its scaled origin offset now makes that boundary coincide with authoritative native surface Z. Regression tests check representative sea, canal, lock-step, and aqueduct elevations and preserve non-ship offsets. C++ tests pass 65/65, and the Unreal Win64 Development target builds. No new synchronized rendered frame was captured, so visual orientation and hull-to-water contact remain unverified; see `REMEDIATION_PROGRESS.md` v277.
