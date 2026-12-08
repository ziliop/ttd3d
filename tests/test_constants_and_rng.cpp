#include <catch2/catch_test_macros.hpp>

#include "sim_core/DeterministicRng.hpp"
#include "sim_core/TtdConstants.hpp"
#include "sim_core/Types.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <numeric>
#include <string_view>
#include <vector>

using namespace ttd3d::sim;

namespace {

struct ExpectedCargoSpec {
    uint8_t slot_id;
    std::string_view name;
    uint8_t weight_sixteenths;
    uint16_t capacity_mult;
    int64_t initial_payment;
    uint8_t days1;
    uint8_t days2;
    bool is_freight;
};

}  // namespace

TEST_CASE("TtdConstants clock, calendar, world, kinematics, and economy constants",
          "[constants]") {
    // Section 1: Simulation Clock, Tick Rates & Calendar
    REQUIRE(MILLISECONDS_PER_TICK == 27);
    REQUIRE(TICK_DURATION_SECONDS == 0.027);
    REQUIRE(DAY_TICKS == 74);
    REQUIRE(CARGO_AGING_TICKS == 185);
    REQUIRE(STATION_RATING_TICKS == 185);
    REQUIRE(STATION_ACCEPTANCE_TICKS == 250);
    REQUIRE(INDUSTRY_PRODUCE_TICKS == 256);
    REQUIRE(TOWN_GROWTH_TICKS == 70);
    REQUIRE(DAYS_IN_YEAR == 365);
    REQUIRE(MONTHS_IN_YEAR == 12);
    REQUIRE(ORIGINAL_BASE_YEAR == 1920);
    REQUIRE(ORIGINAL_MAX_YEAR == 2090);

    constexpr std::array<uint8_t, 12> kExpectedDaysInMonth = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    for (size_t m = 0; m < kExpectedDaysInMonth.size(); ++m) {
        REQUIRE(kDaysInMonth[m] == kExpectedDaysInMonth[m]);
    }
    const int32_t year_days =
        std::accumulate(std::begin(kDaysInMonth), std::end(kDaysInMonth), int32_t{0});
    REQUIRE(year_days == DAYS_IN_YEAR);

    // Section 2: World Coordinates & Sub-Tile
    REQUIRE(TILE_SIZE == 16);
    REQUIRE(TILE_UNIT_MASK == 15);
    REQUIRE(TILE_HEIGHT == 8);
    REQUIRE(MAX_TILE_HEIGHT == 255);

    // Section 6: Kinematics
    REQUIRE(TILE_AXIAL_DISTANCE == 192);
    REQUIRE(TILE_CORNER_DISTANCE == 128);

    // Section 3 & 4: Cargo Payout & Inflation
    REQUIRE(MIN_TIME_FACTOR == 31);
    REQUIRE(MAX_TIME_FACTOR == 255);
    REQUIRE(TIME_FACTOR_FRAC_BITS == 4);
    REQUIRE(TIME_FACTOR_FRAC == 16);
    REQUIRE(INITIAL_INFLATION == 65536ULL);
    REQUIRE(MAX_INFLATION == 2147483647ULL);
    REQUIRE(LOAN_INTERVAL == 10000LL);
    REQUIRE(MAX_LOAN_LIMIT == 2000000000LL);
    REQUIRE(NUM_CLASSIC_CARGO_TYPES == 11);
    REQUIRE(INITIAL_STATION_RATING == 175);
}

