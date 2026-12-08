#pragma once

#include <array>
#include <cstdint>

namespace ttd3d::sim {

// Clock & Calendar
inline constexpr int32_t MILLISECONDS_PER_TICK = 27;
inline constexpr double TICK_DURATION_SECONDS = 0.027;
inline constexpr int64_t DAY_TICKS = 74;
inline constexpr int64_t CARGO_AGING_TICKS = 185;
inline constexpr int64_t STATION_RATING_TICKS = 185;
inline constexpr int64_t STATION_ACCEPTANCE_TICKS = 250;
inline constexpr int64_t INDUSTRY_PRODUCE_TICKS = 256;
inline constexpr int64_t TOWN_GROWTH_TICKS = 70;
inline constexpr int32_t DAYS_IN_YEAR = 365;
inline constexpr int32_t MONTHS_IN_YEAR = 12;
inline constexpr uint8_t kDaysInMonth[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
inline constexpr int32_t ORIGINAL_BASE_YEAR = 1920;
inline constexpr int32_t ORIGINAL_MAX_YEAR = 2090;

// World & Sub-Tile
inline constexpr int32_t TILE_SIZE = 16;
inline constexpr int32_t TILE_UNIT_MASK = 15;
inline constexpr int32_t TILE_HEIGHT = 8;
inline constexpr uint8_t MAX_TILE_HEIGHT = 255;

// Kinematics
inline constexpr uint32_t TILE_AXIAL_DISTANCE = 192;
inline constexpr uint32_t TILE_CORNER_DISTANCE = 128;

// Cargo Payout & Inflation
inline constexpr int64_t MIN_TIME_FACTOR = 31;
inline constexpr int64_t MAX_TIME_FACTOR = 255;
inline constexpr int32_t TIME_FACTOR_FRAC_BITS = 4;
inline constexpr int64_t TIME_FACTOR_FRAC = 16;
inline constexpr uint64_t INITIAL_INFLATION = 65536ULL;
inline constexpr uint64_t MAX_INFLATION = (1ULL << 31) - 1ULL;
inline constexpr int64_t LOAN_INTERVAL = 10000LL;
inline constexpr int64_t MAX_LOAN_LIMIT = 2000000000LL;
inline constexpr uint8_t NUM_CLASSIC_CARGO_TYPES = 11;
inline constexpr uint8_t INITIAL_STATION_RATING = 175;

struct CargoSpec {
    uint8_t slot_id;
    const char* name;
    uint8_t weight_sixteenths;
    uint16_t capacity_mult;
    int64_t initial_payment;
    uint8_t days1;
    uint8_t days2;
    bool is_freight;
};

inline constexpr std::array<CargoSpec, NUM_CLASSIC_CARGO_TYPES> kClassicCargoSpecs = {{
    {0,  "Passengers", 1,  0x400, 3185, 0,  24,  false},
    {1,  "Coal",       16, 0x100, 5916, 7,  255, true},
    {2,  "Mail",       4,  0x200, 4550, 20, 90,  false},
    {3,  "Oil",        16, 0x100, 4437, 25, 255, true},
    {4,  "Livestock",  3,  0x100, 4322, 4,  18,  true},
    {5,  "Goods",      8,  0x200, 6144, 5,  28,  true},
    {6,  "Grain",      16, 0x100, 4778, 4,  40,  true},
    {7,  "Wood",       16, 0x100, 5005, 15, 255, true},
    {8,  "Iron Ore",   16, 0x100, 5120, 9,  255, true},
    {9,  "Steel",      16, 0x100, 5688, 7,  255, true},
    {10, "Valuables",  2,  0x100, 7509, 1,  32,  true},
}};

}  // namespace ttd3d::sim
