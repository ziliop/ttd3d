# Clean-Room Transport Simulation Specification (`ClassicV1`)

> **Reference:** Verified against `https://github.com/OpenTTD/OpenTTD` (`master`) in clean-room form. All formulas use deterministic integer / fixed-point arithmetic matching `ClassicV1` requirements. No proprietary assets, copyrighted names, or verbatim GPL source code are included.

---

## 1. Simulation Clock, Tick Rates & Calendar

| Constant | Verified Value | Notes |
|---|---|---|
| `MILLISECONDS_PER_TICK` | `27` ms | ~37.037 ticks/sec (`1000 / 27 = 37` integer estimation) |
| `DAY_TICKS` | `74` ticks | 1 in-game day (`74 * 27 = 1998 ms ≈ 2.0 s`) |
| `CARGO_AGING_TICKS` | `185` ticks | 1 transit period (`185 / 74 = 2.5` in-game days) |
| `STATION_RATING_TICKS` | `185` ticks | Station rating update interval |
| `STATION_ACCEPTANCE_TICKS` | `250` ticks | Station acceptance update interval |
| `INDUSTRY_PRODUCE_TICKS` | `256` ticks | Industry production cycle |
| `TOWN_GROWTH_TICKS` | `70` ticks | Town growth attempt cycle |
| `DAYS_IN_YEAR` | `365` days | Calendar year length (non-leap reference) |
| `ORIGINAL_BASE_YEAR` | `1920` | Inflation base year |
| `ORIGINAL_MAX_YEAR` | `2090` | Inflation stops after 170 years (`2090 - 1920`) |

- **Simulation Time:** Stored strictly as `int64_t current_tick`.
- **Outer Frame Accumulator:** The presentation driver (`SimulationRunner`) accumulates real-time `double` delta seconds in steps of `0.027` seconds and exposes `alpha = accumulator / 0.027` for smooth rendering interpolation.

---

## 2. World Coordinates & Distance Metric

- **Sub-tile Resolution:** `TILE_SIZE = 16` (`16 × 16` integer sub-tile units per tile; `TILE_UNIT_MASK = 15`).
- **Height Step:** `TILE_HEIGHT = 8` world/height units per elevation level (`MAX_TILE_HEIGHT = 255`).
- **Manhattan Distance (`L1`):**
  $$\text{dist} = |x_1 - x_2| + |y_1 - y_2|$$
  where $(x_1, y_1)$ and $(x_2, y_2)$ are tile coordinates.

---

## 3. Cargo Economy & Payout Formula

### 3.1 Clean-Room Cargo Table (Temperate Baseline)
Weight is in `1/16` ton (`62.5 kg` per unit). `Days1` and `Days2` are measured in transit periods of `185` ticks (`2.5` days each).

| Slot ID | Category | Weight (1/16 t) | Capacity Mult (8-bit frac) | Initial Payment (`P_0`) | `Days1` (`p1`) | `Days2` (`p2`) | Freight |
|---|---|---|---|---|---|---|---|
| `0` | Passengers | `1` | `0x400` (4.0×) | `3185` | `0` | `24` | `false` |
| `1` | Coal | `16` | `0x100` (1.0×) | `5916` | `7` | `255` | `true` |
| `2` | Mail | `4` | `0x200` (2.0×) | `4550` | `20` | `90` | `false` |
| `3` | Oil | `16` | `0x100` (1.0×) | `4437` | `25` | `255` | `true` |
| `4` | Livestock | `3` | `0x100` (1.0×) | `4322` | `4` | `18` | `true` |
| `5` | Goods | `8` | `0x200` (2.0×) | `6144` | `5` | `28` | `true` |
| `6` | Grain | `16` | `0x100` (1.0×) | `4778` | `4` | `40` | `true` |
| `7` | Wood | `16` | `0x100` (1.0×) | `5005` | `15` | `255` | `true` |
| `8` | Iron Ore | `16` | `0x100` (1.0×) | `5120` | `9` | `255` | `true` |
| `9` | Steel | `16` | `0x100` (1.0×) | `5688` | `7` | `255` | `true` |
| `10` | Valuables | `2` | `0x100` (1.0×) | `7509` | `1` | `32` | `true` |

### 3.2 Exact Integer Payout Formula
Given:
- `num_pieces` (`uint32_t`): cargo units delivered
- `dist` (`uint32_t`): Manhattan tile distance
- `transit_periods` (`uint16_t`): count of `185`-tick intervals in transit
- `current_payment` (`int64_t`): cargo's inflation-adjusted base payment factor
- `p1 = transit_periods[0]`, `p2 = transit_periods[1]`

Constants:
- `MIN_TIME_FACTOR = 31` (`31 / 255 ≈ 12.16%` floor of the linear regime)
- `MAX_TIME_FACTOR = 255`
- `TIME_FACTOR_FRAC_BITS = 4` (`TIME_FACTOR_FRAC = 16`)

