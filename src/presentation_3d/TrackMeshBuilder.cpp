#include "presentation_3d/TrackMeshBuilder.hpp"

#include <algorithm>
#include <cmath>

namespace ttd3d::presentation {

namespace {

[[nodiscard]] constexpr float Dot(const Vec3f& a, const Vec3f& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

void AppendTriUE5(
    MeshData& mesh,
    const Vec3f& a,
    Vec3f b,
    Vec3f c,
    const Vec3f& desired_n,
    const Vec2f& uv0,
    Vec2f uv1,
    Vec2f uv2,
    const Vec3f& color) {
    const Vec3f un = desired_n.Normalized();
    if (Dot(Vec3f::Cross(c - a, b - a), un) < 0.0f) {
        std::swap(b, c);
        std::swap(uv1, uv2);
    }
    const uint32_t base = static_cast<uint32_t>(mesh.positions.size());
    mesh.positions.push_back(a);
    mesh.positions.push_back(b);
    mesh.positions.push_back(c);

    mesh.normals.push_back(un);
    mesh.normals.push_back(un);
    mesh.normals.push_back(un);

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

void AppendBoxSegment(
    MeshData& mesh,
    const Vec3f& start,
    const Vec3f& end,
    const Vec3f& right,
    const Vec3f& up,
    float half_width,
    float bottom_z_offset,
    float top_z_offset,
    const Vec3f& color) {
    const Vec3f s_bl = start - right * half_width + up * bottom_z_offset;
    const Vec3f s_br = start + right * half_width + up * bottom_z_offset;
    const Vec3f s_tl = start - right * half_width + up * top_z_offset;
    const Vec3f s_tr = start + right * half_width + up * top_z_offset;

    const Vec3f e_bl = end - right * half_width + up * bottom_z_offset;
    const Vec3f e_br = end + right * half_width + up * bottom_z_offset;
    const Vec3f e_tl = end - right * half_width + up * top_z_offset;
    const Vec3f e_tr = end + right * half_width + up * top_z_offset;

    const float seg_len = (end - start).Length();
    const float u_len = seg_len / 200.0f;
    const float u_wid = (half_width * 2.0f) / 200.0f;
    const float u_hgt = (top_z_offset - bottom_z_offset) / 200.0f;

    auto add_quad = [&](const Vec3f& v0, const Vec3f& v1, const Vec3f& v2, const Vec3f& v3,
                        const Vec3f& n, const Vec2f& uv0, const Vec2f& uv1, const Vec2f& uv2, const Vec2f& uv3) {
        AppendTriUE5(mesh, v0, v1, v2, n, uv0, uv1, uv2, color);
        AppendTriUE5(mesh, v0, v2, v3, n, uv0, uv2, uv3, color);
    };

    const Vec3f left = right * -1.0f;
    const Vec3f fwd = (seg_len > 1e-4f) ? ((end - start) * (1.0f / seg_len)) : Vec3f{1.0f, 0.0f, 0.0f};
    const Vec3f back = fwd * -1.0f;

    // Top face
    add_quad(s_tl, e_tl, e_tr, s_tr, up, {0.0f, 0.0f}, {0.0f, u_len}, {u_wid, u_len}, {u_wid, 0.0f});
    // Left face
    add_quad(s_bl, e_bl, e_tl, s_tl, left, {0.0f, 0.0f}, {u_len, 0.0f}, {u_len, u_hgt}, {0.0f, u_hgt});
    // Right face
    add_quad(s_tr, e_tr, e_br, s_br, right, {0.0f, u_hgt}, {u_len, u_hgt}, {u_len, 0.0f}, {0.0f, 0.0f});
    // End caps
    add_quad(s_bl, s_tl, s_tr, s_br, back, {0.0f, 0.0f}, {0.0f, u_hgt}, {u_wid, u_hgt}, {u_wid, 0.0f});
    add_quad(e_br, e_tr, e_tl, e_bl, fwd, {0.0f, 0.0f}, {0.0f, u_hgt}, {u_wid, u_hgt}, {u_wid, 0.0f});
}

[[nodiscard]] bool HasRoadAt(
    const std::vector<ttd3d::sim::RoadRenderInfo>& roads,
    int32_t x,
    int32_t y) noexcept {
    for (const auto& r : roads) {
        if (r.tile.x == x && r.tile.y == y) {
            return true;
        }
    }
    return false;
}

}  // namespace

void TrackMeshBuilder::BuildTrackMesh(
    const ttd3d::sim::TrackNetwork& network,
    MeshData& out_mesh,
    const WorldScaleConfig& cfg) const {
    const ttd3d::sim::WorldMap empty_map{};
    BuildTrackMesh(network, empty_map, out_mesh, cfg);
}

void TrackMeshBuilder::BuildTrackMesh(
    const ttd3d::sim::TrackNetwork& network,
    const ttd3d::sim::WorldMap& map,
    MeshData& out_mesh,
    const WorldScaleConfig& cfg) const {
    out_mesh.Clear();
    const bool has_map = (map.Width() > 0 && map.Height() > 0);
    const Vec3f ballast_col{0.42f, 0.36f, 0.30f};
    const Vec3f rail_col{0.72f, 0.74f, 0.78f};
    const Vec3f sleeper_col{0.32f, 0.22f, 0.14f};

    for (const auto& edge : network.Edges()) {
        if (!edge.active) {
            continue;
        }

        const ttd3d::sim::EdgeId rev_id = network.FindReverseEdge(edge.id);
        if (rev_id.IsValid() && rev_id.value < edge.id.value) {
            continue;
        }

        const auto& from_node = network.GetNode(edge.from);
        const auto& to_node = network.GetNode(edge.to);

        float start_z = 0.0f;
        float end_z = 0.0f;
        if (has_map) {
            start_z = static_cast<float>(map.GetHeight(from_node.tile)) * cfg.height_step_cm;
            end_z = static_cast<float>(map.GetHeight(to_node.tile)) * cfg.height_step_cm;
        } else {
            if (edge.slope == ttd3d::sim::SlopeType::Up) {
                end_z = cfg.height_step_cm;
            } else if (edge.slope == ttd3d::sim::SlopeType::Down) {
                start_z = cfg.height_step_cm;
            }
        }

        const Vec3f p0 = SubTileToWorld(from_node.sub_tile, start_z, cfg);
        const Vec3f p1 = SubTileToWorld(to_node.sub_tile, end_z, cfg);
        const Vec3f delta = p1 - p0;
        const float len = delta.Length();
        if (len <= 1e-3f) {
            continue;
        }

        const Vec3f forward = delta.Normalized();
        Vec3f right = Vec3f::Cross(forward, Vec3f{0.0f, 0.0f, 1.0f});
        if (right.LengthSquared() <= 1e-6f) {
            right = {1.0f, 0.0f, 0.0f};
        } else {
            right = right.Normalized();
        }
        const Vec3f up = Vec3f::Cross(right, forward).Normalized();

        AppendBoxSegment(
            out_mesh, p0, p1, right, up,
            cfg.ballast_width_cm * 0.5f, 0.0f, cfg.ballast_height_cm, ballast_col);

        const float half_gauge = cfg.track_gauge_cm * 0.5f;
        const float half_rail = cfg.rail_width_cm * 0.5f;
        const float rail_bottom = cfg.ballast_height_cm;
        const float rail_top = cfg.ballast_height_cm + cfg.rail_height_cm;

        AppendBoxSegment(
            out_mesh, p0 - right * half_gauge, p1 - right * half_gauge, right, up,
            half_rail, rail_bottom, rail_top, rail_col);

        AppendBoxSegment(
            out_mesh, p0 + right * half_gauge, p1 + right * half_gauge, right, up,
            half_rail, rail_bottom, rail_top, rail_col);

        const float spacing = std::max(cfg.sleeper_spacing_cm, 20.0f);
        const uint32_t sleeper_count = std::max(1u, static_cast<uint32_t>(len / spacing));
        const float half_sleeper_w = cfg.sleeper_width_cm * 0.5f;
        const float half_sleeper_l = cfg.sleeper_length_cm * 0.5f;
        const float sleeper_top = cfg.ballast_height_cm + cfg.sleeper_height_cm * 0.5f;

        for (uint32_t i = 0; i < sleeper_count; ++i) {
            const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(sleeper_count);
            const Vec3f center = p0 + delta * t;
            AppendBoxSegment(
                out_mesh,
                center - forward * half_sleeper_l,
                center + forward * half_sleeper_l,
                right, up, half_sleeper_w, cfg.ballast_height_cm, sleeper_top, sleeper_col);
        }
    }
}

void TrackMeshBuilder::BuildRoadMesh(
    const std::vector<ttd3d::sim::RoadRenderInfo>& roads,
    const ttd3d::sim::WorldMap& map,
    MeshData& out_mesh,
    const WorldScaleConfig& cfg) const {
    out_mesh.Clear();
    const bool has_map = (map.Width() > 0 && map.Height() > 0);
    const Vec3f up{0.0f, 0.0f, 1.0f};
    const Vec3f right_x{-1.0f, 0.0f, 0.0f};
    const Vec3f right_y{0.0f, 1.0f, 0.0f};

    const Vec3f curb_col{0.68f, 0.69f, 0.66f};
    const Vec3f asphalt_col{0.28f, 0.30f, 0.33f};
    const Vec3f stripe_col{0.94f, 0.94f, 0.90f};

    for (const auto& r : roads) {
        const float z = has_map
            ? (static_cast<float>(map.GetHeight(r.tile)) * cfg.height_step_cm + 6.0f)
            : 6.0f;
        const float cx = (static_cast<float>(r.tile.x) + 0.5f) * cfg.tile_size_cm;
        const float cy = (static_cast<float>(r.tile.y) + 0.5f) * cfg.tile_size_cm;
        const float half = cfg.tile_size_cm * 0.5f;

        const bool conn_e = HasRoadAt(roads, r.tile.x + 1, r.tile.y);
        const bool conn_w = HasRoadAt(roads, r.tile.x - 1, r.tile.y);
        const bool conn_n = HasRoadAt(roads, r.tile.x, r.tile.y - 1);
        const bool conn_s = HasRoadAt(roads, r.tile.x, r.tile.y + 1);
        const bool any_ns = conn_n || conn_s;
        const bool any_ew = conn_e || conn_w || !any_ns;

        // Center intersection pad (curb + asphalt)
        AppendBoxSegment(out_mesh, {cx - 310.0f, cy, z}, {cx + 310.0f, cy, z}, right_y, up, 310.0f, 0.0f, 10.0f, curb_col);
        AppendBoxSegment(out_mesh, {cx - 250.0f, cy, z}, {cx + 250.0f, cy, z}, right_y, up, 250.0f, 0.0f, 16.0f, asphalt_col);

        if (any_ew) {
            const float x0 = conn_w ? (cx - half) : (cx - 280.0f);
            const float x1 = conn_e ? (cx + half) : (cx + 280.0f);
            AppendBoxSegment(out_mesh, {x0, cy, z}, {x1, cy, z}, right_y, up, 295.0f, 0.0f, 10.0f, curb_col);
            AppendBoxSegment(out_mesh, {x0, cy, z}, {x1, cy, z}, right_y, up, 240.0f, 0.0f, 16.0f, asphalt_col);
            // Dashed white centerlines
            for (int d = -1; d <= 1; ++d) {
                const float dx = cx + static_cast<float>(d) * 440.0f;
                AppendBoxSegment(out_mesh, {dx - 110.0f, cy, z}, {dx + 110.0f, cy, z}, right_y, up, 22.0f, 16.0f, 20.0f, stripe_col);
            }
        }
        if (any_ns) {
            const float y0 = conn_n ? (cy - half) : (cy - 280.0f);
            const float y1 = conn_s ? (cy + half) : (cy + 280.0f);
            AppendBoxSegment(out_mesh, {cx, y0, z}, {cx, y1, z}, right_x, up, 295.0f, 0.0f, 10.0f, curb_col);
            AppendBoxSegment(out_mesh, {cx, y0, z}, {cx, y1, z}, right_x, up, 240.0f, 0.0f, 16.0f, asphalt_col);
            for (int d = -1; d <= 1; ++d) {
                const float dy = cy + static_cast<float>(d) * 440.0f;
                AppendBoxSegment(out_mesh, {cx, dy - 110.0f, z}, {cx, dy + 110.0f, z}, right_x, up, 22.0f, 16.0f, 20.0f, stripe_col);
            }
        }
    }
}

}  // namespace ttd3d::presentation
