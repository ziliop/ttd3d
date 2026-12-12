#include "presentation_3d/TerrainMeshBuilder.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace ttd3d::presentation {

namespace {

[[nodiscard]] bool HasWaterNeighbor(const ttd3d::sim::WorldMap& map, int32_t x, int32_t y) noexcept {
    static constexpr int32_t kDx[4] = {-1, 1, 0, 0};
    static constexpr int32_t kDy[4] = {0, 0, -1, 1};
    for (int i = 0; i < 4; ++i) {
        const ttd3d::sim::TileCoord n{x + kDx[i], y + kDy[i], 0};
        if (map.IsInBounds(n) && map.GetTile(n).terrain == ttd3d::sim::TerrainType::Water) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] constexpr float Dot(const Vec3f& a, const Vec3f& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

constexpr float kSmoothTerrainMinNormalZ = 0.75f;

[[nodiscard]] Vec3f UpwardAreaNormal(const Vec3f& a, const Vec3f& b, const Vec3f& c) noexcept {
    Vec3f normal = Vec3f::Cross(c - a, b - a);
    if (normal.z < 0.0f) normal = normal * -1.0f;
    return normal;
}

void AccumulateLandTriangleNormal(
    std::vector<Vec3f>& corner_normals,
    int32_t map_width,
    const std::array<int32_t, 3>& corner_x,
    const std::array<int32_t, 3>& corner_y,
    const Vec3f& a,
    const Vec3f& b,
    const Vec3f& c) {
    const Vec3f area_normal = UpwardAreaNormal(a, b, c);
    if (area_normal.LengthSquared() <= 1e-8f) return;
    if (area_normal.z / area_normal.Length() < kSmoothTerrainMinNormalZ) return;

    const size_t stride = static_cast<size_t>(map_width + 1);
    for (size_t vertex = 0; vertex < corner_x.size(); ++vertex) {
        const size_t index = static_cast<size_t>(corner_y[vertex]) * stride +
            static_cast<size_t>(corner_x[vertex]);
        corner_normals[index] = corner_normals[index] + area_normal;
    }
}

[[nodiscard]] Vec3f SmoothedLandCornerNormal(
    const std::vector<Vec3f>& corner_normals,
    int32_t map_width,
    int32_t corner_x,
    int32_t corner_y,
    const Vec3f& face_normal) noexcept {
    if (face_normal.z < kSmoothTerrainMinNormalZ) return face_normal;
    const size_t index = static_cast<size_t>(corner_y) * static_cast<size_t>(map_width + 1) +
        static_cast<size_t>(corner_x);
    const Vec3f accumulated = corner_normals[index];
    return accumulated.LengthSquared() > 1e-8f ? accumulated.Normalized() : face_normal;
}

[[nodiscard]] float SmoothSpatialNoise(int32_t x, int32_t y) noexcept {
    const float fx = static_cast<float>(x);
    const float fy = static_cast<float>(y);
    const float w1 = std::sin(fx * 0.37f + fy * 0.23f) * std::cos(fx * 0.19f - fy * 0.41f);
    const float w2 = std::sin(fx * 0.83f - fy * 0.67f) * 0.45f;
    return std::clamp(0.5f + 0.35f * w1 + 0.15f * w2, 0.0f, 1.0f);
}

[[nodiscard]] Vec3f LerpVec3(const Vec3f& a, const Vec3f& b, float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    return {a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * u, a.z + (b.z - a.z) * u};
}

[[nodiscard]] Vec3f ColorForSlopedTile(
    const ttd3d::sim::WorldMap& map,
    int32_t x,
    int32_t y,
    ttd3d::sim::TileData tile,
    const Vec3f& normal,
    float slope_shade) noexcept {
    const float macro = SmoothSpatialNoise(x, y);
    const float micro = 0.95f + 0.08f * SmoothSpatialNoise(x * 3 + 7, y * 3 + 11);
    const float h_shade = (0.93f + 0.02f * static_cast<float>(std::min<uint8_t>(tile.height, 7u))) * slope_shade;

    if (tile.terrain == ttd3d::sim::TerrainType::Water) {
        const Vec3f deep_water{0.07f, 0.28f, 0.62f};
        const Vec3f shallow_water{0.14f, 0.48f, 0.72f};
        const bool near_land = !HasWaterNeighbor(map, x - 1, y) || !HasWaterNeighbor(map, x + 1, y);
        return LerpVec3(deep_water, shallow_water, near_land ? 0.65f : macro * 0.45f) * micro;
    }
    if (HasWaterNeighbor(map, x, y) && tile.height <= 1u) {
        const Vec3f sand{0.68f, 0.61f, 0.42f};
        const Vec3f pebble{0.54f, 0.50f, 0.38f};
        return LerpVec3(pebble, sand, macro) * (slope_shade * micro);
    }

    Vec3f base_col{0.24f, 0.48f, 0.16f};
    if (tile.terrain == ttd3d::sim::TerrainType::FarmField) {
        const uint32_t parcel_id = static_cast<uint32_t>((x / 4) * 7 + (y / 4) * 13) % 4u;
        const float furrow = 0.94f + 0.08f * ((((x + y) & 1) == 0) ? 1.0f : 0.0f);
        switch (parcel_id) {
            case 0u: base_col = LerpVec3({0.20f, 0.46f, 0.13f}, {0.28f, 0.56f, 0.17f}, macro) * furrow; break;
            case 1u: base_col = LerpVec3({0.56f, 0.48f, 0.17f}, {0.68f, 0.58f, 0.22f}, macro) * furrow; break;
            case 2u: base_col = LerpVec3({0.33f, 0.23f, 0.14f}, {0.42f, 0.30f, 0.18f}, macro) * furrow; break;
            default: base_col = LerpVec3({0.28f, 0.46f, 0.16f}, {0.38f, 0.54f, 0.21f}, macro) * furrow; break;
        }
    } else if (tile.terrain == ttd3d::sim::TerrainType::Forest) {
        base_col = LerpVec3({0.14f, 0.36f, 0.12f}, {0.22f, 0.44f, 0.16f}, macro) * h_shade;
    } else if (tile.terrain == ttd3d::sim::TerrainType::Hill) {
        const Vec3f highland_olive{0.34f, 0.42f, 0.19f};
        const Vec3f highland_heather{0.42f, 0.39f, 0.23f};
        base_col = LerpVec3(highland_olive, highland_heather, macro) * h_shade;
    } else {
        // Lowland Grass: organic meadow variation
        const Vec3f lush_meadow{0.21f, 0.46f, 0.15f};
        const Vec3f warm_clover{0.31f, 0.52f, 0.19f};
        base_col = LerpVec3(lush_meadow, warm_clover, macro) * h_shade;
    }

    // Slope- & elevation-aware rocky cliff blending
    const float steepness = std::clamp((0.92f - normal.z) * 5.0f, 0.0f, 1.0f);
    const float elev_rock = (tile.height >= 4u) ? std::clamp(static_cast<float>(tile.height - 3u) * 0.22f, 0.0f, 0.65f) : 0.0f;
    const float rock_blend = std::max(steepness, elev_rock * (0.5f + 0.5f * macro));
    if (rock_blend > 0.02f) {
        const Vec3f rock_col = LerpVec3({0.42f, 0.40f, 0.36f}, {0.54f, 0.50f, 0.44f}, macro) * slope_shade;
        base_col = LerpVec3(base_col, rock_col, rock_blend);
    }

    return base_col * micro;
}

void AppendTriUE5(
    MeshData& mesh,
    const Vec3f& v0,
    Vec3f v1,
    Vec3f v2,
    const Vec2f& uv0,
    Vec2f uv1,
    Vec2f uv2,
    const Vec3f& color,
    const Vec3f& desired_n) {
    const Vec3f n = desired_n.Normalized();
    if (Dot(Vec3f::Cross(v2 - v0, v1 - v0), n) < 0.0f) {
        std::swap(v1, v2);
        std::swap(uv1, uv2);
    }

    const uint32_t base = static_cast<uint32_t>(mesh.positions.size());
    mesh.positions.push_back(v0);
    mesh.positions.push_back(v1);
    mesh.positions.push_back(v2);

    mesh.normals.push_back(n);
    mesh.normals.push_back(n);
    mesh.normals.push_back(n);

    mesh.uvs.push_back(uv0);
    mesh.uvs.push_back(uv1);
    mesh.uvs.push_back(uv2);

    mesh.colors.push_back(color);
    mesh.colors.push_back(color);
    mesh.colors.push_back(color);

    mesh.indices.push_back(base + 0u);
    mesh.indices.push_back(base + 1u);
    mesh.indices.push_back(base + 2u);
}

void AppendTerrainTriUE5(
    MeshData& mesh,
    const Vec3f& v0,
    Vec3f v1,
    Vec3f v2,
    const Vec2f& uv0,
    Vec2f uv1,
    Vec2f uv2,
    const Vec3f& color,
    const Vec3f& desired_face_normal,
    const Vec3f& vertex_normal0,
    Vec3f vertex_normal1,
    Vec3f vertex_normal2) {
    const Vec3f face_normal = desired_face_normal.Normalized();
    if (Dot(Vec3f::Cross(v2 - v0, v1 - v0), face_normal) < 0.0f) {
        std::swap(v1, v2);
        std::swap(uv1, uv2);
        std::swap(vertex_normal1, vertex_normal2);
    }

    const uint32_t base = static_cast<uint32_t>(mesh.positions.size());
    mesh.positions.push_back(v0);
    mesh.positions.push_back(v1);
    mesh.positions.push_back(v2);
    mesh.normals.push_back(vertex_normal0.Normalized());
    mesh.normals.push_back(vertex_normal1.Normalized());
    mesh.normals.push_back(vertex_normal2.Normalized());
    mesh.uvs.push_back(uv0);
    mesh.uvs.push_back(uv1);
    mesh.uvs.push_back(uv2);
    mesh.colors.push_back(color);
    mesh.colors.push_back(color);
    mesh.colors.push_back(color);
    mesh.indices.push_back(base);
    mesh.indices.push_back(base + 1u);
    mesh.indices.push_back(base + 2u);
}

void AppendFenceBox(
    MeshData& mesh,
    const Vec3f& p0,
    const Vec3f& p1,
    const Vec3f& right,
    float half_thick,
    float z_bot,
    float z_top,
    const Vec3f& col) {
    const Vec3f up{0.0f, 0.0f, 1.0f};
    const Vec3f s_bl = p0 - right * half_thick + up * z_bot;
    const Vec3f s_br = p0 + right * half_thick + up * z_bot;
    const Vec3f s_tl = p0 - right * half_thick + up * z_top;
    const Vec3f s_tr = p0 + right * half_thick + up * z_top;
    const Vec3f e_bl = p1 - right * half_thick + up * z_bot;
    const Vec3f e_br = p1 + right * half_thick + up * z_bot;
    const Vec3f e_tl = p1 - right * half_thick + up * z_top;
    const Vec3f e_tr = p1 + right * half_thick + up * z_top;

    auto quad = [&](const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& d, const Vec3f& n) {
        AppendTriUE5(mesh, a, b, c, {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, col, n);
        AppendTriUE5(mesh, a, c, d, {0.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}, col, n);
    };
    quad(s_tl, e_tl, e_tr, s_tr, up);
    quad(s_bl, e_bl, e_tl, s_tl, right * -1.0f);
    quad(s_tr, e_tr, e_br, s_br, right);
}

void AppendFenceStrip(
    MeshData& mesh,
    const Vec3f& a,
    const Vec3f& b,
    float height_cm) {
    const Vec3f delta = b - a;
    const float len = delta.Length();
    if (len <= 1e-2f) return;
    const Vec3f fwd = delta * (1.0f / len);
    const Vec3f right = Vec3f::Cross(fwd, Vec3f{0.0f, 0.0f, 1.0f}).Normalized();
    const Vec3f fence_col{0.92f, 0.92f, 0.88f};

    // Two horizontal wooden rails
    AppendFenceBox(mesh, a, b, right, 6.0f, height_cm * 0.35f, height_cm * 0.52f, fence_col);
    AppendFenceBox(mesh, a, b, right, 6.0f, height_cm * 0.72f, height_cm * 0.90f, fence_col);

    // 4 vertical fence posts along the tile edge
    for (int i = 0; i < 4; ++i) {
        const float t0 = (static_cast<float>(i) + 0.1f) / 4.0f;
        const Vec3f pc = a + delta * t0;
        AppendFenceBox(mesh, pc - fwd * 10.0f, pc + fwd * 10.0f, right, 10.0f, 0.0f, height_cm, fence_col);
    }
}

}  // namespace

void TerrainMeshBuilder::BuildTerrainMesh(
    const ttd3d::sim::WorldMap& map,
    MeshData& out_mesh,
    const WorldScaleConfig& cfg) const {
    out_mesh.Clear();
    if (map.Width() <= 0 || map.Height() <= 0) {
        return;
    }

    const size_t approx_tiles = static_cast<size_t>(map.Width()) * static_cast<size_t>(map.Height());
    out_mesh.positions.reserve(approx_tiles * 6u);
    out_mesh.normals.reserve(approx_tiles * 6u);
    out_mesh.uvs.reserve(approx_tiles * 6u);
    out_mesh.colors.reserve(approx_tiles * 6u);
    out_mesh.indices.reserve(approx_tiles * 6u);

    const float ts = cfg.tile_size_cm;
    const bool has_corners = !map.CornerHeights().empty();

    auto tri_normal = [](const Vec3f& a, const Vec3f& b, const Vec3f& c) -> Vec3f {
        return UpwardAreaNormal(a, b, c).Normalized();
    };

    // Accumulate area-weighted normals at shared native map corners before
    // emitting per-tile vertices. Water and very steep faces stay out of the
    // smooth field, preserving hard coast and cliff boundaries.
    const size_t corner_stride = static_cast<size_t>(map.Width() + 1);
    std::vector<Vec3f> smooth_corner_normals;
    if (has_corners) {
        smooth_corner_normals.resize(corner_stride * static_cast<size_t>(map.Height() + 1));
        for (int32_t y = 0; y < map.Height(); ++y) {
            for (int32_t x = 0; x < map.Width(); ++x) {
                const ttd3d::sim::TileData tile = map.GetTile({x, y, 0});
                if (tile.terrain == ttd3d::sim::TerrainType::Water) continue;

                const float x0 = static_cast<float>(x) * ts;
                const float x1 = x0 + ts;
                const float y0 = static_cast<float>(y) * ts;
                const float y1 = y0 + ts;
                const float z00 = static_cast<float>(map.GetCornerHeight(x, y)) * cfg.height_step_cm;
                const float z10 = static_cast<float>(map.GetCornerHeight(x + 1, y)) * cfg.height_step_cm;
                const float z11 = static_cast<float>(map.GetCornerHeight(x + 1, y + 1)) * cfg.height_step_cm;
                const float z01 = static_cast<float>(map.GetCornerHeight(x, y + 1)) * cfg.height_step_cm;

                const Vec3f p00{x0, y0, z00};
                const Vec3f p10{x1, y0, z10};
                const Vec3f p11{x1, y1, z11};
                const Vec3f p01{x0, y1, z01};
                if (std::abs(z00 - z11) <= std::abs(z10 - z01)) {
                    AccumulateLandTriangleNormal(
                        smooth_corner_normals, map.Width(), {x, x, x + 1}, {y, y + 1, y + 1}, p00, p01, p11);
                    AccumulateLandTriangleNormal(
                        smooth_corner_normals, map.Width(), {x, x + 1, x + 1}, {y, y + 1, y}, p00, p11, p10);
                } else {
                    AccumulateLandTriangleNormal(
                        smooth_corner_normals, map.Width(), {x + 1, x, x}, {y, y, y + 1}, p10, p00, p01);
                    AccumulateLandTriangleNormal(
                        smooth_corner_normals, map.Width(), {x + 1, x, x + 1}, {y, y + 1, y + 1}, p10, p01, p11);
                }
            }
        }
    }

    for (int32_t y = 0; y < map.Height(); ++y) {
        for (int32_t x = 0; x < map.Width(); ++x) {
            const ttd3d::sim::TileData tile = map.GetTile({x, y, 0});
            const float x0 = static_cast<float>(x) * ts;
            const float x1 = x0 + ts;
            const float y0 = static_cast<float>(y) * ts;
            const float y1 = y0 + ts;

            float z00 = static_cast<float>(tile.height) * cfg.height_step_cm;
            float z10 = z00;
            float z11 = z00;
            float z01 = z00;

            if (has_corners) {
                z00 = static_cast<float>(map.GetCornerHeight(x, y)) * cfg.height_step_cm;
                z10 = static_cast<float>(map.GetCornerHeight(x + 1, y)) * cfg.height_step_cm;
                z11 = static_cast<float>(map.GetCornerHeight(x + 1, y + 1)) * cfg.height_step_cm;
                z01 = static_cast<float>(map.GetCornerHeight(x, y + 1)) * cfg.height_step_cm;
            }

            const Vec3f p00{x0, y0, z00};
            const Vec3f p10{x1, y0, z10};
            const Vec3f p11{x1, y1, z11};
            const Vec3f p01{x0, y1, z01};

            auto tri_shade = [](const Vec3f& n) -> float {
                const float dot = n.x * (-0.45f) + n.y * (-0.45f) + n.z * 0.77f;
                return std::clamp(0.84f + 0.24f * dot, 0.78f, 1.08f);
            };
            auto land_corner_normal = [&](int32_t corner_x, int32_t corner_y, const Vec3f& face_normal) {
                if (!has_corners || tile.terrain == ttd3d::sim::TerrainType::Water) return face_normal;
                return SmoothedLandCornerNormal(smooth_corner_normals, map.Width(), corner_x, corner_y, face_normal);
            };

            const Vec2f uv00{static_cast<float>(x), static_cast<float>(y)};
            const Vec2f uv10{static_cast<float>(x + 1), static_cast<float>(y)};
            const Vec2f uv11{static_cast<float>(x + 1), static_cast<float>(y + 1)};
            const Vec2f uv01{static_cast<float>(x), static_cast<float>(y + 1)};

            // UE5 CW winding from above (+Z): p00 -> p01 -> p11 and p00 -> p11 -> p10
            if (std::abs(z00 - z11) <= std::abs(z10 - z01)) {
                const Vec3f n1 = tri_normal(p00, p01, p11);
                const Vec3f n2 = tri_normal(p00, p11, p10);
                const Vec3f n00 = land_corner_normal(x, y, n1);
                const Vec3f n01 = land_corner_normal(x, y + 1, n1);
                const Vec3f n11 = land_corner_normal(x + 1, y + 1, n1);
                const Vec3f n10 = land_corner_normal(x + 1, y, n2);
                const Vec3f shade1 = (n00 + n01 + n11).Normalized();
                const Vec3f shade2 = (n00 + n11 + n10).Normalized();
                const Vec3f c1 = ColorForSlopedTile(map, x, y, tile, shade1, tri_shade(shade1));
                const Vec3f c2 = ColorForSlopedTile(map, x, y, tile, shade2, tri_shade(shade2));
                AppendTerrainTriUE5(out_mesh, p00, p01, p11, uv00, uv01, uv11, c1, n1, n00, n01, n11);
                AppendTerrainTriUE5(out_mesh, p00, p11, p10, uv00, uv11, uv10, c2, n2, n00, n11, n10);
            } else {
                const Vec3f n1 = tri_normal(p10, p00, p01);
                const Vec3f n2 = tri_normal(p10, p01, p11);
                const Vec3f n10 = land_corner_normal(x + 1, y, n1);
                const Vec3f n00 = land_corner_normal(x, y, n1);
                const Vec3f n01 = land_corner_normal(x, y + 1, n1);
                const Vec3f n11 = land_corner_normal(x + 1, y + 1, n2);
                const Vec3f shade1 = (n10 + n00 + n01).Normalized();
                const Vec3f shade2 = (n10 + n01 + n11).Normalized();
                const Vec3f c1 = ColorForSlopedTile(map, x, y, tile, shade1, tri_shade(shade1));
                const Vec3f c2 = ColorForSlopedTile(map, x, y, tile, shade2, tri_shade(shade2));
                AppendTerrainTriUE5(out_mesh, p10, p00, p01, uv10, uv00, uv01, c1, n1, n10, n00, n01);
                AppendTerrainTriUE5(out_mesh, p10, p01, p11, uv10, uv01, uv11, c2, n2, n10, n01, n11);
            }

            // White farm fences along 4x4 FarmField parcel borders (just like OpenTTD)
            if (tile.terrain == ttd3d::sim::TerrainType::FarmField) {
                if ((x % 4) == 0) {
                    AppendFenceStrip(out_mesh, p00, p01, 45.0f);
                }
                if ((y % 4) == 0) {
                    AppendFenceStrip(out_mesh, p00, p10, 45.0f);
                }
            }
        }
    }
}

}  // namespace ttd3d::presentation
