# OpenTTD 2D-to-3D Asset, Menu & Options Catalog

> **Status note (2026-12-06):** The implementation labels below were written before the current code grew and use “implemented” inconsistently (sometimes a mesh alone). Use [PARITY_MATRIX.md](PARITY_MATRIX.md) as the current implementation status and feature scope. This document remains useful as an asset/string reference only; its completion claims are not acceptance evidence.

Generated from inspecting the installed **OpenTTD 16.0-RC2** (`D:\Program Files\OpenTTD`) and its downloaded base graphics & NewGRF sets (`C:\Users\marce\OneDrive\Documentos\OpenTTD`).

---

## 1. Discovered OpenTTD Assets & Configuration

| Asset / File | Location | Contents Inspected |
| :--- | :--- | :--- |
| **OpenTTD Binary & Base Data** | `D:\Program Files\OpenTTD\` | `openttd.exe` (16.0-RC2), `openttd.grf` (2,611 data records — UI, cursors, signals, fonts), `orig_extra.grf`, `english.lng` (full UI/menu/entity strings) |
| **Active Base Graphics Set** | `C:\Users\marce\OneDrive\Documentos\OpenTTD\content_download\baseset\6f676678-OpenGFX2_Classic-0.9.tar` | **OpenGFX2 Classic 0.9** (GRF Container v2): `ogfx21_base_8.grf` (1,495 Temperate base sprites), `ogfx2e_extra_8.grf` (2,707 extra sprites), `ogfx2c_arctic_8.grf`, `ogfx2h_tropical_8.grf`, `ogfx2t_toyland_8.grf`, `ogfx2i_logos_8.grf` |
| **Active Config** | `C:\Users\marce\OneDrive\Documentos\OpenTTD\openttd.cfg` | Temperate landscape, `gui_scale`, `terrain_type = 2`, `industry_density = 4`, `number_towns = 2`, `road_side = right`, `max_train_length = 7`, `autoslope = true`, `build_on_slopes = true` |
| **Downloaded NewGRFs** | `C:\Users\marce\OneDrive\Documentos\OpenTTD\content_download\newgrf\` | 11 packs including *Timberwolf's UK Trains 1.8.4*, *Timberwolf's Stations 1.4.0*, *Timberwolf's Tracks 1.3.0*, *Timberwolf's Roads 1.0.10*, *Timberwolf's UK Road Vehicles 3.4.3*, *Age of Industry Replacement Set 1.3.2*, *Airwave Infrastructure 1.0.4.1* |

---

## 2. Menu, Toolbar & Options 1:1 Mapping (`english.lng` / `openttd.cfg` → `STtdHudWidget`)

### A. Main Top Toolbar
| OpenTTD 2D Menu / Button | `english.lng` / OpenTTD Function | Current TTD3D Status |
| :--- | :--- | :--- |
| **Pause / Fast Forward** | `||`, `1x`, `4x`, `8x` | **Implemented** (`STtdHudWidget` + `Space`/`Tab`) |
| **Save / Load / New Game / Quit** | *"Save, load or abandon game, exit program"* | **Implemented** (`MENU (Esc)` modal + `F5`/`F9`) |
| **Game Options / Settings** | *"Options and settings"* (`openttd.cfg`: `gui_scale`, `road_side`, `autoslope`, `max_train_length`, `town_growth_rate`) | **Missing** (Add interactive Settings panel inside `MENU` for Resolution/HUD scale, Camera sensitivity, Traffic side, Auto-slope, Day/Sun angle) |
| **Map / Minimap** | OpenTTD Smallmap (terrain, routes, industries, towns) | **Missing** (Add interactive 2D minimap modal with click-to-jump camera) |
| **Town Directory** | List of all towns, populations, and ratings | **Missing** (Add clickable Town Directory window to jump to any town) |
| **Industries Directory** | List of all industries, types, and production | **Missing** (Add clickable Industry Directory window) |
| **Company / Finances / HQ** | *"Open company finances information"* | **Implemented** (`Finances (F)` + `HQ (H)`) |
| **Station List** | *"Open list of company's stations"* | **Missing** (Add Station List window; single Station window is implemented) |
| **Train / Road Vehicle Lists** | *"Open list of company's road vehicles"*, Trains list | **Partial** (Trains list implemented; Road Vehicle list & Train/Bus detail click-to-follow missing) |
| **Rail Construction Toolbar** | `1:\|`, `2:/`, `3:-`, `4:\`, `AutoRail`, `Dynamite`, `Depot`, `Station`, `Signal`, `Remove`, `Rotate` | **Implemented** (Missing: `Waypoint`, `Bridge`, `Tunnel` 3D tools) |
| **Road Construction Toolbar** | `Road (Drag)`, `Road Depot`, `Buy Bus`, `Buy Truck`, `Remove`, `Rotate` | **Partial** (Missing: dedicated **Bus Stop** & **Lorry Loading Bay** road station 3D models) |
| **Landscaping Toolbar** | `Lower`, `Raise`, `Level`, `Dynamite`, `Plant Trees` | **Implemented** (Missing: `Place Sign` tool) |
| **Docks & Airports Toolbars** | Ships, Docks, Aircraft, Airports | **Not Yet in ClassicV1** (Future expansion) |

---

## 3. 1:1 2D Sprite Category → 3D Model Mapping (Temperate Set)

### A. Terrain, Water & Infrastructure
| OpenTTD 2D Element (`ogfx21_base_8.grf`) | 3D Counterpart in TTD3D | Status & Fidelity Gap |
| :--- | :--- | :--- |
| **Grass, Slopes & Cliffs** (`3981..4022`) | `TerrainMeshBuilder.cpp` + `M_TtdTerrain` (`T_TerrainDetail_D/N`, `T_MacroNoise`) | **Implemented** (Rolling hills `0..7`, meadow noise, rocky cliffs) |
| **Farm Fields & Fences** (`4000..4022`) | `TerrainMeshBuilder.cpp` (4x4 crop parcels + 3D post-and-rail white fences) | **Implemented** |
| **Water & Shorelines** (`4061..4069`) | `TerrainMeshBuilder.cpp` (deep/shallow turquoise water + pebble/sand banks) | **Implemented** (Could add animated water ripple shader in `M_TtdWater`) |
| **Roads (Asphalt, Curbs, Markings)** (`1313..1400`) | `TrackMeshBuilder::BuildRoadMesh` + `M_TtdRoad` | **Implemented** (Add crosswalks at town intersections & streetlamps) |
| **Rail Tracks (Ballast, Sleepers, Rails)** (`1005..1068`) | `TrackMeshBuilder::BuildTrackMesh` | **Implemented** (Add 3D rail bridges & tunnel portals) |
| **Train Depot & Road Depot** (`1063..1068`, `1408..1413`) | `BuildDepotMesh`, `BuildRoadDepotMesh` | **Implemented** (Plus 3D ghost + `FacingArrowMesh` on placement) |
| **Train Station** (`1069..1100`) | `BuildStationMesh` | **Implemented** (Add **Bus Stop Shelter** & **Lorry Loading Bay**) |
| **Rail Signals** (`1275..1290`) | `BuildSignalPostMesh` (Green/Red) | **Implemented** |

### B. Town Buildings (`1420..1575` — Temperate)
| OpenTTD 2D Building | 3D Counterpart in `ProceduralModels.cpp` | Status |
| :--- | :--- | :--- |
| **Town Cottages & Terraced Houses** | `BuildTownHouseMesh(0, 1, 2)` | **Implemented** |
| **Office Tower / Tall Hotel** | `BuildOfficeTowerMesh` | **Implemented** |
| **Town Church** | `BuildChurchMesh` | **Implemented** |
| **Football Stadium** | `BuildStadiumMesh` | **Implemented** |
| **Brown Dirt Shed Plot** | `BuildShedPlotMesh` | **Implemented** |
| **Cinema / Shopping Mall / Fountain / Statue / Park / Tall Flats** | — | **Missing** (Add variants 3..6 in `BuildTownHouseMesh` / landmark ISMs for richer towns) |

### C. Industries (`2011..2364` — Temperate)
| OpenTTD 2D Industry | 3D Counterpart in `ProceduralModels.cpp` | Status |
| :--- | :--- | :--- |
| **Coal Mine / Iron Ore Mine** | `BuildIndustryMesh(1 / 8)` | **Implemented** |
| **Sawmill / Farm / Factory** | `BuildIndustryMesh(7 / 6 / 5)` | **Implemented** |
| **Power Station / Oil Refinery / Oil Wells / Steel Mill / Bank** | — | **Missing** (Currently shares Factory mesh; add distinct cooling towers, refinery tanks, pumpjacks, blast furnace, bank) |

### D. Vehicles (`2800..3150` — Temperate)
| OpenTTD 2D Vehicle | 3D Counterpart in `ProceduralModels.cpp` + `M_TtdVehicle` | Status |
| :--- | :--- | :--- |
| **Steam & Diesel Locomotives** | `BuildLocomotiveMesh(0..3)` | **Implemented** (Note: `TtdGameWorldActor` currently instances `model_id=0` for all locos; wire per-model ISM or livery variation) |
| **Wagons (Passenger, Coal, Oil, Wood, Goods)** | `BuildWagonMesh(0/1/3/7/5)` | **Implemented** (Currently instances `cargo_slot=1` for all wagons; wire per-cargo wagon ISMs!) |
| **City Bus & Cargo Truck** | `BuildBusMesh`, `BuildTruckMesh(1)` | **Implemented** (Detailed tires, windshields, LED header, mirrors, HVAC, exhausts) |
| **Trees (`1576..1946`)** | `BuildTreeMesh` | **Implemented** (Add 2–3 distinct species: Oak/Broadleaf, Pine, Birch) |
