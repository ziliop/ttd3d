#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <vector>

namespace ttd3d::sim {

[[nodiscard]] int SimCoreAbiVersion() noexcept;

template <typename Tag, typename IntT = uint32_t>
struct StrongId {
    using value_type = IntT;
    static constexpr IntT kInvalid = (std::numeric_limits<IntT>::max)();
    IntT value = kInvalid;

    constexpr StrongId() noexcept = default;
    constexpr explicit StrongId(IntT v) noexcept : value(v) {}
    static constexpr StrongId Invalid() noexcept { return StrongId{kInvalid}; }
    [[nodiscard]] constexpr bool IsValid() const noexcept { return value != kInvalid; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return IsValid(); }
    constexpr auto operator<=>(const StrongId&) const noexcept = default;
};

using TrainId = StrongId<struct TrainTag, uint32_t>;
using StationId = StrongId<struct StationTag, uint32_t>;
using EdgeId = StrongId<struct EdgeTag, uint32_t>;
using NodeId = StrongId<struct NodeTag, uint32_t>;
using BlockId = StrongId<struct BlockTag, uint32_t>;
using CargoTypeId = StrongId<struct CargoTypeTag, uint8_t>;
using CompanyId = StrongId<struct CompanyTag, uint8_t>;
using TownId = StrongId<struct TownTag, uint32_t>;
using IndustryId = StrongId<struct IndustryTag, uint32_t>;

struct TileCoord {
    int32_t x = 0;
    int32_t y = 0;
    uint8_t z = 0;

    constexpr auto operator<=>(const TileCoord&) const noexcept = default;
};

struct SubTileCoord {
    int32_t x = 0;
    int32_t y = 0;
    int32_t z = 0;

    constexpr auto operator<=>(const SubTileCoord&) const noexcept = default;

    constexpr SubTileCoord& operator+=(const SubTileCoord& rhs) noexcept {
        x += rhs.x;
        y += rhs.y;
        z += rhs.z;
        return *this;
    }

    constexpr SubTileCoord& operator-=(const SubTileCoord& rhs) noexcept {
        x -= rhs.x;
        y -= rhs.y;
        z -= rhs.z;
        return *this;
    }

    constexpr SubTileCoord operator+(const SubTileCoord& rhs) const noexcept {
        return SubTileCoord{x + rhs.x, y + rhs.y, z + rhs.z};
    }

    constexpr SubTileCoord operator-(const SubTileCoord& rhs) const noexcept {
        return SubTileCoord{x - rhs.x, y - rhs.y, z - rhs.z};
    }
};

namespace detail {
[[nodiscard]] constexpr int64_t AbsDiffI64(int32_t a, int32_t b) noexcept {
    const int64_t diff = static_cast<int64_t>(a) - static_cast<int64_t>(b);
    return diff < 0 ? -diff : diff;
}
}  // namespace detail

[[nodiscard]] constexpr uint32_t ManhattanDistance(TileCoord a, TileCoord b) noexcept {
    const int64_t dx = detail::AbsDiffI64(a.x, b.x);
    const int64_t dy = detail::AbsDiffI64(a.y, b.y);
    return static_cast<uint32_t>(dx + dy);
}

[[nodiscard]] constexpr uint32_t ChebyshevDistance(TileCoord a, TileCoord b) noexcept {
    const int64_t dx = detail::AbsDiffI64(a.x, b.x);
    const int64_t dy = detail::AbsDiffI64(a.y, b.y);
    return static_cast<uint32_t>(dx > dy ? dx : dy);
}

enum class Direction : uint8_t {
    N = 0,
    NE = 1,
    E = 2,
    SE = 3,
    S = 4,
    SW = 5,
    W = 6,
    NW = 7,
    Count = 8
};

[[nodiscard]] constexpr bool IsDiagonalDirection(Direction d) noexcept {
    return (static_cast<uint8_t>(d) & 1u) == 0u;
}

[[nodiscard]] constexpr Direction ReverseDirection(Direction d) noexcept {
    return static_cast<Direction>((static_cast<uint8_t>(d) + 4u) & 7u);
}

[[nodiscard]] constexpr SubTileCoord DirectionDelta(Direction d) noexcept {
    switch (d) {
        case Direction::N:  return SubTileCoord{0, -1, 0};
        case Direction::NE: return SubTileCoord{1, -1, 0};
        case Direction::E:  return SubTileCoord{1, 0, 0};
        case Direction::SE: return SubTileCoord{1, 1, 0};
        case Direction::S:  return SubTileCoord{0, 1, 0};
        case Direction::SW: return SubTileCoord{-1, 1, 0};
        case Direction::W:  return SubTileCoord{-1, 0, 0};
        case Direction::NW: return SubTileCoord{-1, -1, 0};
        default:            return SubTileCoord{0, 0, 0};
    }
}

struct Fixed16 {
    static constexpr int32_t kFracBits = 16;
    static constexpr int64_t kScale = 1LL << kFracBits;

    int64_t raw = 0;

    static constexpr Fixed16 FromInt(int64_t v) noexcept {
        return Fixed16{v << kFracBits};
    }

    static constexpr Fixed16 FromRaw(int64_t raw_value) noexcept {
        return Fixed16{raw_value};
    }

    [[nodiscard]] constexpr int64_t ToIntFloor() const noexcept {
        return raw >> kFracBits;
    }

    [[nodiscard]] constexpr Fixed16 Mul(Fixed16 other) const noexcept {
        return Fixed16{(raw * other.raw) >> kFracBits};
    }