Integer computation:
1. `periods_over_p1 = max(transit_periods - p1, 0)`
2. `periods_over_p2 = max(periods_over_p1 - p2, 0)`
3. Compute `periods_over_max`:
   - Start with `periods_over_max = MIN_TIME_FACTOR - MAX_TIME_FACTOR` (`= -224`).
   - If `p2 > 224`: `periods_over_max += (transit_periods - p1)`
   - Else: `periods_over_max += 2 * (transit_periods - p1) - p2`
4. **Branch A — Linear Regime (`periods_over_max <= 0`):**
   - `time_factor = max(MAX_TIME_FACTOR - periods_over_p1 - periods_over_p2, MIN_TIME_FACTOR)`
     - Constant `255` when `transit_periods <= p1`
     - Slope `-1` per period for `p1 < transit_periods <= p1 + p2`
     - Slope `-2` per period for `transit_periods > p1 + p2`
   - `income = (current_payment * dist * time_factor * num_pieces) >> 21`
5. **Branch B — Asymptotic Tail (`periods_over_max > 0`):**
   - Once past the `MIN_TIME_FACTOR` threshold, `time_factor` decays asymptotically toward `1` using 4 fractional bits:
   - `time_factor = max((2 * MIN_TIME_FACTOR * TIME_FACTOR_FRAC * TIME_FACTOR_FRAC) / (periods_over_max + 2 * TIME_FACTOR_FRAC), 1)`
     (i.e. `max(15872 / (periods_over_max + 32), 1)`)
   - `income = (current_payment * dist * time_factor * num_pieces) >> (21 + TIME_FACTOR_FRAC_BITS)` (`>> 25`)

---

## 4. Inflation & Finance Constants

| Constant | Verified Value | Notes |
|---|---|---|
| Initial Inflation Multiplier | `65536` (`1 << 16`) | Fixed-point `1.0` for both `inflation_prices` and `inflation_payment` |
| `MAX_INFLATION` | `(1ULL << 31) - 1` (`2147483647`) | Cap to prevent 64-bit overflow |
| `LOAN_INTERVAL` | `10000` | Loan borrow/repay increment |
| `MAX_LOAN_LIMIT` | `2000000000` | Upper bound on max loan |

- **Monthly Inflation Update** (applied each economy month while `ORIGINAL_BASE_YEAR <= year < ORIGINAL_MAX_YEAR`, i.e., first 170 years):
  ```text
  inflation_prices  += (inflation_prices  * infl_amount    * 54) >> 16
  inflation_payment += (inflation_payment * infl_amount_pr * 54) >> 16
  ```
  Clamped to `MAX_INFLATION`. (`54 / 65536 ≈ (1.01)^(1/12) - 1` per 1% annual rate).

---

## 5. Station Rating Formula (`0..255` mapped to `0..100%`)

Updated every `185` ticks (`STATION_RATING_TICKS`) per active cargo slot at a station:

1. **Base:** `rating = 0`
2. **Last Vehicle Speed Bonus:**
   - `b = last_speed - 85`
   - If `b >= 0`: `rating += b >> 2`
3. **Time Since Last Pickup (`waittime`):**
   - `waittime = time_since_pickup` (for ships: `waittime >>= 2`)
   - If `waittime <= 21`: `rating += 25`
   - If `waittime <= 12`: `rating += 25`
   - If `waittime <= 6`: `rating += 45`
   - If `waittime <= 3`: `rating += 35`
   - *(Max pickup recency bonus = `130` when `waittime <= 3`)*
4. **Waiting Cargo Penalty / Allowance:**
   - `rating -= 90`
   - If `max_waiting_cargo <= 1500`: `rating += 55`
   - If `max_waiting_cargo <= 1000`: `rating += 35`
   - If `max_waiting_cargo <= 600`: `rating += 10`
   - If `max_waiting_cargo <= 300`: `rating += 20`
   - If `max_waiting_cargo <= 100`: `rating += 10`
   - *(Net waiting adjustment ranges from `-90` when `> 1500` to `+40` when `<= 100`)*
5. **Town Statue Bonus:**
   - If company owns a statue in the station's town: `rating += 26`
6. **Last Vehicle Age Bonus (`age` in years):**
   - If `age < 3`: `rating += 10`
   - If `age < 2`: `rating += 10`
   - If `age < 1`: `rating += 13`
   - *(Max age bonus = `33` for `< 1` year)*
7. **Rate-of-Change Clamp & Range Clamp:**
   - Rating changes by at most `±2` per `185`-tick cycle:
     `new_rating = clamp(old_rating + clamp(rating - old_rating, -2, 2), 0, 255)`
   - Displayed percentage: `(new_rating * 100) / 255` (or `>> 8` approximation).
   - **Cargo Decay at Low Rating:** If `new_rating <= 64` and average waiting per destination `>= 100`, or `new_rating <= 127` probabilistically, waiting cargo units are removed.

---

## 6. Vehicle Kinematics & Sub-Tile Movement (`ClassicV1`)

