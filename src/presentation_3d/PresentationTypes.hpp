#pragma once

#include "sim_core/TtdConstants.hpp"
#include "sim_core/Types.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ttd3d::presentation {

inline constexpr float kPi = 3.14159265358979323846f;

struct Vec2f {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Vec2f operator+(const Vec2f& o) const noexcept { return {x + o.x, y + o.y}; }
    constexpr Vec2f operator-(const Vec2f& o) const noexcept { return {x - o.x, y - o.y}; }
    constexpr Vec2f operator*(float s) const noexcept { return {x * s, y * s}; }
};

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3f operator+(const Vec3f& o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3f operator-(const Vec3f& o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3f operator*(float s) const noexcept { return {x * s, y * s, z * s}; }

    [[nodiscard]] float LengthSquared() const noexcept {
        return x * x + y * y + z * z;
    }

    [[nodiscard]] float Length() const noexcept {
        return std::sqrt(LengthSquared());
    }

    [[nodiscard]] Vec3f Normalized() const noexcept {
        const float len = Length();
        if (len <= 1e-6f) {
            return {0.0f, 0.0f, 1.0f};
        }
        const float inv = 1.0f / len;
        return {x * inv, y * inv, z * inv};
    }

    [[nodiscard]] static constexpr Vec3f Cross(const Vec3f& a, const Vec3f& b) noexcept {
        return {
            a.y * b.z - a.z * b.y,
            a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x,
        };
    }
};

struct Quatf {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;

    [[nodiscard]] Quatf Normalized() const noexcept {
        const float len = std::sqrt(x * x + y * y + z * z + w * w);
        if (len <= 1e-6f) {
            return {0.0f, 0.0f, 0.0f, 1.0f};
        }
        const float inv = 1.0f / len;
        return {x * inv, y * inv, z * inv, w * inv};
    }

    /// Unreal Z-up right/left-handed yaw (around +Z) and pitch (around +Y).
    [[nodiscard]] static Quatf FromYawPitch(float yaw_rad, float pitch_rad = 0.0f) noexcept {
        const float hy = yaw_rad * 0.5f;
        const float hp = pitch_rad * 0.5f;
        const float cy = std::cos(hy);
        const float sy = std::sin(hy);
        const float cp = std::cos(hp);
        const float sp = std::sin(hp);

        // q = q_yaw(Z) * q_pitch(Y)
        return Quatf{
            -sy * sp,
            cy * sp,
            sy * cp,
            cy * cp,
        }.Normalized();
    }
};

struct Transform3D {
    Vec3f position{};
    Quatf rotation{};
    Vec3f scale{1.0f, 1.0f, 1.0f};
};

struct WorldScaleConfig {
    float tile_size_cm = 1600.0f;
    float subtile_size_cm = 100.0f;
    float height_step_cm = 200.0f;
    float track_gauge_cm = 143.5f;
    float rail_height_cm = 18.0f;
    float rail_width_cm = 12.0f;
    float ballast_width_cm = 360.0f;
    float ballast_height_cm = 25.0f;
    float sleeper_spacing_cm = 80.0f;
    float sleeper_width_cm = 240.0f;
    float sleeper_length_cm = 26.0f;
    float sleeper_height_cm = 12.0f;
};

[[nodiscard]] inline Vec3f SubTileToWorld(
    ttd3d::sim::SubTileCoord st,
    float z_cm,
    const WorldScaleConfig& cfg) noexcept {
    return {
        static_cast<float>(st.x) * cfg.subtile_size_cm,
        static_cast<float>(st.y) * cfg.subtile_size_cm,
        z_cm,
    };
}

[[nodiscard]] inline Vec2f DirectionToUnitVec2(ttd3d::sim::Direction dir) noexcept {
    constexpr float kInvSqrt2 = 0.7071067811865475244f;
    switch (dir) {
        case ttd3d::sim::Direction::N:  return {0.0f, -1.0f};
        case ttd3d::sim::Direction::NE: return {kInvSqrt2, -kInvSqrt2};
        case ttd3d::sim::Direction::E:  return {1.0f, 0.0f};
        case ttd3d::sim::Direction::SE: return {kInvSqrt2, kInvSqrt2};
        case ttd3d::sim::Direction::S:  return {0.0f, 1.0f};
        case ttd3d::sim::Direction::SW: return {-kInvSqrt2, kInvSqrt2};
        case ttd3d::sim::Direction::W:  return {-1.0f, 0.0f};
        case ttd3d::sim::Direction::NW: return {-kInvSqrt2, -kInvSqrt2};
    }
    return {0.0f, -1.0f};
}

[[nodiscard]] inline float DirectionToYawRad(ttd3d::sim::Direction dir) noexcept {
    const Vec2f v = DirectionToUnitVec2(dir);
    return std::atan2(v.y, v.x);
}

struct CarVisualPose {
    uint32_t car_index = 0;
    Transform3D transform{};
    float soot_weathering = 0.0f;
    float distance_along_track = 0.0f;
};

struct TrainVisualState {
    ttd3d::sim::TrainId id{};
    ttd3d::sim::CompanyId owner{};
    uint16_t cur_speed = 0;
    float soot_weathering = 0.0f;
    std::vector<CarVisualPose> cars{};
};

enum class PropVisualCategory : uint8_t {
    Passengers = 0,
    BulkPile = 1,
    Crate = 2,
    LiquidTank = 3,
    Livestock = 4,
    Valuables = 5,
};

struct PropInstanceData {
    Transform3D transform{};
    ttd3d::sim::StationId station_id{};
    ttd3d::sim::CargoTypeId cargo_type{};
    PropVisualCategory category = PropVisualCategory::Crate;
    float fill_ratio = 0.0f;
};

struct MeshData {
    std::vector<Vec3f> positions{};
    std::vector<Vec3f> normals{};
    std::vector<Vec2f> uvs{};
    std::vector<Vec3f> colors{};
    std::vector<uint32_t> indices{};

    void Clear() noexcept {
        positions.clear();
        normals.clear();
        uvs.clear();
        colors.clear();
        indices.clear();
    }

    [[nodiscard]] bool IsValid() const noexcept {
        const size_t vcount = positions.size();
        if (normals.size() != vcount || uvs.size() != vcount) {
            return false;
        }
        if (!colors.empty() && colors.size() != vcount) {
            return false;
        }
        if ((indices.size() % 3u) != 0u) {
            return false;
        }
        for (const uint32_t idx : indices) {
            if (static_cast<size_t>(idx) >= vcount) {
                return false;
            }
        }
        return true;
    }
};

}  // namespace ttd3d::presentation
