#include "presentation_3d/NativeCatenary.hpp"
#include "presentation_3d/NativeRailPath.hpp"

#include <algorithm>
#include <array>
#include <span>

namespace ttd3d::presentation {
namespace {

constexpr Vec3f kMastColor{0.27f, 0.31f, 0.32f};
constexpr Vec3f kBracketColor{0.37f, 0.40f, 0.39f};
constexpr Vec3f kWireColor{0.31f, 0.24f, 0.17f};
constexpr Vec3f kMessengerColor{0.27f, 0.30f, 0.29f};

struct CatenaryProfile {
    float contact_height;
    float mast_offset;
    float messenger_clearance;
};

constexpr CatenaryProfile Profile(NativeOverheadKind kind) {
    return kind == NativeOverheadKind::Rail ? CatenaryProfile{560.0f, 300.0f, 100.0f}
                                           : CatenaryProfile{505.0f, 315.0f, 66.0f};
}

void AppendBeamFace(MeshData& mesh, Vec3f a, Vec3f b, Vec3f c, Vec3f d, Vec3f color) {
    const uint32_t start = static_cast<uint32_t>(mesh.positions.size());
    const Vec3f normal = Vec3f::Cross(b - a, c - a).Normalized();
    constexpr float uv_scale = 0.001f;
    for (Vec3f v : {a, b, c, d}) {
        mesh.positions.push_back(v);
        mesh.normals.push_back(normal);
        mesh.uvs.push_back({v.x * uv_scale, (v.y + v.z) * uv_scale});
        mesh.colors.push_back(color);
    }
    // Unreal front face winding is clockwise viewed from the face normal.
    mesh.indices.insert(mesh.indices.end(), {start, start + 2, start + 1, start, start + 3, start + 2});
}

void AppendBeam(MeshData& mesh, Vec3f from, Vec3f to, float width, Vec3f color) {
    const Vec3f line = to - from;
    if (line.LengthSquared() < 1e-6f) return;
    const Vec3f direction = line.Normalized();
    const Vec3f reference = std::abs(direction.z) > 0.9f ? Vec3f{0.0f, 1.0f, 0.0f} : Vec3f{0.0f, 0.0f, 1.0f};
    const float half = width * 0.5f;
    const Vec3f side = Vec3f::Cross(reference, direction).Normalized() * half;
    const Vec3f up = Vec3f::Cross(direction, side) * half;
    const std::array corners{side + up, up - side, (side + up) * -1.0f, side - up};
    for (size_t i = 0; i < corners.size(); ++i) {
        const size_t next = (i + 1) % corners.size();
        AppendBeamFace(mesh, from + corners[i], from + corners[next], to + corners[next], to + corners[i], color);
    }
    AppendBeamFace(mesh, from + corners[3], from + corners[2], from + corners[1], from + corners[0], color);
    AppendBeamFace(mesh, to + corners[0], to + corners[1], to + corners[2], to + corners[3], color);
}

void AppendWire(MeshData& mesh, std::span<const Vec3f> points, float width, Vec3f color) {
    const uint32_t start = static_cast<uint32_t>(mesh.positions.size());
    const float half = width * 0.5f;
    for (size_t i = 0; i < points.size(); ++i) {
        const Vec3f direction = (points[std::min(i + 1, points.size() - 1)] -
            points[i == 0 ? i : i - 1]).Normalized();
        const Vec3f side = Vec3f::Cross({0.0f, 0.0f, 1.0f}, direction).Normalized();
        const Vec3f up = Vec3f::Cross(direction, side);
        for (const Vec3f normal : {side + up, up - side, (side + up) * -1.0f, side - up}) {
            const Vec3f vertex = points[i] + normal * half;
            mesh.positions.push_back(vertex);
            mesh.normals.push_back(normal.Normalized());
            mesh.uvs.push_back({vertex.x * 0.001f, vertex.y * 0.001f});
            mesh.colors.push_back(color);
        }
    }
    for (uint32_t i = 1; i < points.size(); ++i) {
        const uint32_t previous = start + (i - 1) * 4;
        const uint32_t current = previous + 4;
        for (uint32_t side = 0; side < 4; ++side) {
            const uint32_t next = (side + 1) % 4;
            mesh.indices.insert(mesh.indices.end(), {previous + side, current + next, previous + next,
                previous + side, current + side, current + next});
        }
    }
}

template <typename Sample>
void AppendWires(MeshData& mesh, const CatenaryProfile& profile, int segments, const Sample& surface_point,
    bool detailed, bool support_at_start = false) {
    auto wire = [&](float t) { return surface_point(t) + Vec3f{0.0f, 0.0f, profile.contact_height}; };
    auto messenger = [&](float t) {
        // Between supports the messenger wire sags toward the contact wire,
        // whose height follows the track grade.
        const float fraction = support_at_start ? (1.0f - 0.56f * t * t) : (0.44f + 2.24f * t * (1.0f - t));
        return wire(t) + Vec3f{0.0f, 0.0f, profile.messenger_clearance * fraction};
    };
    std::array<Vec3f, 17> contact_points;
    std::array<Vec3f, 17> messenger_points;
    const size_t count = static_cast<size_t>(segments + 1);
    for (size_t point = 0; point < count; ++point) {
        const float t = static_cast<float>(point) / static_cast<float>(segments);
        contact_points[point] = wire(t);
        messenger_points[point] = messenger(t);
    }
    AppendWire(mesh, {contact_points.data(), count}, 7.0f, kWireColor);
    if (!detailed) return;
    AppendWire(mesh, {messenger_points.data(), count}, 5.0f, kMessengerColor);
    for (const float t : {1.0f / 3.0f, 2.0f / 3.0f}) {
        AppendBeam(mesh, wire(t), messenger(t), 4.0f, kMessengerColor);
    }
}

void AppendMast(MeshData& mesh, const CatenaryProfile& profile, Vec3f base, Vec3f center, bool detailed) {
    const Vec3f contact = center + Vec3f{0.0f, 0.0f, profile.contact_height};
    const Vec3f arm_end = contact + Vec3f{0.0f, 0.0f, detailed ? profile.messenger_clearance : 0.0f};
    const Vec3f top{base.x, base.y, arm_end.z + 22.0f};
    const Vec3f brace_start{base.x, base.y, contact.z - 78.0f};
    AppendBeam(mesh, base, top, 19.0f, kMastColor);
    AppendBeam(mesh, top, arm_end, 12.0f, kBracketColor);
    if (detailed) AppendBeam(mesh, brace_start, arm_end, 9.0f, kBracketColor);
}

Vec3f GroundPoint(const NativeRoadTileInput& tile, Vec2f local, float offset) {
    return {(static_cast<float>(tile.tile_x) + local.x) * tile.tile_size_cm,
            (static_cast<float>(tile.tile_y) + local.y) * tile.tile_size_cm,
            SampleNativeTileTerrainZ(local.x, local.y, tile.z_north, tile.z_east, tile.z_south, tile.z_west) + offset};
}

Vec2f MastAnchor(Vec2f local, Vec2f tangent, float offset_uv, bool flip) {
    const float length = std::sqrt(tangent.x * tangent.x + tangent.y * tangent.y);
    const float scale = length > 0.0f ? (flip ? -offset_uv : offset_uv) / length : 0.0f;
    return {std::clamp(local.x - tangent.y * scale, 0.035f, 0.965f),
            std::clamp(local.y + tangent.x * scale, 0.035f, 0.965f)};
}

} // namespace

void AppendNativeTileCatenary(const NativeCatenaryTile& tile, MeshData& mesh) {
    const auto& surface = tile.surface;
    if (surface.tile_size_cm <= 0.0f) return;
    const bool flip = ((surface.tile_x ^ surface.tile_y) & 1) != 0;

    bool have_rail_mast = false;
    for (uint8_t bit = 0; bit < kNativeRailPaths.size(); ++bit) {
        if ((tile.rail_track_bits & (1u << bit)) == 0) continue;
        const NativeRailPath& path = kNativeRailPaths[bit];
        constexpr CatenaryProfile profile = Profile(NativeOverheadKind::Rail);
        auto sample = [&](float t) {
            const Vec2f uv = path.Point(t);
            Vec3f point = GroundPoint(surface, uv, surface.base_z_offset_cm);
            point.z = SampleNativeRailPathZ(uv, surface.z_north, surface.z_east, surface.z_south, surface.z_west)
                + surface.base_z_offset_cm;
            return point;
        };
        const int segments = bit < 2 ? (tile.detailed ? 2 : 1) : (tile.detailed ? 6 : 3);
        AppendWires(mesh, profile, segments, sample, tile.detailed);
        if (tile.allow_rail_masts && !have_rail_mast && (tile.detailed || !flip)) {
            const Vec2f anchor = MastAnchor(path.Point(0.5f), path.Tangent(0.5f),
                profile.mast_offset / surface.tile_size_cm, flip);
            AppendMast(mesh, profile, GroundPoint(surface, anchor, 0.0f), sample(0.5f), tile.detailed);
            have_rail_mast = true;
        }
    }

    // Where both powered networks use the same edge, one wire and its mast
    // serve their shared centerline. Bits stay separate in the bridge data.
    const uint8_t road_wires = (tile.road_bits | tile.tram_bits) & kNativeRoadBitsAll;
    constexpr CatenaryProfile profile = Profile(NativeOverheadKind::Road);
    constexpr Vec2f center{0.5f, 0.5f};
    bool have_mast = false;
    for (uint8_t bit = 0; bit < 4; ++bit) {
        if ((road_wires & (1u << bit)) == 0) continue;
        const NativeRoadEdgePoint edge = ResolveNativeRoadBitEdge(bit, surface.z_north, surface.z_east, surface.z_south, surface.z_west);
        auto sample = [&](float t) { return GroundPoint(surface, center + (edge.local_uv - center) * t, surface.base_z_offset_cm); };
        AppendWires(mesh, profile, tile.detailed ? 2 : 1, sample, tile.detailed, true);
        if (!have_mast && (tile.detailed || !flip)) {
            const Vec2f anchor = MastAnchor(center, edge.dir_xy, profile.mast_offset / surface.tile_size_cm, flip);
            AppendMast(mesh, profile, GroundPoint(surface, anchor, 0.0f), sample(0.0f), tile.detailed);
            have_mast = true;
        }
    }
}

void AppendNativeCatenaryStraight(Vec3f start, Vec3f end, NativeOverheadKind kind, bool add_mast, bool detailed, MeshData& mesh) {
    const Vec3f along = end - start;
    const float length = along.Length();
    if (length < 1e-3f) return;
    const CatenaryProfile profile = Profile(kind);
    auto sample = [&](float t) { return start + along * t; };
    const int segments = std::clamp(static_cast<int>(std::ceil(length / (detailed ? 400.0f : 900.0f))), 2, 16);
    AppendWires(mesh, profile, segments, sample, detailed);
    if (add_mast) {
        const Vec3f middle = sample(0.5f);
        const Vec3f side = Vec3f::Cross({0.0f, 0.0f, 1.0f}, along).Normalized();
        AppendMast(mesh, profile, middle + side * profile.mast_offset, middle, detailed);
    }
}

} // namespace ttd3d::presentation