    constexpr Fixed16 operator+(Fixed16 rhs) const noexcept {
        return Fixed16{raw + rhs.raw};
    }

    constexpr Fixed16 operator-(Fixed16 rhs) const noexcept {
        return Fixed16{raw - rhs.raw};
    }

    constexpr auto operator<=>(const Fixed16&) const noexcept = default;
};

template <typename T>
[[nodiscard]] constexpr T ClampValue(T v, T lo, T hi) noexcept {
    return v < lo ? lo : (hi < v ? hi : v);
}

class BinaryWriter {
public:
    explicit BinaryWriter(std::vector<uint8_t>& buffer) noexcept : buffer_(buffer) {}

    void WriteU8(uint8_t v) {
        buffer_.push_back(v);
    }

    void WriteU16(uint16_t v) {
        buffer_.push_back(static_cast<uint8_t>(v & 0xFFu));
        buffer_.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
    }

    void WriteU32(uint32_t v) {
        buffer_.push_back(static_cast<uint8_t>(v & 0xFFu));
        buffer_.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
        buffer_.push_back(static_cast<uint8_t>((v >> 16u) & 0xFFu));
        buffer_.push_back(static_cast<uint8_t>((v >> 24u) & 0xFFu));
    }

    void WriteI32(int32_t v) {
        WriteU32(static_cast<uint32_t>(v));
    }

    void WriteU64(uint64_t v) {
        for (uint32_t shift = 0; shift < 64; shift += 8) {
            buffer_.push_back(static_cast<uint8_t>((v >> shift) & 0xFFu));
        }
    }

    void WriteI64(int64_t v) {
        WriteU64(static_cast<uint64_t>(v));
    }

    void WriteBool(bool v) {
        WriteU8(v ? 1u : 0u);
    }

    void WriteBytes(std::span<const uint8_t> bytes) {
        buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
    }

    [[nodiscard]] size_t Size() const noexcept {
        return buffer_.size();
    }

private:
    std::vector<uint8_t>& buffer_;
};

class BinaryReader {
public:
    explicit BinaryReader(std::span<const uint8_t> data) noexcept : data_(data) {}

    [[nodiscard]] bool Ok() const noexcept {
        return ok_;
    }

    [[nodiscard]] size_t Remaining() const noexcept {
        return ok_ ? (data_.size() - offset_) : 0u;
    }

    [[nodiscard]] size_t Offset() const noexcept {
        return offset_;
    }

    bool ReadU8(uint8_t& out) noexcept {
        if (!Require(1u)) {
            return false;
        }
        out = data_[offset_++];
        return true;
    }

    bool ReadU16(uint16_t& out) noexcept {
        if (!Require(2u)) {
            return false;
        }
        out = static_cast<uint16_t>(data_[offset_]) |
              (static_cast<uint16_t>(data_[offset_ + 1u]) << 8u);
        offset_ += 2u;
        return true;
    }

    bool ReadU32(uint32_t& out) noexcept {
        if (!Require(4u)) {
            return false;
        }
        out = static_cast<uint32_t>(data_[offset_]) |
              (static_cast<uint32_t>(data_[offset_ + 1u]) << 8u) |
              (static_cast<uint32_t>(data_[offset_ + 2u]) << 16u) |
              (static_cast<uint32_t>(data_[offset_ + 3u]) << 24u);
        offset_ += 4u;
        return true;
    }

    bool ReadI32(int32_t& out) noexcept {
        uint32_t u = 0;
        if (!ReadU32(u)) {
            return false;
        }
        out = static_cast<int32_t>(u);
        return true;
    }

    bool ReadU64(uint64_t& out) noexcept {
        if (!Require(8u)) {
            return false;
        }
        uint64_t val = 0;
        for (size_t i = 0; i < 8u; ++i) {
            val |= static_cast<uint64_t>(data_[offset_ + i]) << (i * 8u);
        }
        offset_ += 8u;
        out = val;
        return true;
    }

    bool ReadI64(int64_t& out) noexcept {
        uint64_t u = 0;
        if (!ReadU64(u)) {
            return false;
        }
        out = static_cast<int64_t>(u);
        return true;
    }

    bool ReadBool(bool& out) noexcept {
        uint8_t v = 0;
        if (!ReadU8(v)) {
            return false;
        }
        out = (v != 0u);
        return true;
    }

    bool ReadBytes(std::span<uint8_t> out) noexcept {
        if (!Require(out.size())) {
            return false;
        }
        if (!out.empty()) {
            std::memcpy(out.data(), data_.data() + offset_, out.size());
            offset_ += out.size();
        }
        return true;
    }

private:
    bool Require(size_t count) noexcept {
        if (!ok_ || count > (data_.size() - offset_)) {
            ok_ = false;
            return false;
        }
        return true;
    }

    std::span<const uint8_t> data_;
    size_t offset_ = 0u;
    bool ok_ = true;
};

class Fnv1a64 {
public:
    static constexpr uint64_t kOffsetBasis = 14695981039346656037ULL;
    static constexpr uint64_t kPrime = 1099511628211ULL;

    constexpr Fnv1a64() noexcept = default;

    constexpr void Update(std::span<const uint8_t> bytes) noexcept {
        for (uint8_t b : bytes) {
            hash_ ^= static_cast<uint64_t>(b);
            hash_ *= kPrime;
        }
    }

    [[nodiscard]] constexpr uint64_t Digest() const noexcept {
        return hash_;
    }

private:
    uint64_t hash_ = kOffsetBasis;
};

}  // namespace ttd3d::sim
