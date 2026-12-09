#include "presentation_3d/NativeRoadSurface.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace ttd3d::presentation {

namespace native_road_detail {

struct RoadPalette {
    Vec3f asphalt_outer{};
    Vec3f asphalt_crown{};
    Vec3f curb_top{};
    Vec3f curb_inner{};
    Vec3f curb_outer{};
    Vec3f edge_marking{};
    Vec3f center_marking{};
    Vec3f crossing_deck{};
    Vec3f crossing_border{};
    Vec3f stop_bar{};
    Vec3f tram_bed{};
    Vec3f tram_bed_edge{};
    Vec3f tram_rail{};
};

[[nodiscard]] RoadPalette SelectRoadPalette(const NativeRoadTileInput& tile) noexcept {
    RoadPalette p{};
    const bool snow = (tile.feature_flags & kNativeSurfaceSnow) != 0u;
    const bool desert = (tile.feature_flags & kNativeSurfaceDesert) != 0u;

    if (snow) {
        p.asphalt_outer = {0.235f, 0.248f, 0.265f};
        p.asphalt_crown = {0.205f, 0.218f, 0.235f};
        p.curb_top = tile.is_town_owned ? Vec3f{0.56f, 0.58f, 0.60f} : Vec3f{0.50f, 0.52f, 0.54f};
        p.curb_inner = {0.38f, 0.40f, 0.42f};
        p.curb_outer = {0.34f, 0.36f, 0.38f};
    } else if (desert) {
        p.asphalt_outer = {0.210f, 0.200f, 0.182f};
        p.asphalt_crown = {0.185f, 0.178f, 0.164f};
        p.curb_top = tile.is_town_owned ? Vec3f{0.54f, 0.50f, 0.43f} : Vec3f{0.49f, 0.45f, 0.39f};
        p.curb_inner = {0.37f, 0.34f, 0.29f};
        p.curb_outer = {0.33f, 0.29f, 0.24f};
    } else {
        p.asphalt_outer = {0.168f, 0.175f, 0.180f};
        p.asphalt_crown = {0.146f, 0.153f, 0.158f};
        p.curb_top = tile.is_town_owned ? Vec3f{0.50f, 0.51f, 0.49f} : Vec3f{0.45f, 0.46f, 0.44f};
        p.curb_inner = {0.33f, 0.34f, 0.33f};
        p.curb_outer = {0.27f, 0.28f, 0.26f};
    }

    p.edge_marking = {0.54f, 0.56f, 0.54f};
    p.center_marking = {0.66f, 0.67f, 0.62f};
    p.crossing_deck = {0.23f, 0.22f, 0.20f};
    p.crossing_border = {0.14f, 0.14f, 0.14f};
    p.stop_bar = {0.62f, 0.63f, 0.60f};
    p.tram_bed = {0.25f, 0.26f, 0.26f};
    p.tram_bed_edge = {0.19f, 0.20f, 0.20f};
    p.tram_rail = {0.33f, 0.35f, 0.37f};
    return p;
}

[[nodiscard]] Vec3f TileWorldPoint(
    const NativeRoadTileInput& tile,
    float u,
    float v,
    float z_extra_cm) noexcept {
    const float origin_x = static_cast<float>(tile.tile_x) * tile.tile_size_cm;
    const float origin_y = static_cast<float>(tile.tile_y) * tile.tile_size_cm;
    const float ground_z = SampleNativeTileTerrainZ(
        u, v, tile.z_north, tile.z_east, tile.z_south, tile.z_west);
    return {
        origin_x + u * tile.tile_size_cm,
        origin_y + v * tile.tile_size_cm,
        ground_z + z_extra_cm,
    };
}

void AppendRoadTriangle(
    MeshData& mesh,
    Vec3f a,
    Vec3f b,
    Vec3f c,
    Vec3f ca,
    Vec3f cb,
    Vec3f cc,
    float uv_scale,
    bool force_upward) {
    Vec3f n = Vec3f::Cross(b - a, c - a);
    if (n.LengthSquared() <= 1e-8f) {
        return;
    }
    n = n.Normalized();
    if (force_upward && n.z < 0.0f) {
        std::swap(b, c);
        std::swap(cb, cc);
        n = n * -1.0f;
    }

    const uint32_t base = static_cast<uint32_t>(mesh.positions.size());
    const std::array<Vec3f, 3> pts = {a, b, c};
    const std::array<Vec3f, 3> cols = {ca, cb, cc};
    for (size_t i = 0; i < 3; ++i) {
        mesh.positions.push_back(pts[i]);
        mesh.normals.push_back(n);
        mesh.uvs.push_back({pts[i].x * uv_scale, pts[i].y * uv_scale});
        mesh.colors.push_back(cols[i]);
    }
    // Reverse indices relative to right-handed Cross(B-A, C-A) so Unreal's
    // left-handed front-face test matches AppendNativeTriangle.
    mesh.indices.push_back(base);
    mesh.indices.push_back(base + 2u);
    mesh.indices.push_back(base + 1u);
}

void AppendRoadQuad(
    MeshData& mesh,
    const Vec3f& a,
    const Vec3f& b,
    const Vec3f& c,
    const Vec3f& d,
    const Vec3f& ca,
    const Vec3f& cb,
    const Vec3f& cc,
    const Vec3f& cd,
    float uv_scale,
    bool force_upward) {
    AppendRoadTriangle(mesh, a, b, c, ca, cb, cc, uv_scale, force_upward);
    AppendRoadTriangle(mesh, a, c, d, ca, cc, cd, uv_scale, force_upward);
}

void AppendRoadQuadUniform(
    MeshData& mesh,
    const Vec3f& a,
    const Vec3f& b,
    const Vec3f& c,
    const Vec3f& d,
    const Vec3f& col,
    float uv_scale,
    bool force_upward) {
    AppendRoadQuad(mesh, a, b, c, d, col, col, col, col, uv_scale, force_upward);
}

/**
 * Emits a 2D-to-3D ribbon on the terrain surface between two local-UV endpoints.
 * Width is in local UV units (cm / tile_size_cm).
 */
void AppendSurfaceStrip(
    MeshData& mesh,
    const NativeRoadTileInput& tile,
    Vec2f p0,
    Vec2f p1,
    float half_width_uv,
    float z_extra_cm,
    const Vec3f& col,
    float uv_scale) {
    const Vec2f delta = p1 - p0;
    const float len = std::hypot(delta.x, delta.y);
    if (len <= 1e-6f) {
        return;
    }
    const Vec2f side{-delta.y / len, delta.x / len};
    const Vec2f a_uv = p0 + side * half_width_uv;
    const Vec2f b_uv = p0 - side * half_width_uv;
    const Vec2f c_uv = p1 - side * half_width_uv;
    const Vec2f d_uv = p1 + side * half_width_uv;

    AppendRoadQuadUniform(
        mesh,
        TileWorldPoint(tile, a_uv.x, a_uv.y, z_extra_cm),
        TileWorldPoint(tile, b_uv.x, b_uv.y, z_extra_cm),
        TileWorldPoint(tile, c_uv.x, c_uv.y, z_extra_cm),
        TileWorldPoint(tile, d_uv.x, d_uv.y, z_extra_cm),
        col,
        uv_scale,
        true);
}

/**
 * Emits a 3-strip 3D stone curb segment along the asphalt outer boundary from p0 to p1,
 * with outward unit normals n0 and n1 in local UV space.
 *
 * Profile:
 *   - Inner curb face rising from asphalt top (base_z) to curb top (base_z + curb_h)
 *   - Flat stone curb top at (base_z + curb_h)
 *   - Outer sloped verge dropping down to (3 cm above terrain) so the road is grounded
 */
void AppendCurbSegment(
    MeshData& mesh,
    const NativeRoadTileInput& tile,
    Vec2f p0,
    Vec2f p1,
    Vec2f n0,
    Vec2f n1,
    float curb_w_uv,
    const RoadPalette& pal,
    float uv_scale) {
    const float base_z = tile.base_z_offset_cm;
    const float top_z = base_z + kNativeRoadCurbHeightCm;
    const float skirt_z = 3.0f;

    const Vec2f in_top0 = p0 + n0 * (curb_w_uv * 0.16f);
    const Vec2f in_top1 = p1 + n1 * (curb_w_uv * 0.16f);
    const Vec2f out_top0 = p0 + n0 * (curb_w_uv * 0.76f);
    const Vec2f out_top1 = p1 + n1 * (curb_w_uv * 0.76f);
    const Vec2f out_bot0 = p0 + n0 * curb_w_uv;
    const Vec2f out_bot1 = p1 + n1 * curb_w_uv;

    const Vec3f ib0 = TileWorldPoint(tile, p0.x, p0.y, base_z);
    const Vec3f ib1 = TileWorldPoint(tile, p1.x, p1.y, base_z);
    const Vec3f it0 = TileWorldPoint(tile, in_top0.x, in_top0.y, top_z);
    const Vec3f it1 = TileWorldPoint(tile, in_top1.x, in_top1.y, top_z);
    const Vec3f ot0 = TileWorldPoint(tile, out_top0.x, out_top0.y, top_z);
    const Vec3f ot1 = TileWorldPoint(tile, out_top1.x, out_top1.y, top_z);
    const Vec3f ob0 = TileWorldPoint(tile, out_bot0.x, out_bot0.y, skirt_z);
    const Vec3f ob1 = TileWorldPoint(tile, out_bot1.x, out_bot1.y, skirt_z);

    // Inner beveled face (facing inward toward asphalt)
    AppendRoadQuadUniform(mesh, ib0, ib1, it1, it0, pal.curb_inner, uv_scale, true);
    // Flat curb top
    AppendRoadQuadUniform(mesh, it0, it1, ot1, ot0, pal.curb_top, uv_scale, true);
    // Outer grounded skirt
    AppendRoadQuadUniform(mesh, ot0, ot1, ob1, ob0, pal.curb_outer, uv_scale, true);
}

/**
 * Emits a low-profile grounded shoulder skirt (used for tram-only beds and crossing borders).
 */
void AppendShoulderSkirt(
    MeshData& mesh,
    const NativeRoadTileInput& tile,
    Vec2f p0,
    Vec2f p1,
    Vec2f n0,
    Vec2f n1,
    float skirt_w_uv,
    float top_z_cm,
    const Vec3f& col,
    float uv_scale) {
    const float skirt_z = 3.0f;
    const Vec2f o0 = p0 + n0 * skirt_w_uv;
    const Vec2f o1 = p1 + n1 * skirt_w_uv;

    const Vec3f t0 = TileWorldPoint(tile, p0.x, p0.y, top_z_cm);
    const Vec3f t1 = TileWorldPoint(tile, p1.x, p1.y, top_z_cm);
    const Vec3f b0 = TileWorldPoint(tile, o0.x, o0.y, skirt_z);
    const Vec3f b1 = TileWorldPoint(tile, o1.x, o1.y, skirt_z);
    AppendRoadQuadUniform(mesh, t0, t1, b1, b0, col, uv_scale, true);
}

/**
 * Emits a mitered outer curb corner where two perpendicular closed sides meet
 * (e.g., outer corner of an L-turn or back corners of a dead-end stub).
 */
void AppendOuterCurbCornerCap(
    MeshData& mesh,
    const NativeRoadTileInput& tile,
    Vec2f corner_uv,
    Vec2f dir_a,
    Vec2f dir_b,
    float curb_w_uv,
    const RoadPalette& pal,
    float uv_scale) {
    const float base_z = tile.base_z_offset_cm;
    const float top_z = base_z + kNativeRoadCurbHeightCm;
    const float skirt_z = 3.0f;
    const float in_f = 0.16f;
    const float out_f = 0.76f;

    const Vec2f diag = dir_a + dir_b;
    const Vec2f c_it = corner_uv + diag * (curb_w_uv * in_f);
    const Vec2f a_it = corner_uv + dir_a * (curb_w_uv * in_f);
    const Vec2f b_it = corner_uv + dir_b * (curb_w_uv * in_f);

    const Vec2f c_ot = corner_uv + diag * (curb_w_uv * out_f);
    const Vec2f a_ot = corner_uv + dir_a * (curb_w_uv * out_f);
    const Vec2f b_ot = corner_uv + dir_b * (curb_w_uv * out_f);

    const Vec2f c_ob = corner_uv + diag * curb_w_uv;
    const Vec2f a_ob = corner_uv + dir_a * curb_w_uv;
    const Vec2f b_ob = corner_uv + dir_b * curb_w_uv;

    const Vec3f p_ib = TileWorldPoint(tile, corner_uv.x, corner_uv.y, base_z);
    const Vec3f p_cit = TileWorldPoint(tile, c_it.x, c_it.y, top_z);
    const Vec3f p_ait = TileWorldPoint(tile, a_it.x, a_it.y, top_z);
    const Vec3f p_bit = TileWorldPoint(tile, b_it.x, b_it.y, top_z);

    const Vec3f p_cot = TileWorldPoint(tile, c_ot.x, c_ot.y, top_z);
    const Vec3f p_aot = TileWorldPoint(tile, a_ot.x, a_ot.y, top_z);
    const Vec3f p_bot = TileWorldPoint(tile, b_ot.x, b_ot.y, top_z);

    const Vec3f p_cob = TileWorldPoint(tile, c_ob.x, c_ob.y, skirt_z);
    const Vec3f p_aob = TileWorldPoint(tile, a_ob.x, a_ob.y, skirt_z);
    const Vec3f p_bob = TileWorldPoint(tile, b_ob.x, b_ob.y, skirt_z);

    // Inner bevel triangles meeting at corner_uv
    AppendRoadTriangle(mesh, p_ib, p_ait, p_cit, pal.curb_inner, pal.curb_inner, pal.curb_inner, uv_scale, true);
    AppendRoadTriangle(mesh, p_ib, p_cit, p_bit, pal.curb_inner, pal.curb_inner, pal.curb_inner, uv_scale, true);
    // Flat curb top L-cap
    AppendRoadQuadUniform(mesh, p_ait, p_aot, p_cot, p_cit, pal.curb_top, uv_scale, true);
    AppendRoadQuadUniform(mesh, p_bit, p_cit, p_cot, p_bot, pal.curb_top, uv_scale, true);
    // Outer skirt L-cap
    AppendRoadQuadUniform(mesh, p_aot, p_aob, p_cob, p_cot, pal.curb_outer, uv_scale, true);
    AppendRoadQuadUniform(mesh, p_bot, p_cot, p_cob, p_bob, pal.curb_outer, uv_scale, true);
}

/**
 * Emits an inner junction fillet (4-segment quarter-circle arc) connecting two
 * adjacent perpendicular arms, including asphalt spandrel, curved curb, and
 * curved edge marking. Using an even segment count (4) ensures the midpoint
 * of diagonal fillets lies exactly on the u == v terrain diagonal.
 */
void AppendInnerCornerFillet(
    MeshData& mesh,
    const NativeRoadTileInput& tile,
    Vec2f hub_corner_uv,
    Vec2f arm_a_dir,  // unit vector from hub_corner along arm A's outer edge
    Vec2f arm_b_dir,  // unit vector from hub_corner along arm B's outer edge
    float fillet_r_uv,
    float curb_w_uv,
    float edge_in_uv,
    float edge_w_uv,
    bool draw_curb_and_markings,
    const RoadPalette& pal,
    float uv_scale) {
    constexpr int kSegs = 4;
    const Vec2f arc_center = hub_corner_uv + (arm_a_dir + arm_b_dir) * fillet_r_uv;
    // Vector from arc_center to arm_a tangent point is -arm_b_dir * fillet_r_uv.
    // Vector from arc_center to arm_b tangent point is -arm_a_dir * fillet_r_uv.
    const Vec2f radial_start = arm_b_dir * -1.0f;
    const Vec2f radial_end = arm_a_dir * -1.0f;

    std::array<Vec2f, kSegs + 1> arc_pts{};
    std::array<Vec2f, kSegs + 1> out_normals{};
    for (int i = 0; i <= kSegs; ++i) {
        const float angle = (0.5f * kPi) * (static_cast<float>(i) / static_cast<float>(kSegs));
        const float cs = std::cos(angle);
        const float sn = std::sin(angle);
        // Unit radial from arc_center toward the arc (pointing INTO the road).
        const Vec2f inward = radial_start * cs + radial_end * sn;
        arc_pts[static_cast<size_t>(i)] = arc_center + inward * fillet_r_uv;
        // Outward normal points away from the road (toward arc_center).
        out_normals[static_cast<size_t>(i)] = inward * -1.0f;
    }

    const Vec3f hub_pt = TileWorldPoint(tile, hub_corner_uv.x, hub_corner_uv.y, tile.base_z_offset_cm);
    const Vec3f deck_col = draw_curb_and_markings ? pal.asphalt_outer : pal.tram_bed;

    for (int i = 0; i < kSegs; ++i) {
        const Vec2f p0 = arc_pts[static_cast<size_t>(i)];
        const Vec2f p1 = arc_pts[static_cast<size_t>(i + 1)];
        const Vec2f n0 = out_normals[static_cast<size_t>(i)];
        const Vec2f n1 = out_normals[static_cast<size_t>(i + 1)];

        // Asphalt / bed spandrel triangle
        AppendRoadTriangle(
            mesh,
            hub_pt,
            TileWorldPoint(tile, p0.x, p0.y, tile.base_z_offset_cm),
            TileWorldPoint(tile, p1.x, p1.y, tile.base_z_offset_cm),
            deck_col, deck_col, deck_col,
            uv_scale,
            true);

        if (draw_curb_and_markings) {
            AppendCurbSegment(mesh, tile, p0, p1, n0, n1, curb_w_uv, pal, uv_scale);

            // Curved shoulder edge line inset inside the asphalt arc
            const float r_outer = edge_in_uv;
            const float r_inner = edge_in_uv + edge_w_uv;
            const float mark_z = tile.base_z_offset_cm + kNativeRoadEdgeLineZOffsetCm;
            const Vec2f mo0 = p0 - n0 * r_outer;
            const Vec2f mo1 = p1 - n1 * r_outer;
            const Vec2f mi0 = p0 - n0 * r_inner;
            const Vec2f mi1 = p1 - n1 * r_inner;
            AppendRoadQuadUniform(
                mesh,
                TileWorldPoint(tile, mo0.x, mo0.y, mark_z),
                TileWorldPoint(tile, mi0.x, mi0.y, mark_z),
                TileWorldPoint(tile, mi1.x, mi1.y, mark_z),
                TileWorldPoint(tile, mo1.x, mo1.y, mark_z),
                pal.edge_marking,
                uv_scale,
                true);
        } else {
            AppendShoulderSkirt(
                mesh, tile, p0, p1, n0, n1,
                curb_w_uv * 0.65f, tile.base_z_offset_cm, pal.tram_bed_edge, uv_scale);
        }
    }
}

void AppendHubDeck(
    MeshData& mesh,
    const NativeRoadTileInput& tile,
    float r_uv,
    const Vec3f& crown_col,
    const Vec3f& outer_col,
    float uv_scale) {
    const float z = tile.base_z_offset_cm;
    const float lo = 0.5f - r_uv;
    const float hi = 0.5f + r_uv;

    const Vec3f center = TileWorldPoint(tile, 0.5f, 0.5f, z);
    const std::array<Vec3f, 8> ring = {
        TileWorldPoint(tile, lo, lo, z),      // 0: NW-NE corner (on u==v)
        TileWorldPoint(tile, 0.5f, lo, z),    // 1: NW mid
        TileWorldPoint(tile, hi, lo, z),      // 2: NW-SW corner
        TileWorldPoint(tile, hi, 0.5f, z),    // 3: SW mid
        TileWorldPoint(tile, hi, hi, z),      // 4: SE-SW corner (on u==v)
        TileWorldPoint(tile, 0.5f, hi, z),    // 5: SE mid
        TileWorldPoint(tile, lo, hi, z),      // 6: SE-NE corner
        TileWorldPoint(tile, lo, 0.5f, z),    // 7: NE mid
    };
    const std::array<Vec3f, 8> ring_cols = {
        outer_col, crown_col, outer_col, crown_col,
        outer_col, crown_col, outer_col, crown_col,
    };

    for (size_t i = 0; i < 8; ++i) {
        const size_t next = (i + 1u) & 7u;
        AppendRoadTriangle(
            mesh, center, ring[i], ring[next],
            crown_col, ring_cols[i], ring_cols[next],
            uv_scale, true);
    }
}

void AppendArmDeck(
    MeshData& mesh,
    const NativeRoadTileInput& tile,
    uint8_t bit_index,
    float r_uv,
    const Vec3f& crown_col,
    const Vec3f& outer_col,
    float uv_scale) {
    const float z = tile.base_z_offset_cm;
    const float lo = 0.5f - r_uv;
    const float hi = 0.5f + r_uv;

    // Two transverse halves (left + right of centerline) so center crown shading
    // is continuous across adjacent tiles.
    auto emit_strip = [&](Vec2f a0, Vec2f a1, Vec2f b1, Vec2f b0, const Vec3f& ca, const Vec3f& cb) {
        AppendRoadQuad(
            mesh,
            TileWorldPoint(tile, a0.x, a0.y, z),
            TileWorldPoint(tile, a1.x, a1.y, z),
            TileWorldPoint(tile, b1.x, b1.y, z),
            TileWorldPoint(tile, b0.x, b0.y, z),
            ca, ca, cb, cb,
            uv_scale, true);
    };

    switch (bit_index & 3u) {
        case 0u:  // NW: v in [0, lo], u in [lo, hi]
            emit_strip({lo, 0.0f}, {lo, lo}, {0.5f, lo}, {0.5f, 0.0f}, outer_col, crown_col);
            emit_strip({0.5f, 0.0f}, {0.5f, lo}, {hi, lo}, {hi, 0.0f}, crown_col, outer_col);
            break;
        case 1u:  // SW: u in [hi, 1], v in [lo, hi]
            emit_strip({hi, lo}, {1.0f, lo}, {1.0f, 0.5f}, {hi, 0.5f}, outer_col, crown_col);
            emit_strip({hi, 0.5f}, {1.0f, 0.5f}, {1.0f, hi}, {hi, hi}, crown_col, outer_col);
            break;
        case 2u:  // SE: v in [hi, 1], u in [lo, hi]
            emit_strip({lo, hi}, {lo, 1.0f}, {0.5f, 1.0f}, {0.5f, hi}, outer_col, crown_col);
            emit_strip({0.5f, hi}, {0.5f, 1.0f}, {hi, 1.0f}, {hi, hi}, crown_col, outer_col);
            break;
        default:  // NE: u in [0, lo], v in [lo, hi]
            emit_strip({0.0f, lo}, {lo, lo}, {lo, 0.5f}, {0.0f, 0.5f}, outer_col, crown_col);
            emit_strip({0.0f, 0.5f}, {lo, 0.5f}, {lo, hi}, {0.0f, hi}, crown_col, outer_col);
            break;
    }
}

void AppendTramRails(
    MeshData& tram_mesh,
    const NativeRoadTileInput& tile,
    uint8_t tram_bits,
    const RoadPalette& pal,
    float uv_scale) {
    const float inv_tile = 1.0f / tile.tile_size_cm;
    const float gauge_uv = kNativeTramRailGaugeHalfCm * inv_tile;
    const float rail_hw_uv = (kNativeTramRailWidthCm * 0.5f) * inv_tile;
    const float rail_z = tile.base_z_offset_cm + kNativeTramRailZOffsetCm;

    for (uint8_t bit = 0u; bit < 4u; ++bit) {
        if ((tram_bits & (1u << bit)) == 0u) {
            continue;
        }
        const NativeRoadEdgePoint edge = ResolveNativeRoadBitEdge(
            bit, tile.z_north, tile.z_east, tile.z_south, tile.z_west);
        const Vec2f dir = edge.dir_xy;
        const Vec2f across{-dir.y, dir.x};
        const Vec2f center{0.5f, 0.5f};

        for (float side : {-1.0f, 1.0f}) {
            const Vec2f offset = across * (side * gauge_uv);
            const Vec2f p0 = center + offset;
            const Vec2f p2 = edge.local_uv + offset;
            const Vec2f p1 = (p0 + p2) * 0.5f;
            AppendSurfaceStrip(tram_mesh, tile, p0, p1, rail_hw_uv, rail_z, pal.tram_rail, uv_scale);
            AppendSurfaceStrip(tram_mesh, tile, p1, p2, rail_hw_uv, rail_z, pal.tram_rail, uv_scale);
        }
    }
}

void AppendLevelCrossingSurface(
    MeshData& mesh,
    const NativeRoadTileInput& tile,
    uint8_t road_bits,
    bool has_paved_road,
    const RoadPalette& pal,
    float uv_scale) {
    const float inv_tile = 1.0f / tile.tile_size_cm;
    const float r_uv = (has_paved_road ? kNativeRoadHalfWidthCm : kNativeTramBedHalfWidthCm) * inv_tile;
    const float curb_w_uv = kNativeRoadCurbWidthCm * inv_tile;
    const float edge_in_uv = kNativeRoadEdgeInsetCm * inv_tile;
    const float edge_w_uv = kNativeRoadEdgeLineWidthCm * inv_tile;

    // Determine road axis: ROAD_X runs along u (NE-SW), ROAD_Y runs along v (NW-SE).
    const bool along_x = IsNativeRoadStraightX(road_bits) ||
                         (!IsNativeRoadStraightY(road_bits) && ((tile.rail_track_bits & 0x02u) != 0u));

    // Along-road distances from tile center (0.5):
    //   [0.000 .. 0.3625] -> flat approach at base_z (220 cm from center)
    //   [0.3625 .. 0.40625] -> gentle ramp from base_z up to crossing deck (+9.5 cm)
    //   [0.40625 .. 0.59375] -> level crossing deck (+52.5 cm: above +51 sleepers, below +63 rails)
    const float deck_half_uv = 150.0f * inv_tile;
    const float ramp_outer_uv = 220.0f * inv_tile;
    const float curb_stop_uv = 180.0f * inv_tile;
    const float stop_bar_center_uv = 265.0f * inv_tile;
    const float stop_bar_hw_uv = 11.0f * inv_tile;

    const float base_z = tile.base_z_offset_cm;
    const float deck_z = base_z + kNativeCrossingDeckExtraZCm;
    const float mark_z = base_z + kNativeRoadEdgeLineZOffsetCm;

    auto make_uv = [along_x](float along, float across) noexcept -> Vec2f {
        return along_x ? Vec2f{along, across} : Vec2f{across, along};
    };

    const Vec3f deck_outer = has_paved_road ? pal.asphalt_outer : pal.tram_bed;
    const Vec3f deck_crown = has_paved_road ? pal.asphalt_crown : pal.tram_bed;

    // Emit the two approaches and ramps (lo = 0..0.5, hi = 0.5..1.0)
    for (int end = 0; end < 2; ++end) {
        const float edge_s = (end == 0) ? 0.0f : 1.0f;
        const float ramp_s = (end == 0) ? (0.5f - ramp_outer_uv) : (0.5f + ramp_outer_uv);
        const float deck_s = (end == 0) ? (0.5f - deck_half_uv) : (0.5f + deck_half_uv);
        const float curb_s = (end == 0) ? (0.5f - curb_stop_uv) : (0.5f + curb_stop_uv);

        const float s_lo = std::min(edge_s, ramp_s);
        const float s_hi = std::max(edge_s, ramp_s);

        // Approach carriageway (two halves across centerline)
        auto emit_band = [&](float a0, float a1, float z0, float z1, const Vec3f& c_out, const Vec3f& c_mid) {
            const float lo_t = 0.5f - r_uv;
            const float hi_t = 0.5f + r_uv;
            const Vec2f p00 = make_uv(a0, lo_t);
            const Vec2f p01 = make_uv(a1, lo_t);
            const Vec2f p10 = make_uv(a0, 0.5f);
            const Vec2f p11 = make_uv(a1, 0.5f);
            const Vec2f p20 = make_uv(a0, hi_t);
            const Vec2f p21 = make_uv(a1, hi_t);

            AppendRoadQuad(
                mesh,
                TileWorldPoint(tile, p00.x, p00.y, z0),
                TileWorldPoint(tile, p01.x, p01.y, z1),
                TileWorldPoint(tile, p11.x, p11.y, z1),
                TileWorldPoint(tile, p10.x, p10.y, z0),
                c_out, c_out, c_mid, c_mid, uv_scale, true);
            AppendRoadQuad(
                mesh,
                TileWorldPoint(tile, p10.x, p10.y, z0),
                TileWorldPoint(tile, p11.x, p11.y, z1),
                TileWorldPoint(tile, p21.x, p21.y, z1),
                TileWorldPoint(tile, p20.x, p20.y, z0),
                c_mid, c_mid, c_out, c_out, uv_scale, true);
        };

        emit_band(s_lo, s_hi, base_z, base_z, deck_outer, deck_crown);
        emit_band(ramp_s, deck_s, base_z, deck_z, pal.crossing_deck, pal.crossing_deck);

        // Curbs, edge lines, and stop bar on the approaches (stopped clear of rail corridor)
        const float c_lo = std::min(edge_s, curb_s);
        const float c_hi = std::max(edge_s, curb_s);
        for (float side : {-1.0f, 1.0f}) {
            const float t_edge = 0.5f + side * r_uv;
            const Vec2f p0 = make_uv(c_lo, t_edge);
            const Vec2f p1 = make_uv(c_hi, t_edge);
            const Vec2f n = along_x ? Vec2f{0.0f, side} : Vec2f{side, 0.0f};
            if (has_paved_road) {
                AppendCurbSegment(mesh, tile, p0, p1, n, n, curb_w_uv, pal, uv_scale);
                const float t_mark = t_edge - side * (edge_in_uv + edge_w_uv * 0.5f);
                AppendSurfaceStrip(
                    mesh, tile,
                    make_uv(c_lo, t_mark), make_uv(c_hi, t_mark),
                    edge_w_uv * 0.5f, mark_z, pal.edge_marking, uv_scale);
            } else {
                AppendShoulderSkirt(mesh, tile, p0, p1, n, n, curb_w_uv * 0.65f, base_z, pal.tram_bed_edge, uv_scale);
            }
        }

        if (has_paved_road) {
            const float bar_s = (end == 0) ? (0.5f - stop_bar_center_uv) : (0.5f + stop_bar_center_uv);
            const float bar_inset = edge_in_uv + edge_w_uv + 12.0f * inv_tile;
            AppendSurfaceStrip(
                mesh, tile,
                make_uv(bar_s, 0.5f - r_uv + bar_inset),
                make_uv(bar_s, 0.5f + r_uv - bar_inset),
                stop_bar_hw_uv,
                base_z + kNativeRoadCenterDashZOffsetCm,
                pal.stop_bar,
                uv_scale);
        }
    }

    // Central crossing pad over the rail corridor, triangulated through (0.5, 0.5)
    // so it conforms cleanly to the u==v diagonal on any slope.
    const float d_lo = 0.5f - deck_half_uv;
    const float d_hi = 0.5f + deck_half_uv;
    const float t_lo = 0.5f - r_uv;
    const float t_hi = 0.5f + r_uv;

    const Vec3f c_pt = TileWorldPoint(tile, 0.5f, 0.5f, deck_z);
    const std::array<Vec2f, 4> pad_uvs = {
        make_uv(d_lo, t_lo),
        make_uv(d_hi, t_lo),
        make_uv(d_hi, t_hi),
        make_uv(d_lo, t_hi),
    };
    for (size_t i = 0; i < 4; ++i) {
        const Vec2f p0 = pad_uvs[i];
        const Vec2f p1 = pad_uvs[(i + 1u) & 3u];
        AppendRoadTriangle(
            mesh,
            c_pt,
            TileWorldPoint(tile, p0.x, p0.y, deck_z),
            TileWorldPoint(tile, p1.x, p1.y, deck_z),
            pal.crossing_deck, pal.crossing_deck, pal.crossing_deck,
            uv_scale, true);
    }

    // Subtle dark timber/concrete edge strips along the outer sides of the crossing pad
    for (float side : {-1.0f, 1.0f}) {
        const float t_edge = 0.5f + side * r_uv;
        const Vec2f n = along_x ? Vec2f{0.0f, side} : Vec2f{side, 0.0f};
        AppendShoulderSkirt(
            mesh, tile,
            make_uv(d_lo, t_edge), make_uv(d_hi, t_edge),
            n, n, 18.0f * inv_tile, deck_z, pal.crossing_border, uv_scale);
    }
}

}  // namespace native_road_detail

