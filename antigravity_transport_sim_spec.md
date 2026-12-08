# Antigravity Agent Directive: 3D Transport Sim (C++20 `ClassicV1` + REA)

## Project Context & Stack
- **Core Simulation:** Pure C++20 headless library (`src/sim_core/`), built with MSVC C++20 (Visual Studio 2026 `vcvars64.bat` / Unreal Build Tool compatible) + CMake, unit-tested with Catch2. Zero renderer or game-engine dependencies.
- **3D Presentation Layer:** Decoupled Unreal Engine C++ module/plugin (`src/presentation_3d/`) consuming immutable `RenderSnapshot` data from `sim_core`.
- **Agentic Environment:** Google Antigravity + Gemini
- **Verification Tool:** Clean-room formula & constant extraction from `https://github.com/OpenTTD/OpenTTD` (`master`).
- **Scope:** Build, verify, and ship **`ClassicV1`** end-to-end first. Keep `EnhancedV2` out of V1 classes; design clean policy/interface boundaries so V2 can be layered on after `ClassicV1` is working.

### Core Architecture Rules
1. **Strict Separation:** `src/sim_core/` must contain zero renderer, OS-window, or engine headers. `src/presentation_3d/` reads immutable `RenderSnapshot` data and never mutates simulation state directly.
2. **Data-Oriented Design & Zero-Alloc Tick Loop:** Use flat contiguous storage (dense arrays / slot maps) indexed by strong integer IDs (`TrainId`, `StationId`, `EdgeId`, `NodeId`) rather than pointer webs. Avoid heap allocations inside the hot tick loop by using pre-allocated, reusable scratch buffers for pathfinding and cargo distribution.
3. **Strict Determinism:**
   - Track simulation time with an integer tick counter (`int64_t current_tick`). Only the outer frame-stepping `SimulationRunner` uses `double` for frame-time accumulation and interpolation `alpha`.
   - Use integer / fixed-point math inside `ClassicV1` simulation logic to avoid cross-CPU float drift.
   - Use a custom serializable PRNG (`Pcg32` or `XorShift64Star`)—never `std::rand` or `std::mt19937`.
4. **Command Queue & Serialization:** Route all player/AI mutations (build track, place signal, buy train, assign orders) through a deterministic tick-stamped `CommandQueue` applied at tick boundaries. Keep world state flat and binary-serializable for Save/Load and deterministic replay.

---

## Phase 1: Clean-Room Verification & Spec Extraction
Execute this step first against the user's local TTD / OpenTTD source directory (preferred if available) or binary via `rea-agents`:

1. **Inspect Tick Rate, Economy Tick & Cargo Payouts:**
   - Verify the exact simulation tick rate and ticks-per-day (do not hardcode `36` ticks/sec until verified against the reference).
   - Verify exact cargo base payment rates, Manhattan distance calculation (`|x1 - x2| + |y1 - y2|`), and transit interval ticks (e.g., 185 ticks = 2.5 in-game days).
   - Extract the two-stage grace period thresholds (`Days1`, `Days2`), linear decay slope, steep decay slope, and minimum payout floor (~12.2%).
   - Extract station rating calculation weights (time since last pickup, waiting cargo penalty, vehicle speed/age bonus) and annual inflation formulas.
2. **Inspect Vehicle Kinematics & Signaling:**
   - Extract sub-tile coordinate resolution (16×16 units per tile), discrete 45-degree heading rules, original TTD step acceleration, and realistic acceleration force formulas (`F_te`, drag `c_d * v^2`, rolling resistance, slope gravity `m * g * sin(theta)`).
   - Extract block signal reservation rules.
3. **Output Artifact:**
   - Write all verified formulas and constant tables to `Docs/TTD_SIM_SPEC.md` in clean-room form (no copyrighted names, sprites, or verbatim proprietary/GPL source code).

---

## Phase 2: C++20 `ClassicV1` Core Scaffolding (`src/sim_core/`)
After generating `Docs/TTD_SIM_SPEC.md`, scaffold the CMake project, headless `sim_core` library, and `tests/` suite:

### 1. Build & Test Harness (`CMakeLists.txt`, `tests/`)
- Configure C++20 (`src/sim_core/` static library) and a headless test target (Catch2 or GoogleTest) running outside any 3D renderer.

### 2. `Types.hpp` & `DeterministicRng.hpp`
- Define strong typed integer IDs (`TrainId`, `StationId`, `EdgeId`, `NodeId`, `BlockId`, `CargoTypeId`), fixed-point arithmetic helpers, and a serializable `Pcg32` / `XorShift64Star` PRNG.