### 6.1 Discrete Headings & Step Distances
- **8 Discrete 45° Headings (`Direction`):** `N (0)`, `NE (1)`, `E (2)`, `SE (3)`, `S (4)`, `SW (5)`, `W (6)`, `NW (7)`.
  - Even values (`N, E, S, W`) are **diagonal** in isometric/world-grid space (`IsDiagonalDirection` is true for cardinal directions in screen space, or axial along tile edges).
- **Sub-tile Advance Thresholds:**
  - `TILE_AXIAL_DISTANCE = 192`: progress units required for an axial/diagonal direction step.
  - `TILE_CORNER_DISTANCE = 128` (`TILE_CORNER_DISTANCE * 2 = 256`): progress units required for a non-diagonal corner step.
- **Speed Scaling:**
  - `advance_speed = (cur_speed * 3) / 4`
  - Added to leftover `progress` each tick; while `progress >= advance_distance`, the vehicle advances 1 sub-tile step and decrements `progress -= advance_distance`.

### 6.2 Speed Update & Acceleration Modes
- **Speed Integrator (`DoUpdateSpeed`):**
  - `spd = subspeed + accel`
  - `subspeed = uint8_t(spd & 0xFF)`
  - `cur_speed = max(min(cur_speed + (int(spd) >> 8), tempmax), min_speed)`
  - When `cur_speed > max_speed`, `tempmax = max(cur_speed - (cur_speed / 10) - 1, max_speed)` (gradual deceleration).
- **Original TTD Step Acceleration (`ClassicV1` default):**
  - `accel = vehicle_accel * (braking ? -4 : 2)`, `min_speed = 0`.
  - On slopes: `GoingUp` / `GoingDown` flags trigger classic slope slowdown/speedup steps.
- **Realistic Acceleration (Reference for `EnhancedV2` / optional V1 toggle):**
  - `power_watts = cached_power_hp * 746`
  - `resistance = axle_resistance + mass_tonnes * rolling_friction + (area * air_drag * speed^2) / 1000 + slope_resistance`
  - `force = min(max_te, (power_watts * 18) / (speed * 5))` (for `speed > 0`, non-maglev)
  - `accel = clamp((force - resistance) / (mass_tonnes * 4), ...)` (guaranteed `>= 1` if `force > resistance`, `<= -1` if `force < resistance`).

---

## 7. Block Signal Rules (`ClassicV1`)

- **Signal Block:** A maximal contiguous set of connected `TrackNetwork` edges bounded by signal nodes, depots, or dead-ends.
- **Block Occupancy:** A block is **occupied (Red)** if any train currently occupies any edge/tile within that block.
- **One-Way vs. Two-Way Block Signals:**
  - **One-way signal:** Only permits entry in the signal's facing direction; blocks entry from the reverse direction.
  - **Two-way signal:** Permits entry from either direction if the target block is free.
- **Signal State Evaluation:** Whenever a train enters/leaves a block or track/signals are modified, the affected signal block is re-evaluated:
  - `Free` (Green) if no train occupies the block (and for entry pre-signals, at least one exit signal is Green).
  - `Full` (Red) if any train is inside the block.

---

## 8. Verified Numeric Test Vectors (for Phase 2 Catch2 Unit Tests)

These exact values were verified against the integer formulas above:

1. **Cargo Payout — Coal (Medium Transit, Slope `-1`):**
   - `current_payment = 5916`, `p1 = 7`, `p2 = 255`, `dist = 100`, `num_pieces = 50`, `transit_periods = 10`
   - `periods_over_p1 = 3`, `periods_over_p2 = 0`, `periods_over_max = -221 <= 0` (Linear branch)
   - `time_factor = 255 - 3 - 0 = 252`
   - `income = (5916 * 100 * 252 * 50) >> 21 = 7454160000 >> 21 = 3554`
2. **Cargo Payout — Passengers (Steep Decay, Slope `-2`):**
   - `current_payment = 3185`, `p1 = 0`, `p2 = 24`, `dist = 60`, `num_pieces = 40`, `transit_periods = 40`
   - `periods_over_p1 = 40`, `periods_over_p2 = 16`, `periods_over_max = -168 <= 0` (Linear branch)
   - `time_factor = 255 - 40 - 16 = 199`
   - `income = (3185 * 60 * 199 * 40) >> 21 = 1521156000 >> 21 = 725`
3. **Cargo Payout — Passengers (Asymptotic Tail):**
   - `current_payment = 3185`, `p1 = 0`, `p2 = 24`, `dist = 60`, `num_pieces = 40`, `transit_periods = 150`
   - `periods_over_max = -224 + 2 * 150 - 24 = 52 > 0` (Asymptotic branch)
   - `time_factor = (2 * 31 * 16 * 16) / (52 + 32) = 15872 / 84 = 188`
   - `income = (3185 * 60 * 188 * 40) >> 25 = 1437072000 >> 25 = 42`
4. **Monthly Inflation — 1 Year (12 Months) at 4% (`infl_amount = 4`):**
   - Start: `inflation = 65536` (`1 << 16`)
   - After 12 monthly updates of `inf += (inf * 4 * 54) >> 16`:
   - Result: `inflation = 68170` (`~1.040192×`)
