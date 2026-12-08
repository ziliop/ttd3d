#pragma once

#include "sim_core/Types.hpp"

#include <cstdint>

namespace ttd3d::sim {

class Pcg32 {
public:
    static constexpr uint64_t kMultiplier = 6364136223846793005ULL;
    static constexpr uint64_t kDefaultSeed = 0x853c49e6748fea9bULL;
    static constexpr uint64_t kDefaultStreamSeq = 0xda3e39cb94b95bdbULL;

    explicit Pcg32(uint64_t seed = kDefaultSeed,
                   uint64_t stream_seq = kDefaultStreamSeq) noexcept {
        state_ = 0ULL;
        inc_ = (stream_seq << 1u) | 1ULL;
        (void)NextU32();
        state_ += seed;
        (void)NextU32();
    }

    uint32_t NextU32() noexcept {
        const uint64_t oldstate = state_;
        state_ = oldstate * kMultiplier + inc_;
        const uint32_t xorshifted =
            static_cast<uint32_t>(((oldstate >> 18u) ^ oldstate) >> 27u);
        const uint32_t rot = static_cast<uint32_t>(oldstate >> 59u);
        return (xorshifted >> rot) | (xorshifted << ((~rot + 1u) & 31u));
    }

    uint32_t NextRange(uint32_t bound) noexcept {
        if (bound <= 1u) {
            return 0u;
        }
        const uint32_t threshold = (~bound + 1u) % bound;
        for (;;) {
            const uint32_t r = NextU32();
            if (r >= threshold) {
                return r % bound;
            }
        }
    }

    int32_t NextInt(int32_t min_inclusive, int32_t max_inclusive) noexcept {
        if (min_inclusive >= max_inclusive) {
            return min_inclusive;
        }
        const uint64_t span =
            static_cast<uint64_t>(static_cast<int64_t>(max_inclusive) -
                                  static_cast<int64_t>(min_inclusive)) +
            1ULL;
        if (span >= 0x100000000ULL) {
            return static_cast<int32_t>(static_cast<int64_t>(min_inclusive) +
                                        static_cast<int64_t>(NextU32()));
        }
        const uint32_t offset = NextRange(static_cast<uint32_t>(span));
        return static_cast<int32_t>(static_cast<int64_t>(min_inclusive) +
                                    static_cast<int64_t>(offset));
    }

    bool NextChance(uint32_t numerator, uint32_t denominator) noexcept {
        if (numerator == 0u || denominator == 0u) {
            return false;
        }
        if (numerator >= denominator) {
            return true;
        }
        return NextRange(denominator) < numerator;
    }

    void Serialize(BinaryWriter& w) const {
        w.WriteU64(state_);
        w.WriteU64(inc_);
    }

    bool Deserialize(BinaryReader& r) {
        uint64_t s = 0;
        uint64_t i = 0;
        if (!r.ReadU64(s) || !r.ReadU64(i)) {
            return false;
        }
        if ((i & 1ULL) == 0ULL) {
            return false;
        }
        state_ = s;
        inc_ = i;
        return true;
    }

    bool operator==(const Pcg32&) const noexcept = default;

private:
    uint64_t state_ = 0ULL;
    uint64_t inc_ = 1ULL;
};

}  // namespace ttd3d::sim