### 3. `TtdConstants.hpp`
- Store all constants verified in `Docs/TTD_SIM_SPEC.md` (tick rate, ticks per day, sub-tile units, cargo `Days1`/`Days2` arrays, inflation bounds, loan caps).

### 4. `CommandQueue.hpp` / `CommandQueue.cpp`
- Deterministic tick-stamped command queue for world mutations (build/remove track, place signal, buy/sell train, set orders) plus binary Save/Load serialization hooks.

### 5. `TrackNetwork.hpp` / `TrackNetwork.cpp`
- Unified directed track-edge graph (`Node`, `DirectedEdge`, switches/junctions, tile coordinates, edge lengths, block IDs, and reservation state).
- In `ClassicV1`, grid tiles with 45°/90° track pieces generate short directed edges on this graph, giving kinematics, signaling, and 3D mesh generation a single source of truth.

### 6. `SimulationEngine.hpp` / `SimulationEngine.cpp`
- Fixed-tick stepping (`void StepTick()`): drains commands for `current_tick`, updates industries, cargo economy, train kinematics, and signaling in a fixed deterministic order.
- Provide an outer `SimulationRunner` helper that accumulates frame delta time (`double`) and exposes `alpha = accumulator / tick_duration` plus an immutable `RenderSnapshot` for `presentation_3d`.

### 7. `Economy/CargoEconomy.hpp` / `CargoEconomy.cpp`
- Behind a clean `IEconomyModel` / policy boundary, implement `ClassicV1` cargo payout math using Manhattan distance, two-stage transit time decay, payout floor, and annual inflation.

### 8. `Economy/StationManager.hpp` / `StationManager.cpp`
- Catchment area cargo distribution weighted by station rating (0–100%).
- Maintain flat waiting-cargo counts per station and cargo type, exposed via `RenderSnapshot` for `presentation_3d` prop rendering.

### 9. `Physics/TrainKinematics.hpp` / `TrainKinematics.cpp`
- Behind a clean kinematics boundary, implement `ClassicV1` 16×16 sub-tile movement along `TrackNetwork` edges, 45° headings, and verified TTD acceleration/slope rules.

### 10. `Physics/SignalPathfinder.hpp` / `SignalPathfinder.cpp`
- Block-based signal reservation and A* pathfinding over `TrackNetwork` using pre-allocated scratch buffers (zero per-tick heap allocations).

---

## Phase 3: Decoupled 3D Presentation Layer (`src/presentation_3d/`)
Scaffold clean starter modules that consume read-only `RenderSnapshot` data from `sim_core`:

1. **`TrainViewController`:**
   - Interpolates each locomotive's `head_distance` along its occupied `TrackNetwork` edge list using `alpha = accumulator / tick_duration`, then samples each trailing car at `head_distance - car_offset` so multi-car trains follow curves and junctions without cutting corners.
2. **`StationPropRenderer`:**
   - Uses GPU instanced rendering to spawn/despawn crates, bulk piles, and passenger meshes on station platforms proportional to waiting cargo units, plus per-instance shader parameters for vehicle soot/weathering based on reliability.
3. **`TrackMeshBuilder`:**
   - Generates procedural 3D track meshes from `TrackNetwork` edges (`ClassicV1` grid-aligned geometry).

---

## Future Roadmap (`EnhancedV2` — Post-V1)
Deferred until `ClassicV1` is playable, tested, and verified end-to-end:
- **Continuous Spline Tracks:** Parameterized Bezier/Catmull-Rom edges on `TrackNetwork` with smooth 3D mesh extrusion.
- **Enhanced Kinematics:** Kinetic momentum carry-over across grades, curve speed limits, and weather-based tractive adhesion modifiers (`Clear`, `Rain`, `Snow`).
- **Path-Based Signaling (PBS):** Dynamic per-edge/junction reservation locks allowing multiple non-conflicting trains through the same junction simultaneously.
- **Enhanced Economy (`CargoDist`):** Dynamic node supply/demand multipliers and origin-destination routing demand weights updated every 30 in-game days.

---

## Execution Rules for Antigravity Agent
- Create `Docs/TTD_SIM_SPEC.md` first and verify all formulas before scaffolding `src/sim_core/`.
- Immediately add headless C++ unit tests verifying `ClassicV1` cargo payouts, station ratings, train acceleration, block signaling, and deterministic replay (identical seed + command log produces identical world state hash).
- Enforce zero renderer/engine headers inside `src/sim_core/`.
