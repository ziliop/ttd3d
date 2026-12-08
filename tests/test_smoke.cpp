#include <catch2/catch_test_macros.hpp>

#include "sim_core/DeterministicRng.hpp"
#include "sim_core/TtdConstants.hpp"
#include "sim_core/Types.hpp"

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

using namespace ttd3d::sim;

TEST_CASE("SimCore ABI version and StrongId basics", "[smoke]") {
    REQUIRE(SimCoreAbiVersion() == 1);

    TrainId invalid_id;
    REQUIRE_FALSE(invalid_id.IsValid());
    REQUIRE_FALSE(static_cast<bool>(invalid_id));
    REQUIRE(invalid_id == TrainId::Invalid());

    TrainId t1{42};
    TrainId t2{43};
    REQUIRE(t1.IsValid());
    REQUIRE(static_cast<bool>(t1));
    REQUIRE(t1 < t2);

    CargoTypeId c{1};
    REQUIRE(c.IsValid());
    REQUIRE(c.value == 1);
}

TEST_CASE("Coordinates, directions, and Fixed16 helpers", "[smoke]") {
    const TileCoord a{10, 20, 1};
    const TileCoord b{13, 16, 2};
    REQUIRE(ManhattanDistance(a, b) == 7u);
    REQUIRE(ChebyshevDistance(a, b) == 4u);

    SubTileCoord s{16, 32, 8};
    const SubTileCoord delta = DirectionDelta(Direction::SE);
    s += delta;
    REQUIRE(s == SubTileCoord{17, 33, 8});
    REQUIRE((s - delta) == SubTileCoord{16, 32, 8});
    REQUIRE((s + DirectionDelta(Direction::NW)) == SubTileCoord{16, 32, 8});

    REQUIRE(IsDiagonalDirection(Direction::N));
    REQUIRE(IsDiagonalDirection(Direction::E));
    REQUIRE_FALSE(IsDiagonalDirection(Direction::NE));
    REQUIRE(ReverseDirection(Direction::N) == Direction::S);
    REQUIRE(ReverseDirection(Direction::SW) == Direction::NE);

    const Fixed16 f1 = Fixed16::FromInt(3);
    const Fixed16 f2 = Fixed16::FromRaw(Fixed16::kScale / 2);  // 0.5
    REQUIRE(f1.Mul(f2).ToIntFloor() == 1);
    REQUIRE((f1 + f2).ToIntFloor() == 3);
    REQUIRE(ClampValue(15, 0, 10) == 10);
}

TEST_CASE("BinaryWriter, BinaryReader, and Fnv1a64 round-trip", "[smoke]") {
    std::vector<uint8_t> buf;
    BinaryWriter w(buf);
    w.WriteU8(0xAAu);
    w.WriteU16(0x1234u);
    w.WriteU32(0xDEADBEEFu);
    w.WriteI32(-123456);
    w.WriteU64(0x0123456789ABCDEFULL);
    w.WriteI64(-9876543210LL);
    w.WriteBool(true);
    const std::array<uint8_t, 3> payload{7, 8, 9};
    w.WriteBytes(payload);

    BinaryReader r(buf);
    REQUIRE(r.Ok());
    REQUIRE(r.Remaining() == buf.size());

    uint8_t u8 = 0;
    uint16_t u16 = 0;
    uint32_t u32 = 0;
    int32_t i32 = 0;
    uint64_t u64 = 0;
    int64_t i64 = 0;
    bool b = false;
    std::array<uint8_t, 3> out_payload{};

    REQUIRE(r.ReadU8(u8));
    REQUIRE(r.ReadU16(u16));
    REQUIRE(r.ReadU32(u32));
    REQUIRE(r.ReadI32(i32));
    REQUIRE(r.ReadU64(u64));
    REQUIRE(r.ReadI64(i64));
    REQUIRE(r.ReadBool(b));
    REQUIRE(r.ReadBytes(out_payload));
    REQUIRE(r.Ok());
    REQUIRE(r.Remaining() == 0u);

    REQUIRE(u8 == 0xAAu);
    REQUIRE(u16 == 0x1234u);
    REQUIRE(u32 == 0xDEADBEEFu);
    REQUIRE(i32 == -123456);
    REQUIRE(u64 == 0x0123456789ABCDEFULL);
    REQUIRE(i64 == -9876543210LL);
    REQUIRE(b == true);
    REQUIRE(out_payload == payload);

    // Sticky out-of-bounds check
    uint8_t extra = 0;
    REQUIRE_FALSE(r.ReadU8(extra));
    REQUIRE_FALSE(r.Ok());
    REQUIRE(r.Remaining() == 0u);

    Fnv1a64 h1;
    Fnv1a64 h2;
    h1.Update(buf);
    h2.Update(buf);
    REQUIRE(h1.Digest() == h2.Digest());
    REQUIRE(h1.Digest() != Fnv1a64::kOffsetBasis);
}

TEST_CASE("Pcg32 determinism and serialization", "[smoke]") {
    Pcg32 rng_a(123456789ULL, 987654321ULL);
    Pcg32 rng_b(123456789ULL, 987654321ULL);

    for (int i = 0; i < 100; ++i) {
        REQUIRE(rng_a.NextU32() == rng_b.NextU32());
        REQUIRE(rng_a.NextRange(17) == rng_b.NextRange(17));
        const int32_t v = rng_a.NextInt(-10, 10);
        REQUIRE(v >= -10);
        REQUIRE(v <= 10);
        REQUIRE(v == rng_b.NextInt(-10, 10));
    }

    std::vector<uint8_t> bytes;
    BinaryWriter w(bytes);
    rng_a.Serialize(w);

    Pcg32 rng_restored(0ULL, 0ULL);
    BinaryReader r(bytes);
    REQUIRE(rng_restored.Deserialize(r));
    REQUIRE(rng_restored == rng_a);
    REQUIRE(rng_restored.NextU32() == rng_b.NextU32());
}

TEST_CASE("Classic cargo specs match specification", "[smoke]") {
    REQUIRE(kClassicCargoSpecs.size() == NUM_CLASSIC_CARGO_TYPES);
    REQUIRE(NUM_CLASSIC_CARGO_TYPES == 11);

    REQUIRE(kClassicCargoSpecs[0].slot_id == 0);
    REQUIRE(std::string_view(kClassicCargoSpecs[0].name) == "Passengers");
    REQUIRE(kClassicCargoSpecs[0].initial_payment == 3185);
    REQUIRE(kClassicCargoSpecs[0].days1 == 0);
    REQUIRE(kClassicCargoSpecs[0].days2 == 24);
    REQUIRE_FALSE(kClassicCargoSpecs[0].is_freight);

    REQUIRE(kClassicCargoSpecs[1].slot_id == 1);
    REQUIRE(std::string_view(kClassicCargoSpecs[1].name) == "Coal");
    REQUIRE(kClassicCargoSpecs[1].initial_payment == 5916);
    REQUIRE(kClassicCargoSpecs[1].days1 == 7);
    REQUIRE(kClassicCargoSpecs[1].days2 == 255);
    REQUIRE(kClassicCargoSpecs[1].is_freight);

    REQUIRE(kClassicCargoSpecs[10].slot_id == 10);
    REQUIRE(std::string_view(kClassicCargoSpecs[10].name) == "Valuables");
    REQUIRE(kClassicCargoSpecs[10].initial_payment == 7509);
}