TEST_CASE("All 11 kClassicCargoSpecs match TTD_SIM_SPEC section 3.1", "[constants]") {
    constexpr std::array<ExpectedCargoSpec, 11> kExpectedSpecs = {{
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

    REQUIRE(kClassicCargoSpecs.size() == kExpectedSpecs.size());
    for (size_t i = 0; i < kExpectedSpecs.size(); ++i) {
        const CargoSpec& actual = kClassicCargoSpecs[i];
        const ExpectedCargoSpec& expected = kExpectedSpecs[i];
        REQUIRE(actual.slot_id == expected.slot_id);
        REQUIRE(std::string_view(actual.name) == expected.name);
        REQUIRE(actual.weight_sixteenths == expected.weight_sixteenths);
        REQUIRE(actual.capacity_mult == expected.capacity_mult);
        REQUIRE(actual.initial_payment == expected.initial_payment);
        REQUIRE(actual.days1 == expected.days1);
        REQUIRE(actual.days2 == expected.days2);
        REQUIRE(actual.is_freight == expected.is_freight);
    }
}

TEST_CASE("StrongId validity, comparison, and invalid sentinels", "[constants][types]") {
    const TrainId invalid_train;
    REQUIRE_FALSE(invalid_train.IsValid());
    REQUIRE_FALSE(static_cast<bool>(invalid_train));
    REQUIRE(invalid_train == TrainId::Invalid());
    REQUIRE(invalid_train.value == (std::numeric_limits<uint32_t>::max)());

    const CargoTypeId invalid_cargo = CargoTypeId::Invalid();
    REQUIRE_FALSE(invalid_cargo.IsValid());
    REQUIRE(invalid_cargo.value == (std::numeric_limits<uint8_t>::max)());

    const CompanyId valid_company{0};
    REQUIRE(valid_company.IsValid());
    REQUIRE(static_cast<bool>(valid_company));

    const StationId s0{0};
    const StationId s5{5};
    const StationId s5_copy{5};
    REQUIRE(s0 < s5);
    REQUIRE(s5 == s5_copy);
    REQUIRE(s5 < StationId::Invalid());

    REQUIRE_FALSE(EdgeId::Invalid().IsValid());
    REQUIRE_FALSE(NodeId::Invalid().IsValid());
    REQUIRE_FALSE(BlockId::Invalid().IsValid());
    REQUIRE_FALSE(TownId::Invalid().IsValid());
    REQUIRE_FALSE(IndustryId::Invalid().IsValid());
}

TEST_CASE("ManhattanDistance and ChebyshevDistance metrics", "[constants][types]") {
    REQUIRE(ManhattanDistance(TileCoord{5, 7, 0}, TileCoord{5, 7, 4}) == 0u);
    REQUIRE(ChebyshevDistance(TileCoord{5, 7, 0}, TileCoord{5, 7, 4}) == 0u);

    const TileCoord a{-10, 25, 0};
    const TileCoord b{15, -5, 3};
    REQUIRE(ManhattanDistance(a, b) == 55u);
    REQUIRE(ManhattanDistance(b, a) == 55u);
    REQUIRE(ChebyshevDistance(a, b) == 30u);
    REQUIRE(ChebyshevDistance(b, a) == 30u);

    // 64-bit intermediate difference prevents signed int32_t overflow
    const TileCoord low{-1000000000, -1000000000, 0};
    const TileCoord high{1000000000, 0, 0};
    REQUIRE(ManhattanDistance(low, high) == 3000000000u);
    REQUIRE(ChebyshevDistance(low, high) == 2000000000u);
}

TEST_CASE("Direction helpers, deltas, and Fixed16 arithmetic", "[constants][types]") {
    REQUIRE(IsDiagonalDirection(Direction::N));
    REQUIRE(IsDiagonalDirection(Direction::E));
    REQUIRE(IsDiagonalDirection(Direction::S));
    REQUIRE(IsDiagonalDirection(Direction::W));
    REQUIRE_FALSE(IsDiagonalDirection(Direction::NE));
    REQUIRE_FALSE(IsDiagonalDirection(Direction::SE));
    REQUIRE_FALSE(IsDiagonalDirection(Direction::SW));
    REQUIRE_FALSE(IsDiagonalDirection(Direction::NW));

    REQUIRE(ReverseDirection(Direction::N) == Direction::S);
    REQUIRE(ReverseDirection(Direction::NE) == Direction::SW);
    REQUIRE(ReverseDirection(Direction::E) == Direction::W);
    REQUIRE(ReverseDirection(Direction::SE) == Direction::NW);
    REQUIRE(ReverseDirection(Direction::S) == Direction::N);
    REQUIRE(ReverseDirection(Direction::SW) == Direction::NE);
    REQUIRE(ReverseDirection(Direction::W) == Direction::E);
    REQUIRE(ReverseDirection(Direction::NW) == Direction::SE);

    REQUIRE(DirectionDelta(Direction::N) == SubTileCoord{0, -1, 0});
    REQUIRE(DirectionDelta(Direction::NE) == SubTileCoord{1, -1, 0});
    REQUIRE(DirectionDelta(Direction::E) == SubTileCoord{1, 0, 0});
    REQUIRE(DirectionDelta(Direction::SE) == SubTileCoord{1, 1, 0});
    REQUIRE(DirectionDelta(Direction::S) == SubTileCoord{0, 1, 0});
    REQUIRE(DirectionDelta(Direction::SW) == SubTileCoord{-1, 1, 0});
    REQUIRE(DirectionDelta(Direction::W) == SubTileCoord{-1, 0, 0});
    REQUIRE(DirectionDelta(Direction::NW) == SubTileCoord{-1, -1, 0});

    for (uint8_t d = 0; d < static_cast<uint8_t>(Direction::Count); ++d) {
        const auto dir = static_cast<Direction>(d);
        const Direction rev = ReverseDirection(dir);
        REQUIRE(ReverseDirection(rev) == dir);
        REQUIRE((DirectionDelta(dir) + DirectionDelta(rev)) == SubTileCoord{0, 0, 0});
    }

    SubTileCoord pos{10, 20, 8};
    pos += SubTileCoord{3, -4, 0};
    REQUIRE(pos == SubTileCoord{13, 16, 8});
    pos -= SubTileCoord{1, 6, 8};
    REQUIRE(pos == SubTileCoord{12, 10, 0});

    const Fixed16 three = Fixed16::FromInt(3);
    const Fixed16 half = Fixed16::FromRaw(Fixed16::kScale / 2);
    const Fixed16 neg_quarter = Fixed16::FromRaw(-(Fixed16::kScale / 4));
    REQUIRE(three.ToIntFloor() == 3);
    REQUIRE((three + half).ToIntFloor() == 3);
    REQUIRE((three - half).ToIntFloor() == 2);
    REQUIRE(three.Mul(half).raw == Fixed16::kScale + Fixed16::kScale / 2);
    REQUIRE(three.Mul(half).ToIntFloor() == 1);
    REQUIRE(neg_quarter.ToIntFloor() == -1);
    REQUIRE(three.Mul(neg_quarter) < Fixed16::FromInt(0));

    REQUIRE(ClampValue(-5, 0, 10) == 0);
    REQUIRE(ClampValue(5, 0, 10) == 5);
    REQUIRE(ClampValue(15, 0, 10) == 10);
}

TEST_CASE("BinaryWriter/BinaryReader little-endian layout and sticky failure", "[rng][types]") {
    std::vector<uint8_t> buf;
    BinaryWriter w(buf);
    w.WriteU16(0x1234u);
    w.WriteU32(0x89ABCDEFu);
    w.WriteBool(false);
    w.WriteBool(true);
    w.WriteI64(-0x0102030405060708LL);
    REQUIRE(w.Size() == 2u + 4u + 1u + 1u + 8u);

    // Verify little-endian encoding for U16 and U32
    REQUIRE(buf[0] == 0x34u);
    REQUIRE(buf[1] == 0x12u);
    REQUIRE(buf[2] == 0xEFu);
    REQUIRE(buf[3] == 0xCDu);
    REQUIRE(buf[4] == 0xABu);
    REQUIRE(buf[5] == 0x89u);

    BinaryReader r(buf);
    REQUIRE(r.Ok());
    REQUIRE(r.Offset() == 0u);
    REQUIRE(r.Remaining() == buf.size());

    uint16_t u16 = 0;
    uint32_t u32 = 0;
    bool b0 = true;
    bool b1 = false;
    int64_t i64 = 0;
    REQUIRE(r.ReadU16(u16));
    REQUIRE(r.ReadU32(u32));
    REQUIRE(r.ReadBool(b0));
    REQUIRE(r.ReadBool(b1));
    REQUIRE(r.ReadI64(i64));
    REQUIRE(u16 == 0x1234u);
    REQUIRE(u32 == 0x89ABCDEFu);
    REQUIRE_FALSE(b0);
    REQUIRE(b1);
    REQUIRE(i64 == -0x0102030405060708LL);
    REQUIRE(r.Ok());
    REQUIRE(r.Remaining() == 0u);

    // Truncated stream: attempting U32 on 3 remaining bytes sets sticky !Ok()
    const std::array<uint8_t, 3> short_buf{0x01u, 0x02u, 0x03u};
    BinaryReader trunc(short_buf);
    uint32_t bad_u32 = 77u;
    uint8_t follow_u8 = 99u;
    REQUIRE_FALSE(trunc.ReadU32(bad_u32));
    REQUIRE_FALSE(trunc.Ok());
    REQUIRE(trunc.Remaining() == 0u);
    // Subsequent smaller read must still fail because Ok() is sticky false
    REQUIRE_FALSE(trunc.ReadU8(follow_u8));
    REQUIRE_FALSE(trunc.Ok());
    REQUIRE(bad_u32 == 77u);
    REQUIRE(follow_u8 == 99u);
}

TEST_CASE("Pcg32 deterministic sequences, range bounds, and chance", "[rng]") {
    Pcg32 a(1337ULL, 42ULL);
    Pcg32 b(1337ULL, 42ULL);
    Pcg32 diff_seed(1338ULL, 42ULL);
    Pcg32 diff_stream(1337ULL, 43ULL);

    bool differs_seed = false;
    bool differs_stream = false;
    for (int i = 0; i < 64; ++i) {
        const uint32_t va = a.NextU32();
        const uint32_t vb = b.NextU32();
        REQUIRE(va == vb);
        if (va != diff_seed.NextU32()) {
            differs_seed = true;
        }
        if (va != diff_stream.NextU32()) {
            differs_stream = true;
        }
    }
    REQUIRE(differs_seed);
    REQUIRE(differs_stream);

    // NextRange boundary cases and uniform bucket coverage
    REQUIRE(a.NextRange(0u) == 0u);
    REQUIRE(a.NextRange(1u) == 0u);
    std::array<uint32_t, 7> buckets{};
    for (int i = 0; i < 1400; ++i) {
        const uint32_t v = a.NextRange(7u);
        REQUIRE(v < 7u);
        ++buckets[v];
    }
    for (uint32_t count : buckets) {
        REQUIRE(count > 100u);
    }

    // NextInt bounds and edge cases
    REQUIRE(a.NextInt(5, 5) == 5);
    REQUIRE(a.NextInt(10, 5) == 10);
    for (int i = 0; i < 500; ++i) {
        const int32_t v = a.NextInt(-25, 25);
        REQUIRE(v >= -25);
        REQUIRE(v <= 25);
    }
    // Full 32-bit span
    const int32_t full_span_val = a.NextInt(std::numeric_limits<int32_t>::min(),
                                            std::numeric_limits<int32_t>::max());
    (void)full_span_val;

    // NextChance deterministic edge cases & empirical ratio
    for (int i = 0; i < 50; ++i) {
        REQUIRE_FALSE(a.NextChance(0u, 10u));
        REQUIRE_FALSE(a.NextChance(5u, 0u));
        REQUIRE(a.NextChance(5u, 5u));
        REQUIRE(a.NextChance(10u, 5u));
    }
    uint32_t hits = 0u;
    for (int i = 0; i < 4000; ++i) {
        if (a.NextChance(1u, 4u)) {
            ++hits;
        }
    }
    REQUIRE(hits > 800u);
    REQUIRE(hits < 1200u);
}

TEST_CASE("Pcg32 mid-stream Serialize/Deserialize parity and invalid stream rejection", "[rng]") {
    Pcg32 original(987654321ULL, 111111ULL);
    for (int i = 0; i < 37; ++i) {
        (void)original.NextU32();
        (void)original.NextRange(13u);
    }

    std::vector<uint8_t> buf;
    BinaryWriter w(buf);
    original.Serialize(w);
    REQUIRE(buf.size() == 16u);

    Pcg32 restored(1ULL, 2ULL);
    BinaryReader r(buf);
    REQUIRE(restored.Deserialize(r));
    REQUIRE(r.Ok());
    REQUIRE(r.Remaining() == 0u);
    REQUIRE(restored == original);

    for (int i = 0; i < 100; ++i) {
        REQUIRE(restored.NextU32() == original.NextU32());
        REQUIRE(restored.NextRange(99u) == original.NextRange(99u));
        REQUIRE(restored.NextInt(-50, 50) == original.NextInt(-50, 50));
        REQUIRE(restored.NextChance(3u, 8u) == original.NextChance(3u, 8u));
    }

    // Truncated buffer must fail
    const std::array<uint8_t, 12> truncated{};
    BinaryReader r_trunc(truncated);
    const Pcg32 snapshot = restored;
    REQUIRE_FALSE(restored.Deserialize(r_trunc));
    REQUIRE(restored == snapshot);

    // Even increment is invalid for PCG32 and must be rejected
    std::vector<uint8_t> bad_inc_buf;
    BinaryWriter w_bad(bad_inc_buf);
    w_bad.WriteU64(0x123456789ABCDEF0ULL);
    w_bad.WriteU64(0x0000000000000002ULL);  // even inc_
    BinaryReader r_bad(bad_inc_buf);
    REQUIRE_FALSE(restored.Deserialize(r_bad));
    REQUIRE(restored == snapshot);
}