void AppendNativeRoadTileSurface(
    const NativeRoadTileInput& tile,
    MeshData& out_road_mesh,
    MeshData* out_tram_rail_mesh) {
    using namespace native_road_detail;
    const uint8_t road_bits = static_cast<uint8_t>(tile.road_bits & kNativeRoadBitsAll);
    const uint8_t tram_bits = (tile.feature_flags & kNativeRoadFeatureTram) != 0u
        ? static_cast<uint8_t>(tile.tram_bits & kNativeRoadBitsAll)
        : 0u;
    const uint8_t effective_bits = static_cast<uint8_t>(road_bits | tram_bits);

    if (effective_bits == 0u || tile.tile_size_cm <= 0.0f) {
        return;
    }

    const float inv_tile = 1.0f / tile.tile_size_cm;
    const float uv_scale = inv_tile;
    const RoadPalette pal = SelectRoadPalette(tile);
    const bool has_paved_road = HasNativePavedRoadSurface(tile);
    const bool is_crossing = IsNativeRoadLevelCrossing(tile);

    if (is_crossing) {
        AppendLevelCrossingSurface(out_road_mesh, tile, effective_bits, has_paved_road, pal, uv_scale);
        if (tram_bits != 0u && out_tram_rail_mesh != nullptr) {
            AppendTramRails(*out_tram_rail_mesh, tile, tram_bits, pal, uv_scale);
        }
        return;
    }

    const bool has_nw = (effective_bits & kNativeRoadBitNW) != 0u;
    const bool has_sw = (effective_bits & kNativeRoadBitSW) != 0u;
    const bool has_se = (effective_bits & kNativeRoadBitSE) != 0u;
    const bool has_ne = (effective_bits & kNativeRoadBitNE) != 0u;

    const float r_uv = (has_paved_road ? kNativeRoadHalfWidthCm : kNativeTramBedHalfWidthCm) * inv_tile;
    const float f_uv = (has_paved_road ? kNativeRoadFilletRadiusCm : 56.0f) * inv_tile;
    const float curb_w_uv = kNativeRoadCurbWidthCm * inv_tile;
    const float edge_in_uv = kNativeRoadEdgeInsetCm * inv_tile;
    const float edge_w_uv = kNativeRoadEdgeLineWidthCm * inv_tile;
    const float mark_z = tile.base_z_offset_cm + kNativeRoadEdgeLineZOffsetCm;

    const float lo = 0.5f - r_uv;
    const float hi = 0.5f + r_uv;

    const Vec3f crown_col = has_paved_road ? pal.asphalt_crown : pal.tram_bed;
    const Vec3f outer_col = has_paved_road ? pal.asphalt_outer : pal.tram_bed;

    // 1. Central hub deck (non-overlapping with all 4 arms, aligned to u==v diagonal)
    AppendHubDeck(out_road_mesh, tile, r_uv, crown_col, outer_col, uv_scale);

    // 2. Active road arms
    for (uint8_t bit = 0u; bit < 4u; ++bit) {
        if ((effective_bits & (1u << bit)) != 0u) {
            AppendArmDeck(out_road_mesh, tile, bit, r_uv, crown_col, outer_col, uv_scale);
        }
    }

    // 3. Inner corner fillets where two adjacent perpendicular arms both exist
    if (has_nw && has_ne) {
        AppendInnerCornerFillet(
            out_road_mesh, tile, {lo, lo}, {0.0f, -1.0f}, {-1.0f, 0.0f},
            f_uv, curb_w_uv, edge_in_uv, edge_w_uv, has_paved_road, pal, uv_scale);
    }
    if (has_nw && has_sw) {
        AppendInnerCornerFillet(
            out_road_mesh, tile, {hi, lo}, {0.0f, -1.0f}, {1.0f, 0.0f},
            f_uv, curb_w_uv, edge_in_uv, edge_w_uv, has_paved_road, pal, uv_scale);
    }
    if (has_se && has_sw) {
        AppendInnerCornerFillet(
            out_road_mesh, tile, {hi, hi}, {0.0f, 1.0f}, {1.0f, 0.0f},
            f_uv, curb_w_uv, edge_in_uv, edge_w_uv, has_paved_road, pal, uv_scale);
    }
    if (has_se && has_ne) {
        AppendInnerCornerFillet(
            out_road_mesh, tile, {lo, hi}, {0.0f, 1.0f}, {-1.0f, 0.0f},
            f_uv, curb_w_uv, edge_in_uv, edge_w_uv, has_paved_road, pal, uv_scale);
    }

    // 4. Outer boundary curbs (or tram-bed skirts) & shoulder edge markings
    auto emit_boundary_edge = [&](Vec2f p0, Vec2f p1, Vec2f out_n, bool draw_edge_mark) {
        if (has_paved_road) {
            AppendCurbSegment(out_road_mesh, tile, p0, p1, out_n, out_n, curb_w_uv, pal, uv_scale);
            if (draw_edge_mark) {
                const float inset_mid = edge_in_uv + edge_w_uv * 0.5f;
                const Vec2f m0 = p0 - out_n * inset_mid;
                const Vec2f m1 = p1 - out_n * inset_mid;
                AppendSurfaceStrip(out_road_mesh, tile, m0, m1, edge_w_uv * 0.5f, mark_z, pal.edge_marking, uv_scale);
            }
        } else {
            AppendShoulderSkirt(
                out_road_mesh, tile, p0, p1, out_n, out_n,
                curb_w_uv * 0.65f, tile.base_z_offset_cm, pal.tram_bed_edge, uv_scale);
        }
    };

    // Arm side boundaries
    if (has_nw) {
        const float left_end = has_ne ? (lo - f_uv) : lo;
        const float right_end = has_sw ? (lo - f_uv) : lo;
        emit_boundary_edge({lo, 0.0f}, {lo, left_end}, {-1.0f, 0.0f}, true);
        emit_boundary_edge({hi, 0.0f}, {hi, right_end}, {1.0f, 0.0f}, true);
    } else {
        // Closed NW face of hub
        emit_boundary_edge({lo, lo}, {hi, lo}, {0.0f, -1.0f}, true);
    }

    if (has_sw) {
        const float top_start = has_nw ? (hi + f_uv) : hi;
        const float bot_start = has_se ? (hi + f_uv) : hi;
        emit_boundary_edge({top_start, lo}, {1.0f, lo}, {0.0f, -1.0f}, true);
        emit_boundary_edge({bot_start, hi}, {1.0f, hi}, {0.0f, 1.0f}, true);
    } else {
        // Closed SW face of hub
        emit_boundary_edge({hi, lo}, {hi, hi}, {1.0f, 0.0f}, true);
    }

    if (has_se) {
        const float left_start = has_ne ? (hi + f_uv) : hi;
        const float right_start = has_sw ? (hi + f_uv) : hi;
        emit_boundary_edge({lo, left_start}, {lo, 1.0f}, {-1.0f, 0.0f}, true);
        emit_boundary_edge({hi, right_start}, {hi, 1.0f}, {1.0f, 0.0f}, true);
    } else {
        // Closed SE face of hub
        emit_boundary_edge({lo, hi}, {hi, hi}, {0.0f, 1.0f}, true);
    }

    if (has_ne) {
        const float top_end = has_nw ? (lo - f_uv) : lo;
        const float bot_end = has_se ? (lo - f_uv) : lo;
        emit_boundary_edge({0.0f, lo}, {top_end, lo}, {0.0f, -1.0f}, true);
        emit_boundary_edge({0.0f, hi}, {bot_end, hi}, {0.0f, 1.0f}, true);
    } else {
        // Closed NE face of hub
        emit_boundary_edge({lo, lo}, {lo, hi}, {-1.0f, 0.0f}, true);
    }

    // Outer mitered curb corner caps where two perpendicular closed hub faces meet
    if (has_paved_road) {
        if (!has_nw && !has_ne) {
            AppendOuterCurbCornerCap(out_road_mesh, tile, {lo, lo}, {0.0f, -1.0f}, {-1.0f, 0.0f}, curb_w_uv, pal, uv_scale);
        }
        if (!has_nw && !has_sw) {
            AppendOuterCurbCornerCap(out_road_mesh, tile, {hi, lo}, {0.0f, -1.0f}, {1.0f, 0.0f}, curb_w_uv, pal, uv_scale);
        }
        if (!has_se && !has_sw) {
            AppendOuterCurbCornerCap(out_road_mesh, tile, {hi, hi}, {0.0f, 1.0f}, {1.0f, 0.0f}, curb_w_uv, pal, uv_scale);
        }
        if (!has_se && !has_ne) {
            AppendOuterCurbCornerCap(out_road_mesh, tile, {lo, hi}, {0.0f, 1.0f}, {-1.0f, 0.0f}, curb_w_uv, pal, uv_scale);
        }
    }

    // 5. Restrained dashed centerline on uninterrupted straight paved roads without trams
    if (has_paved_road && tram_bits == 0u &&
        (IsNativeRoadStraightY(effective_bits) || IsNativeRoadStraightX(effective_bits))) {
        const bool along_y = IsNativeRoadStraightY(effective_bits);
        const float dash_hw_uv = (kNativeRoadCenterDashWidthCm * 0.5f) * inv_tile;
        const float dash_z = tile.base_z_offset_cm + kNativeRoadCenterDashZOffsetCm;

        // 4 symmetric dashes; none straddle 0.5 so every dash stays on one terrain plane.
        constexpr std::array<std::pair<float, float>, 4> kDashes = {{
            {0.06f, 0.19f},
            {0.31f, 0.44f},
            {0.56f, 0.69f},
            {0.81f, 0.94f},
        }};
        for (const auto& [t0, t1] : kDashes) {
            const Vec2f p0 = along_y ? Vec2f{0.5f, t0} : Vec2f{t0, 0.5f};
            const Vec2f p1 = along_y ? Vec2f{0.5f, t1} : Vec2f{t1, 0.5f};
            AppendSurfaceStrip(out_road_mesh, tile, p0, p1, dash_hw_uv, dash_z, pal.center_marking, uv_scale);
        }
    }

    // 6. Tram rails
    if (tram_bits != 0u && out_tram_rail_mesh != nullptr) {
        AppendTramRails(*out_tram_rail_mesh, tile, tram_bits, pal, uv_scale);
    }
}

}  // namespace ttd3d::presentation
