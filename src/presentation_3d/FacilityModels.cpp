#include "presentation_3d/FacilityModels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace ttd3d::presentation {

namespace {

constexpr uint8_t kOpenTtdAirportSmall = 0u;
constexpr uint8_t kOpenTtdAirportLarge = 1u;
constexpr uint8_t kOpenTtdAirportHeliport = 2u;
constexpr uint8_t kOpenTtdAirportMetropolitan = 3u;
constexpr uint8_t kOpenTtdAirportInternational = 4u;
constexpr uint8_t kOpenTtdAirportCommuter = 5u;
constexpr uint8_t kOpenTtdAirportHelidepot = 6u;
constexpr uint8_t kOpenTtdAirportIntercontinental = 7u;
constexpr uint8_t kOpenTtdAirportHelistation = 8u;
constexpr uint8_t kOpenTtdAirportOilrig = 9u;

constexpr uint8_t kSlopeSw = 0x03u; // SLOPE_S | SLOPE_W (dock dir NE = 0)
constexpr uint8_t kSlopeSe = 0x06u; // SLOPE_S | SLOPE_E (dock dir NW = 3)
constexpr uint8_t kSlopeNw = 0x09u; // SLOPE_N | SLOPE_W (dock dir SE = 1)
constexpr uint8_t kSlopeNe = 0x0Cu; // SLOPE_N | SLOPE_E (dock dir SW = 2)

[[nodiscard]] constexpr float Dot(const Vec3f& a, const Vec3f& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] Vec3f ClampColor(const Vec3f& c) noexcept {
    return {
        std::clamp(c.x, 0.0f, 1.0f),
        std::clamp(c.y, 0.0f, 1.0f),
        std::clamp(c.z, 0.0f, 1.0f),
    };
}

[[nodiscard]] Vec3f ShadeColor(const Vec3f& c, float factor) noexcept {
    return ClampColor(c * factor);
}

/// Appends a triangle front-facing in UE5 left-handed Z-up with outward normal
/// `desired_n` (front-facing iff Dot(Cross(c - a, b - a), N) >= 0).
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

    const Vec3f clamped_col = ClampColor(color);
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

    mesh.colors.push_back(clamped_col);
    mesh.colors.push_back(clamped_col);
    mesh.colors.push_back(clamped_col);

    mesh.indices.push_back(base + 0u);
    mesh.indices.push_back(base + 1u);
    mesh.indices.push_back(base + 2u);
}

void AppendQuadUE5(
    MeshData& mesh,
    const Vec3f& a,
    const Vec3f& b,
    const Vec3f& c,
    const Vec3f& d,
    const Vec3f& desired_n,
    const Vec2f& uva,
    const Vec2f& uvb,
    const Vec2f& uvc,
    const Vec2f& uvd,
    const Vec3f& color) {
    AppendTriUE5(mesh, a, b, c, desired_n, uva, uvb, uvc, color);
    AppendTriUE5(mesh, a, c, d, desired_n, uva, uvc, uvd, color);
}

void AppendBox(
    MeshData& mesh,
    const Vec3f& center,
    const Vec3f& size,
    const Vec3f& color) {
    const float hx = size.x * 0.5f;
    const float hy = size.y * 0.5f;
    const float hz = size.z * 0.5f;

    const Vec3f p000{center.x - hx, center.y - hy, center.z - hz};
    const Vec3f p100{center.x + hx, center.y - hy, center.z - hz};
    const Vec3f p110{center.x + hx, center.y + hy, center.z - hz};
    const Vec3f p010{center.x - hx, center.y + hy, center.z - hz};
    const Vec3f p001{center.x - hx, center.y - hy, center.z + hz};
    const Vec3f p101{center.x + hx, center.y - hy, center.z + hz};
    const Vec3f p111{center.x + hx, center.y + hy, center.z + hz};
    const Vec3f p011{center.x - hx, center.y + hy, center.z + hz};

    const float ux = size.x / 200.0f;
    const float uy = size.y / 200.0f;
    const float uz = size.z / 200.0f;

    const Vec3f col_top = ShadeColor(color, 1.03f);
    const Vec3f col_bot = ShadeColor(color, 0.86f);
    const Vec3f col_x = ShadeColor(color, 0.96f);

    AppendQuadUE5(mesh, p001, p011, p111, p101, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {0.0f, uy}, {ux, uy}, {ux, 0.0f}, col_top);
    AppendQuadUE5(mesh, p000, p100, p110, p010, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {ux, 0.0f}, {ux, uy}, {0.0f, uy}, col_bot);
    AppendQuadUE5(mesh, p100, p101, p111, p110, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, uz}, {uy, uz}, {uy, 0.0f}, col_x);
    AppendQuadUE5(mesh, p000, p010, p011, p001, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {uy, 0.0f}, {uy, uz}, {0.0f, uz}, col_x);
    AppendQuadUE5(mesh, p010, p110, p111, p011, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {ux, 0.0f}, {ux, uz}, {0.0f, uz}, color);
    AppendQuadUE5(mesh, p000, p001, p101, p100, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, uz}, {ux, uz}, {ux, 0.0f}, color);
}

void AppendBoxMinMax(
    MeshData& mesh,
    const Vec3f& min_p,
    const Vec3f& max_p,
    const Vec3f& color) {
    AppendBox(
        mesh,
        {(min_p.x + max_p.x) * 0.5f, (min_p.y + max_p.y) * 0.5f, (min_p.z + max_p.z) * 0.5f},
        {max_p.x - min_p.x, max_p.y - min_p.y, max_p.z - min_p.z},
        color);
}

void AppendCylinderZ(
    MeshData& mesh,
    const Vec3f& base_center,
    float radius_bottom,
    float radius_top,
    float height,
    int32_t segments,
    const Vec3f& color) {
    const float z0 = base_center.z;
    const float z1 = base_center.z + height;
    const Vec3f top_center{base_center.x, base_center.y, z1};
    const Vec3f bot_center{base_center.x, base_center.y, z0};
    const Vec3f col_top = ShadeColor(color, 1.04f);
    const Vec3f col_bot = ShadeColor(color, 0.86f);

    for (int32_t i = 0; i < segments; ++i) {
        const float a0 = (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(segments);
        const float a1 = (2.0f * kPi * static_cast<float>(i + 1)) / static_cast<float>(segments);
        const float c0 = std::cos(a0);
        const float s0 = std::sin(a0);
        const float c1 = std::cos(a1);
        const float s1 = std::sin(a1);
        const float cm = std::cos((a0 + a1) * 0.5f);
        const float sm = std::sin((a0 + a1) * 0.5f);

        const Vec3f b0{base_center.x + radius_bottom * c0, base_center.y + radius_bottom * s0, z0};
        const Vec3f b1{base_center.x + radius_bottom * c1, base_center.y + radius_bottom * s1, z0};
        const Vec3f t0{base_center.x + radius_top * c0, base_center.y + radius_top * s0, z1};
        const Vec3f t1{base_center.x + radius_top * c1, base_center.y + radius_top * s1, z1};

        const float dr = radius_bottom - radius_top;
        const Vec3f side_n = Vec3f{cm * height, sm * height, dr}.Normalized();
        AppendQuadUE5(
            mesh, b0, b1, t1, t0, side_n,
            {static_cast<float>(i), 0.0f},
            {static_cast<float>(i + 1), 0.0f},
            {static_cast<float>(i + 1), 1.0f},
            {static_cast<float>(i), 1.0f},
            color);

        if (radius_top > 1e-3f) {
            AppendTriUE5(mesh, top_center, t0, t1, {0.0f, 0.0f, 1.0f}, {0.5f, 0.5f}, {c0, s0}, {c1, s1}, col_top);
        }
        if (radius_bottom > 1e-3f) {
            AppendTriUE5(mesh, bot_center, b1, b0, {0.0f, 0.0f, -1.0f}, {0.5f, 0.5f}, {c1, s1}, {c0, s0}, col_bot);
        }
    }
}

void AppendGableRoof(
    MeshData& mesh,
    const Vec3f& base_center,
    float length_x,
    float width_y,
    float ridge_height,
    bool ridge_along_x,
    const Vec3f& roof_color,
    const Vec3f& gable_color) {
    const float hx = length_x * 0.5f;
    const float hy = width_y * 0.5f;
    const float z0 = base_center.z;
    const float z1 = base_center.z + ridge_height;

    const Vec3f p00{base_center.x - hx, base_center.y - hy, z0};
    const Vec3f p10{base_center.x + hx, base_center.y - hy, z0};
    const Vec3f p11{base_center.x + hx, base_center.y + hy, z0};
    const Vec3f p01{base_center.x - hx, base_center.y + hy, z0};

    if (ridge_along_x) {
        const Vec3f r0{base_center.x - hx, base_center.y, z1};
        const Vec3f r1{base_center.x + hx, base_center.y, z1};
        const Vec3f n_neg_y = Vec3f{0.0f, -ridge_height, hy}.Normalized();
        const Vec3f n_pos_y = Vec3f{0.0f, ridge_height, hy}.Normalized();

        AppendQuadUE5(mesh, p00, p10, r1, r0, n_neg_y, {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}, roof_color);
        AppendQuadUE5(mesh, p11, p01, r0, r1, n_pos_y, {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}, ShadeColor(roof_color, 0.94f));
        AppendTriUE5(mesh, p00, r0, p01, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {0.5f, 1.0f}, {1.0f, 0.0f}, gable_color);
        AppendTriUE5(mesh, p10, p11, r1, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f}, {0.5f, 1.0f}, gable_color);
    } else {
        const Vec3f r0{base_center.x, base_center.y - hy, z1};
        const Vec3f r1{base_center.x, base_center.y + hy, z1};
        const Vec3f n_neg_x = Vec3f{-ridge_height, 0.0f, hx}.Normalized();
        const Vec3f n_pos_x = Vec3f{ridge_height, 0.0f, hx}.Normalized();

        AppendQuadUE5(mesh, p01, p00, r0, r1, n_neg_x, {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}, roof_color);
        AppendQuadUE5(mesh, p10, p11, r1, r0, n_pos_x, {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}, ShadeColor(roof_color, 0.94f));
        AppendTriUE5(mesh, p00, p10, r0, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f}, {0.5f, 1.0f}, gable_color);
        AppendTriUE5(mesh, p11, p01, r1, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f}, {0.5f, 1.0f}, gable_color);
    }
}

void AppendRunwayStrip(
    MeshData& mesh,
    float center_x,
    float center_y,
    float base_z,
    float length_x,
    float width_y) {
    const Vec3f asphalt{0.18f, 0.20f, 0.22f};
    const Vec3f shoulder{0.34f, 0.36f, 0.35f};
    const Vec3f marking{0.94f, 0.92f, 0.84f};

    AppendBoxMinMax(
        mesh,
        {center_x - length_x * 0.5f, center_y - width_y * 0.5f - 70.0f, base_z},
        {center_x + length_x * 0.5f, center_y + width_y * 0.5f + 70.0f, base_z + 10.0f},
        shoulder);
    AppendBoxMinMax(
        mesh,
        {center_x - length_x * 0.5f, center_y - width_y * 0.5f, base_z + 10.0f},
        {center_x + length_x * 0.5f, center_y + width_y * 0.5f, base_z + 24.0f},
        asphalt);

    // Edge lines along runway length
    const float edge_y = width_y * 0.45f;
    AppendBoxMinMax(
        mesh,
        {center_x - length_x * 0.49f, center_y - edge_y - 14.0f, base_z + 24.0f},
        {center_x + length_x * 0.49f, center_y - edge_y + 14.0f, base_z + 29.0f},
        marking);
    AppendBoxMinMax(
        mesh,
        {center_x - length_x * 0.49f, center_y + edge_y - 14.0f, base_z + 24.0f},
        {center_x + length_x * 0.49f, center_y + edge_y + 14.0f, base_z + 29.0f},
        marking);

    // Threshold piano keys at both ends
    for (float end_sign : {-1.0f, 1.0f}) {
        const float tx = center_x + end_sign * (length_x * 0.5f - 280.0f);
        for (int32_t bar = -2; bar <= 2; ++bar) {
            const float by = center_y + static_cast<float>(bar) * (width_y * 0.16f);
            AppendBoxMinMax(
                mesh,
                {tx - 150.0f, by - 26.0f, base_z + 24.0f},
                {tx + 150.0f, by + 26.0f, base_z + 30.0f},
                marking);
        }
    }

    // Centerline dashes
    const float inner_span = std::max(0.0f, length_x - 1100.0f);
    const int32_t dash_count = std::max(3, static_cast<int32_t>(inner_span / 520.0f));
    for (int32_t i = 0; i < dash_count; ++i) {
        const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(dash_count);
        const float dx = (center_x - inner_span * 0.5f) + t * inner_span;
        AppendBoxMinMax(
            mesh,
            {dx - 130.0f, center_y - 20.0f, base_z + 24.0f},
            {dx + 130.0f, center_y + 20.0f, base_z + 30.0f},
            marking);
    }
}

void AppendHelipadMarking(
    MeshData& mesh,
    float cx,
    float cy,
    float surface_z,
    float pad_radius) {
    const Vec3f pad_concrete{0.34f, 0.36f, 0.38f};
    const Vec3f ring_yellow{0.94f, 0.78f, 0.16f};
    const Vec3f h_white{0.95f, 0.94f, 0.88f};
    const Vec3f beacon_amber{0.96f, 0.54f, 0.10f};

    // Raised pad slab
    AppendCylinderZ(mesh, {cx, cy, surface_z}, pad_radius, pad_radius, 12.0f, 16, pad_concrete);
    // Yellow ring built from 8 crisp perimeter bars around the circle
    const float ring_r = pad_radius * 0.78f;
    for (int32_t i = 0; i < 8; ++i) {
        const float a = static_cast<float>(i) * (kPi * 0.25f);
        const float px = cx + std::cos(a) * ring_r;
        const float py = cy + std::sin(a) * ring_r;
        const float sx = (i % 2 == 0) ? 46.0f : 110.0f;
        const float sy = (i % 2 == 0) ? 110.0f : 46.0f;
        AppendBoxMinMax(
            mesh,
            {px - sx * 0.5f, py - sy * 0.5f, surface_z + 12.0f},
            {px + sx * 0.5f, py + sy * 0.5f, surface_z + 20.0f},
            ring_yellow);
    }
    // Crisp "H" marking
    const float h_half = pad_radius * 0.42f;
    const float bar_w = std::max(38.0f, pad_radius * 0.12f);
    AppendBoxMinMax(
        mesh,
        {cx - h_half - bar_w * 0.5f, cy - h_half, surface_z + 12.0f},
        {cx - h_half + bar_w * 0.5f, cy + h_half, surface_z + 22.0f},
        h_white);
    AppendBoxMinMax(
        mesh,
        {cx + h_half - bar_w * 0.5f, cy - h_half, surface_z + 12.0f},
        {cx + h_half + bar_w * 0.5f, cy + h_half, surface_z + 22.0f},
        h_white);
    AppendBoxMinMax(
        mesh,
        {cx - h_half, cy - bar_w * 0.5f, surface_z + 12.0f},
        {cx + h_half, cy + bar_w * 0.5f, surface_z + 22.0f},
        h_white);

    // Four perimeter corner beacons
    const float b_off = pad_radius * 0.88f;
    for (float sx : {-1.0f, 1.0f}) {
        for (float sy : {-1.0f, 1.0f}) {
            AppendCylinderZ(
                mesh,
                {cx + sx * b_off, cy + sy * b_off, surface_z + 12.0f},
                24.0f, 18.0f, 44.0f, 8, beacon_amber);
        }
    }
}

void AppendHangar(
    MeshData& mesh,
    float cx,
    float cy,
    float base_z,
    float width_x,
    float depth_y,
    float wall_h,
    float roof_h) {
    const Vec3f wall{0.58f, 0.60f, 0.62f};
    const Vec3f roof{0.28f, 0.34f, 0.42f};
    const Vec3f door{0.15f, 0.17f, 0.20f};
    const Vec3f trim{0.82f, 0.30f, 0.20f};

    AppendBoxMinMax(
        mesh,
        {cx - width_x * 0.5f, cy - depth_y * 0.5f, base_z},
        {cx + width_x * 0.5f, cy + depth_y * 0.5f, base_z + wall_h},
        wall);
    AppendGableRoof(mesh, {cx, cy, base_z + wall_h}, width_x + 40.0f, depth_y + 40.0f, roof_h, false, roof, wall);
    // Wide hangar bay door facing +Y (apron side in OpenTTD Direction::N)
    AppendBoxMinMax(
        mesh,
        {cx - width_x * 0.38f, cy + depth_y * 0.5f - 8.0f, base_z},
        {cx + width_x * 0.38f, cy + depth_y * 0.5f + 16.0f, base_z + wall_h * 0.78f},
        door);
    // Accent stripe above hangar doorway
    AppendBoxMinMax(
        mesh,
        {cx - width_x * 0.44f, cy + depth_y * 0.5f - 4.0f, base_z + wall_h * 0.80f},
        {cx + width_x * 0.44f, cy + depth_y * 0.5f + 22.0f, base_z + wall_h * 0.92f},
        trim);
}

void AppendControlTower(
    MeshData& mesh,
    float cx,
    float cy,
    float base_z,
    float shaft_h) {
    const Vec3f concrete{0.78f, 0.76f, 0.71f};
    const Vec3f cab_roof{0.34f, 0.38f, 0.43f};
    const Vec3f glass{0.18f, 0.38f, 0.54f};
    const Vec3f mast{0.72f, 0.74f, 0.76f};
    const Vec3f beacon{0.92f, 0.20f, 0.16f};

    // Base plinth + tapered tower shaft
    AppendBoxMinMax(mesh, {cx - 280.0f, cy - 280.0f, base_z}, {cx + 280.0f, cy + 280.0f, base_z + 110.0f}, concrete);
    AppendBoxMinMax(mesh, {cx - 180.0f, cy - 180.0f, base_z + 110.0f}, {cx + 180.0f, cy + 180.0f, base_z + shaft_h}, concrete);
    // Cantilevered observation cab
    const float cab_z = base_z + shaft_h;
    AppendBoxMinMax(mesh, {cx - 260.0f, cy - 260.0f, cab_z}, {cx + 260.0f, cy + 260.0f, cab_z + 70.0f}, concrete);
    AppendBoxMinMax(mesh, {cx - 245.0f, cy - 245.0f, cab_z + 70.0f}, {cx + 245.0f, cy + 245.0f, cab_z + 210.0f}, glass);
    AppendBoxMinMax(mesh, {cx - 285.0f, cy - 285.0f, cab_z + 210.0f}, {cx + 285.0f, cy + 285.0f, cab_z + 260.0f}, cab_roof);
    // Roof radar dome + antenna mast
    AppendCylinderZ(mesh, {cx + 90.0f, cy, cab_z + 260.0f}, 75.0f, 55.0f, 110.0f, 10, concrete);
    AppendCylinderZ(mesh, {cx - 90.0f, cy, cab_z + 260.0f}, 18.0f, 8.0f, 240.0f, 8, mast);
    AppendCylinderZ(mesh, {cx - 90.0f, cy, cab_z + 500.0f}, 20.0f, 16.0f, 36.0f, 8, beacon);
}

void AppendTerminalBlock(
    MeshData& mesh,
    float cx,
    float cy,
    float base_z,
    float length_x,
    float depth_y,
    float height_z,
    const Vec3f& facade_col,
    const Vec3f& roof_col) {
    const Vec3f glass{0.20f, 0.40f, 0.56f};
    const Vec3f trim{0.84f, 0.83f, 0.78f};

    AppendBoxMinMax(
        mesh,
        {cx - length_x * 0.5f, cy - depth_y * 0.5f, base_z},
        {cx + length_x * 0.5f, cy + depth_y * 0.5f, base_z + height_z},
        facade_col);
    // Glazed curtain wall bands on +Y and -Y facades
    AppendBoxMinMax(
        mesh,
        {cx - length_x * 0.44f, cy - depth_y * 0.5f - 10.0f, base_z + height_z * 0.28f},
        {cx + length_x * 0.44f, cy + depth_y * 0.5f + 10.0f, base_z + height_z * 0.72f},
        glass);
    // Overhanging roof slab & mechanical parapet
    AppendBoxMinMax(
        mesh,
        {cx - length_x * 0.52f, cy - depth_y * 0.54f, base_z + height_z},
        {cx + length_x * 0.52f, cy + depth_y * 0.54f, base_z + height_z + 44.0f},
        roof_col);
    AppendBoxMinMax(
        mesh,
        {cx - length_x * 0.36f, cy - depth_y * 0.30f, base_z + height_z + 44.0f},
        {cx + length_x * 0.36f, cy + depth_y * 0.30f, base_z + height_z + 104.0f},
        trim);
}

void AppendRadarStation(MeshData& mesh, float cx, float cy, float base_z) {
    const Vec3f base_col{0.58f, 0.60f, 0.58f};
    const Vec3f lattice{0.76f, 0.78f, 0.80f};
    const Vec3f dish{0.92f, 0.90f, 0.85f};
    const Vec3f stripe{0.86f, 0.24f, 0.18f};

    AppendBoxMinMax(mesh, {cx - 190.0f, cy - 190.0f, base_z}, {cx + 190.0f, cy + 190.0f, base_z + 120.0f}, base_col);
    AppendCylinderZ(mesh, {cx, cy, base_z + 120.0f}, 52.0f, 30.0f, 340.0f, 8, lattice);
    AppendBoxMinMax(mesh, {cx - 190.0f, cy - 34.0f, base_z + 430.0f}, {cx + 190.0f, cy + 34.0f, base_z + 520.0f}, dish);
    AppendBoxMinMax(mesh, {cx - 196.0f, cy - 38.0f, base_z + 462.0f}, {cx + 196.0f, cy + 38.0f, base_z + 488.0f}, stripe);
}

MeshData BuildHeliportMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;
    const Vec3f concrete{0.68f, 0.67f, 0.63f};
    const Vec3f tower_wall{0.76f, 0.74f, 0.68f};
    const Vec3f glass{0.19f, 0.37f, 0.52f};
    const Vec3f steel{0.26f, 0.29f, 0.33f};
    const Vec3f deck_col{0.42f, 0.44f, 0.46f};

    // Street-level podium grounded at Z = 0 inside a single 1600x1600 cm tile.
    AppendBoxMinMax(surface, {-740.0f, -740.0f, 0.0f}, {740.0f, 740.0f, 44.0f}, concrete);
    // Four-story urban heliport tower bringing the rooftop pad to OpenTTD delta_z = 60 (1500 cm).
    AppendBoxMinMax(m, {-520.0f, -520.0f, 44.0f}, {520.0f, 520.0f, 1380.0f}, tower_wall);
    // Horizontal glazed window bands on all four stories
    for (int32_t floor = 0; floor < 4; ++floor) {
        const float fz0 = 160.0f + static_cast<float>(floor) * 300.0f;
        const float fz1 = fz0 + 150.0f;
        AppendBoxMinMax(m, {-532.0f, -430.0f, fz0}, {532.0f, 430.0f, fz1}, glass);
        AppendBoxMinMax(m, {-430.0f, -532.0f, fz0}, {430.0f, 532.0f, fz1}, glass);
    }
    // Structural corner columns
    for (float sx : {-1.0f, 1.0f}) {
        for (float sy : {-1.0f, 1.0f}) {
            AppendBoxMinMax(
                m,
                {sx * 465.0f - 75.0f, sy * 465.0f - 75.0f, 44.0f},
                {sx * 465.0f + 75.0f, sy * 465.0f + 75.0f, 1400.0f},
                concrete);
        }
    }
    // Cantilevered helipad platform (deck top at ~1480..1502 cm)
    AppendBoxMinMax(m, {-680.0f, -680.0f, 1380.0f}, {680.0f, 680.0f, 1478.0f}, deck_col);
    // Safety netting rail bars around deck edge
    AppendBoxMinMax(m, {-730.0f, -730.0f, 1456.0f}, {730.0f, -680.0f, 1480.0f}, steel);
    AppendBoxMinMax(m, {-730.0f, 680.0f, 1456.0f}, {730.0f, 730.0f, 1480.0f}, steel);
    AppendBoxMinMax(m, {-730.0f, -680.0f, 1456.0f}, {-680.0f, 680.0f, 1480.0f}, steel);
    AppendBoxMinMax(m, {680.0f, -680.0f, 1456.0f}, {730.0f, 680.0f, 1480.0f}, steel);

    AppendHelipadMarking(m, 0.0f, 0.0f, 1478.0f, 520.0f);
    return m;
}

MeshData BuildHelidepotMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;
    const Vec3f apron{0.46f, 0.47f, 0.45f};
    const Vec3f building{0.74f, 0.70f, 0.62f};
    const Vec3f roof{0.30f, 0.36f, 0.42f};
    const Vec3f fence{0.34f, 0.36f, 0.38f};

    // 2x2 footprint (3200x3200 cm), grounded at Z = 0, matching _tile_table_helidepot_0:
    // (0,0) low building, (1,0) hangar, (0,1) helipad, (1,1) apron.
    AppendBoxMinMax(surface, {-1540.0f, -1540.0f, 0.0f}, {1540.0f, 1540.0f, 26.0f}, apron);
    AppendTerminalBlock(m, -800.0f, -820.0f, 26.0f, 1180.0f, 920.0f, 320.0f, building, roof);
    AppendHangar(m, 800.0f, -800.0f, 26.0f, 1240.0f, 1080.0f, 360.0f, 150.0f);
    AppendHelipadMarking(surface, -800.0f, 780.0f, 26.0f, 580.0f);
    // Ground taxiway guidelines between hangar and helipad
    AppendBoxMinMax(surface, {-220.0f, 740.0f, 26.0f}, {820.0f, 820.0f, 33.0f}, {0.90f, 0.78f, 0.22f});
    AppendBoxMinMax(surface, {760.0f, -240.0f, 26.0f}, {840.0f, 820.0f, 33.0f}, {0.90f, 0.78f, 0.22f});
    // Low perimeter curb along south/east edges
    AppendBoxMinMax(m, {-1540.0f, 1490.0f, 26.0f}, {1540.0f, 1540.0f, 78.0f}, fence);
    AppendBoxMinMax(m, {1490.0f, -1540.0f, 26.0f}, {1540.0f, 1540.0f, 78.0f}, fence);
    return m;
}

MeshData BuildHelistationMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;
    const Vec3f apron{0.45f, 0.46f, 0.45f};
    const Vec3f terminal{0.76f, 0.72f, 0.64f};
    const Vec3f roof{0.26f, 0.34f, 0.44f};
    const Vec3f taxi_line{0.92f, 0.78f, 0.20f};

    // 4x2 footprint (6400x3200 cm), matching _tile_table_helistation_0:
    // (0,0) hangar, (1,0) ops building, (2,0)(3,0)(3,1) three helipads, (0..2,1) apron.
    AppendBoxMinMax(surface, {-3140.0f, -1540.0f, 0.0f}, {3140.0f, 1540.0f, 26.0f}, apron);
    AppendHangar(m, -2380.0f, -800.0f, 26.0f, 1280.0f, 1120.0f, 380.0f, 160.0f);
    AppendTerminalBlock(m, -800.0f, -800.0f, 26.0f, 1320.0f, 1020.0f, 360.0f, terminal, roof);
    AppendControlTower(m, -800.0f, -1100.0f, 386.0f, 220.0f);

    // Three distinct landing pads without any runway strip
    AppendHelipadMarking(surface, 800.0f, -800.0f, 26.0f, 560.0f);
    AppendHelipadMarking(surface, 2380.0f, -800.0f, 26.0f, 560.0f);
    AppendHelipadMarking(surface, 2380.0f, 780.0f, 26.0f, 560.0f);

    // Connecting apron taxi guide lines
    AppendBoxMinMax(surface, {-2400.0f, 740.0f, 26.0f}, {1780.0f, 820.0f, 33.0f}, taxi_line);
    AppendBoxMinMax(surface, {760.0f, -200.0f, 26.0f}, {840.0f, 820.0f, 33.0f}, taxi_line);
    return m;
}

MeshData BuildSmallAirfieldMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;
    const Vec3f turf_apron{0.44f, 0.46f, 0.39f};
    const Vec3f tarmac{0.46f, 0.47f, 0.45f};
    const Vec3f terminal{0.76f, 0.68f, 0.56f};
    const Vec3f roof{0.50f, 0.24f, 0.18f};
    const Vec3f windsock{0.94f, 0.42f, 0.12f};

    // 4x3 footprint (6400x4800 cm), matching _tile_table_country_0 (Direction::N):
    // y=0 (-Y): buildings & hangar; y=1: apron/grass; y=2 (+Y): single runway along X.
    AppendBoxMinMax(surface, {-3120.0f, -2320.0f, 0.0f}, {3120.0f, 2320.0f, 24.0f}, turf_apron);
    AppendBoxMinMax(surface, {-2960.0f, -2200.0f, 24.0f}, {2960.0f, 780.0f, 34.0f}, tarmac);

    // Single runway along X on +Y side (y = +1600)
    AppendRunwayStrip(surface, 0.0f, 1560.0f, 24.0f, 6080.0f, 1020.0f);

    // Small rural terminal + boarding shed on -Y side (x = -2400..+600, y = -1600)
    AppendTerminalBlock(m, -1480.0f, -1580.0f, 34.0f, 1860.0f, 880.0f, 300.0f, terminal, roof);
    AppendGableRoof(m, {-1480.0f, -1580.0f, 378.0f}, 1820.0f, 860.0f, 140.0f, true, roof, terminal);
    // Compact control booth on terminal end
    AppendControlTower(m, 120.0f, -1620.0f, 34.0f, 440.0f);
    // Hangar at (3,0) (+X, -Y) facing +Y toward apron
    AppendHangar(m, 2280.0f, -1560.0f, 34.0f, 1340.0f, 1140.0f, 380.0f, 170.0f);
    // Windsock pole on west apron edge (tile (0,1))
    AppendCylinderZ(m, {-2780.0f, 0.0f, 34.0f}, 16.0f, 10.0f, 420.0f, 8, {0.82f, 0.82f, 0.80f});
    AppendBoxMinMax(m, {-2780.0f, -32.0f, 395.0f}, {-2560.0f, 32.0f, 455.0f}, windsock);
    return m;
}

MeshData BuildCityAirportMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;
    const Vec3f apron{0.47f, 0.48f, 0.46f};
    const Vec3f taxi{0.34f, 0.36f, 0.38f};
    const Vec3f terminal{0.78f, 0.75f, 0.67f};
    const Vec3f roof{0.26f, 0.33f, 0.40f};
    const Vec3f taxi_line{0.92f, 0.78f, 0.20f};

    // 6x6 footprint (9600x9600 cm), matching _tile_table_city_0 (Direction::N):
    // terminal on -X/-Y, hangar at (5,0), tower at (5,3), radar at (0,3), runway on +Y (y=5).
    AppendBoxMinMax(surface, {-4720.0f, -4720.0f, 0.0f}, {4720.0f, 4720.0f, 28.0f}, apron);
    // Parallel taxiway strip & cross connectors
    AppendBoxMinMax(surface, {-4560.0f, 2100.0f, 28.0f}, {4560.0f, 2720.0f, 36.0f}, taxi);
    AppendBoxMinMax(surface, {-4500.0f, 2380.0f, 36.0f}, {4500.0f, 2440.0f, 41.0f}, taxi_line);

    // Main runway along X on +Y side (y = +3920)
    AppendRunwayStrip(surface, 0.0f, 3920.0f, 28.0f, 9260.0f, 1180.0f);

    // Main terminal concourse along west/north apron
    AppendTerminalBlock(m, -3660.0f, -2380.0f, 28.0f, 1520.0f, 3680.0f, 440.0f, terminal, roof);
    // Boarding pier + rotunda pavilion extending into apron (tiles (1..2, 1))
    AppendTerminalBlock(m, -1720.0f, -2640.0f, 28.0f, 2240.0f, 760.0f, 300.0f, terminal, roof);
    AppendCylinderZ(m, {-680.0f, -2640.0f, 28.0f}, 540.0f, 520.0f, 360.0f, 14, terminal);
    AppendCylinderZ(m, {-680.0f, -2640.0f, 388.0f}, 560.0f, 420.0f, 80.0f, 14, roof);

    // Hangar at (5,0) (+X, -Y)
    AppendHangar(m, 3840.0f, -3840.0f, 28.0f, 1420.0f, 1280.0f, 420.0f, 190.0f);
    // ATC control tower at (5,3)
    AppendControlTower(m, 3920.0f, 640.0f, 28.0f, 760.0f);
    // Radar tower at (0,3)
    AppendRadarStation(m, -4000.0f, 680.0f, 28.0f);
    return m;
}

MeshData BuildInternationalHubMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;
    const Vec3f apron{0.47f, 0.48f, 0.46f};
    const Vec3f terminal{0.80f, 0.77f, 0.70f};
    const Vec3f roof{0.22f, 0.32f, 0.44f};
    const Vec3f taxi_line{0.92f, 0.78f, 0.20f};

    // 7x7 footprint (11200x11200 cm), matching _tile_table_international_0:
    // North runway at y=0 (-Y), south runway at y=6 (+Y), central concourse & tower,
    // two hangars at (6,1) and (0,3), two helipads at (6,3) and (6,4).
    AppendBoxMinMax(surface, {-5520.0f, -5520.0f, 0.0f}, {5520.0f, 5520.0f, 30.0f}, apron);

    // Dual split runways along X on -Y and +Y edges
    AppendRunwayStrip(surface, 0.0f, -4760.0f, 30.0f, 10840.0f, 1180.0f);
    AppendRunwayStrip(surface, 0.0f, 4760.0f, 30.0f, 10840.0f, 1180.0f);

    // Apron perimeter taxiway markings
    AppendBoxMinMax(surface, {-4600.0f, -3200.0f, 30.0f}, {4600.0f, -3140.0f, 36.0f}, taxi_line);
    AppendBoxMinMax(surface, {-4600.0f, 3140.0f, 30.0f}, {4600.0f, 3200.0f, 36.0f}, taxi_line);

    // Central island terminal concourse with dual gate piers
    AppendTerminalBlock(m, 0.0f, -640.0f, 30.0f, 1780.0f, 3960.0f, 480.0f, terminal, roof);
    AppendTerminalBlock(m, -1240.0f, -1520.0f, 30.0f, 920.0f, 420.0f, 240.0f, terminal, roof);
    AppendTerminalBlock(m, 1240.0f, -1520.0f, 30.0f, 920.0f, 420.0f, 240.0f, terminal, roof);
    AppendTerminalBlock(m, -1240.0f, 160.0f, 30.0f, 920.0f, 420.0f, 240.0f, terminal, roof);
    AppendTerminalBlock(m, 1240.0f, 160.0f, 30.0f, 920.0f, 420.0f, 240.0f, terminal, roof);

    // Central tall ATC tower at (3,4)
    AppendControlTower(m, 0.0f, 1840.0f, 30.0f, 920.0f);
    // Two hangars at (6,1) and (0,3)
    AppendHangar(m, 4640.0f, -3040.0f, 30.0f, 1440.0f, 1320.0f, 440.0f, 200.0f);
    AppendHangar(m, -4640.0f, 0.0f, 30.0f, 1440.0f, 1320.0f, 440.0f, 200.0f);
    // Two helipads at (6,3) and (6,4)
    AppendHelipadMarking(surface, 4640.0f, 0.0f, 30.0f, 560.0f);
    AppendHelipadMarking(surface, 4640.0f, 1600.0f, 30.0f, 560.0f);
    // Radar stations
    AppendRadarStation(m, -4680.0f, -3040.0f, 30.0f);
    AppendRadarStation(m, 4680.0f, 3100.0f, 30.0f);
    return m;
}

MeshData BuildIntercontinentalHubMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;
    const Vec3f apron{0.46f, 0.47f, 0.46f};
    const Vec3f terminal{0.82f, 0.79f, 0.72f};
    const Vec3f roof{0.20f, 0.30f, 0.44f};
    const Vec3f taxi_line{0.92f, 0.78f, 0.20f};

    // 9x11 footprint (14400x17600 cm), matching _tile_table_intercontinental_0:
    // Dual parallel north runways (y=0,1), dual parallel south runways (y=9,10),
    // grand central concourse, tower, 2 helipads, 2 wide-body hangars.
    AppendBoxMinMax(surface, {-7120.0f, -8720.0f, 0.0f}, {7120.0f, 8720.0f, 32.0f}, apron);

    // Four runways: two parallel on -Y and two parallel on +Y
    AppendRunwayStrip(surface, 400.0f, -7900.0f, 32.0f, 12800.0f, 1140.0f);
    AppendRunwayStrip(surface, -400.0f, -6300.0f, 32.0f, 12800.0f, 1140.0f);
    AppendRunwayStrip(surface, 400.0f, 6300.0f, 32.0f, 12800.0f, 1140.0f);
    AppendRunwayStrip(surface, -400.0f, 7900.0f, 32.0f, 12800.0f, 1140.0f);

    // Central apron taxiway guidelines
    AppendBoxMinMax(surface, {-5600.0f, -4820.0f, 32.0f}, {5600.0f, -4760.0f, 38.0f}, taxi_line);
    AppendBoxMinMax(surface, {-5600.0f, 4760.0f, 32.0f}, {5600.0f, 4820.0f, 38.0f}, taxi_line);

    // Grand central hub concourse spanning y=4..7 (x=0)
    AppendTerminalBlock(m, 0.0f, 480.0f, 32.0f, 2100.0f, 5400.0f, 560.0f, terminal, roof);
    // Boarding gate fingers on both flanks
    for (float gy : {-1600.0f, -120.0f, 1360.0f}) {
        AppendTerminalBlock(m, -1480.0f, gy, 32.0f, 1120.0f, 440.0f, 260.0f, terminal, roof);
        AppendTerminalBlock(m, 1480.0f, gy, 32.0f, 1120.0f, 440.0f, 260.0f, terminal, roof);
    }
    // South rotunda pavilion (tile (4,7))
    AppendCylinderZ(m, {0.0f, 3440.0f, 32.0f}, 860.0f, 820.0f, 460.0f, 16, terminal);
    AppendCylinderZ(m, {0.0f, 3440.0f, 492.0f}, 900.0f, 620.0f, 120.0f, 16, roof);

    // Flagship ATC tower at (3,3) and two helipads at (4,3) & (5,3)
    AppendControlTower(m, -1560.0f, -3200.0f, 32.0f, 1080.0f);
    AppendHelipadMarking(surface, 0.0f, -3200.0f, 32.0f, 580.0f);
    AppendHelipadMarking(surface, 1600.0f, -3200.0f, 32.0f, 580.0f);

    // Two wide-body hangars at (8,4) and (0,5)
    AppendHangar(m, 6080.0f, -1600.0f, 32.0f, 1680.0f, 1520.0f, 480.0f, 220.0f);
    AppendHangar(m, -6080.0f, 0.0f, 32.0f, 1680.0f, 1520.0f, 480.0f, 220.0f);

    // Radar facilities
    AppendRadarStation(m, -6160.0f, -7840.0f, 32.0f);
    AppendRadarStation(m, 4480.0f, -4560.0f, 32.0f);
    return m;
}

MeshData BuildOilRigMesh() {
    MeshData m;
    const Vec3f jacket_steel{0.26f, 0.30f, 0.34f};
    const Vec3f splash_yellow{0.88f, 0.68f, 0.14f};
    const Vec3f deck_steel{0.34f, 0.37f, 0.40f};
    const Vec3f rail_yellow{0.90f, 0.72f, 0.16f};
    const Vec3f derrick_steel{0.44f, 0.47f, 0.50f};
    const Vec3f crown_orange{0.86f, 0.28f, 0.14f};
    const Vec3f quarters_wall{0.72f, 0.74f, 0.75f};
    const Vec3f quarters_roof{0.28f, 0.35f, 0.42f};
    const Vec3f glass{0.18f, 0.36f, 0.50f};
    const Vec3f tank_steel{0.60f, 0.62f, 0.64f};
    const Vec3f crane_yellow{0.86f, 0.62f, 0.14f};
    const Vec3f flare_tip{0.96f, 0.54f, 0.12f};
    const Vec3f pipe_steel{0.50f, 0.53f, 0.56f};

    // Native 2x3 offshore oil rig structure (3200x4800 cm -> local [-1600,+1600] x [-2400,+2400])
    // matching OpenTTD _tile_table_oil_rig_0:
    //   (0,0) [-1600..0, -2400..-800]: 1x1 AT_OILRIG / StationType::Oilrig helipad at delta_z=54 (1350 cm)
    //   (0,1) [-1600..0,  -800..+800]: processing separators & pipe bridge
    //   (0,2) [-1600..0,  +800..+2400]: crew quarters & marine bridge
    //   (1,0) [0..+1600, -2400..-800]: crude storage tanks & offshore crane
    //   (1,1) [0..+1600,  -800..+800]: main drilling floor & tall lattice derrick
    //   (1,2) [0..+1600,  +800..+2400]: turbine/compressor hall & gas flare tower

    // 1. Open six-leg offshore steel jacket descending to sea level Z = 0 with splash-zone collars.
    for (float lx : {-1320.0f, 1320.0f}) {
        for (float ly : {-2120.0f, 0.0f, 2120.0f}) {
            AppendCylinderZ(m, {lx, ly, 0.0f}, 84.0f, 76.0f, 115.0f, 10, splash_yellow);
            AppendCylinderZ(m, {lx, ly, 115.0f}, 72.0f, 66.0f, 285.0f, 10, jacket_steel);
        }
    }
    // Perimeter and transverse jacket bracing beams above water (open sea clearance beneath deck)
    for (float bz : {170.0f, 330.0f}) {
        AppendBoxMinMax(m, {-1320.0f, -2148.0f, bz}, {1320.0f, -2092.0f, bz + 46.0f}, jacket_steel);
        AppendBoxMinMax(m, {-1320.0f, -28.0f, bz}, {1320.0f, 28.0f, bz + 46.0f}, jacket_steel);
        AppendBoxMinMax(m, {-1320.0f, 2092.0f, bz}, {1320.0f, 2148.0f, bz + 46.0f}, jacket_steel);
        AppendBoxMinMax(m, {-1348.0f, -2120.0f, bz}, {-1292.0f, 2120.0f, bz + 46.0f}, jacket_steel);
        AppendBoxMinMax(m, {1292.0f, -2120.0f, bz}, {1348.0f, 2120.0f, bz + 46.0f}, jacket_steel);
    }
    // Wellhead conductor riser pipes under the (1,1) drilling bay
    AppendCylinderZ(m, {760.0f, -40.0f, 0.0f}, 42.0f, 42.0f, 395.0f, 8, jacket_steel);
    AppendCylinderZ(m, {900.0f, -40.0f, 0.0f}, 42.0f, 42.0f, 395.0f, 8, jacket_steel);
    // Boat-landing bumper along the (0,0) ship-docking side
    AppendBoxMinMax(m, {-1520.0f, -2020.0f, 65.0f}, {-1380.0f, -1180.0f, 380.0f}, jacket_steel);

    // 2. Elevated industrial main platform deck spanning the full 2x3 rig footprint (z = 380..455 cm).
    AppendBoxMinMax(m, {-1540.0f, -2340.0f, 380.0f}, {1540.0f, 2340.0f, 455.0f}, deck_steel);
    // High-visibility perimeter safety curbs
    AppendBoxMinMax(m, {-1540.0f, -2340.0f, 455.0f}, {1540.0f, -2300.0f, 525.0f}, rail_yellow);
    AppendBoxMinMax(m, {-1540.0f, 2300.0f, 455.0f}, {1540.0f, 2340.0f, 525.0f}, rail_yellow);
    AppendBoxMinMax(m, {-1540.0f, -2300.0f, 455.0f}, {-1500.0f, 2300.0f, 525.0f}, rail_yellow);
    AppendBoxMinMax(m, {1500.0f, -2300.0f, 455.0f}, {1540.0f, 2300.0f, 525.0f}, rail_yellow);

    // 3. Tile (0,0) helipad structure centered at (-800, -1600) with landing deck surface at
    //    exact z = 1350.0 cm (OpenTTD oilrig delta_z = 54 * 25 cm/px).
    constexpr float hx = FacilityModels::kOilRigHelipadLocalOffsetCm.x; // -800.0f
    constexpr float hy = FacilityModels::kOilRigHelipadLocalOffsetCm.y; // -1600.0f
    for (float sx : {-1.0f, 1.0f}) {
        for (float sy : {-1.0f, 1.0f}) {
            AppendCylinderZ(m, {hx + sx * 360.0f, hy + sy * 360.0f, 455.0f}, 44.0f, 38.0f, 825.0f, 8, jacket_steel);
        }
    }
    // Elevated helipad support truss & deck slab (top surface of pad marking slab sits at z = 1350.0 cm)
    AppendBoxMinMax(m, {hx - 400.0f, hy - 400.0f, 860.0f}, {hx + 400.0f, hy + 400.0f, 920.0f}, jacket_steel);
    AppendBoxMinMax(m, {hx - 620.0f, hy - 620.0f, 1280.0f}, {hx + 620.0f, hy + 620.0f, 1338.0f}, deck_steel);
    AppendHelipadMarking(m, hx, hy, 1338.0f, 510.0f);

    // 4. Tile (0,1) central processing separators and pipe bridge.
    AppendBoxMinMax(m, {-1340.0f, -620.0f, 455.0f}, {-240.0f, 560.0f, 610.0f}, jacket_steel);
    AppendCylinderZ(m, {-1040.0f, -240.0f, 610.0f}, 175.0f, 175.0f, 360.0f, 12, tank_steel);
    AppendCylinderZ(m, {-560.0f, 220.0f, 610.0f}, 165.0f, 165.0f, 330.0f, 12, ShadeColor(tank_steel, 0.92f));
    AppendBoxMinMax(m, {-240.0f, -140.0f, 640.0f}, {340.0f, 140.0f, 725.0f}, pipe_steel);

    // 5. Tile (0,2) three-story marine crew quarters & operations bridge.
    AppendBoxMinMax(m, {-1420.0f, 960.0f, 455.0f}, {-160.0f, 2180.0f, 1110.0f}, quarters_wall);
    AppendBoxMinMax(m, {-1440.0f, 940.0f, 1110.0f}, {-140.0f, 2200.0f, 1165.0f}, quarters_roof);
    AppendBoxMinMax(m, {-1432.0f, 948.0f, 700.0f}, {-148.0f, 2192.0f, 765.0f}, crown_orange);
    AppendBoxMinMax(m, {-1320.0f, 944.0f, 840.0f}, {-260.0f, 2196.0f, 995.0f}, glass);
    // Comms mast and orange enclosed lifeboats on davits
    AppendCylinderZ(m, {-780.0f, 1580.0f, 1165.0f}, 24.0f, 10.0f, 360.0f, 8, pipe_steel);
    AppendBoxMinMax(m, {-1510.0f, 1120.0f, 520.0f}, {-1420.0f, 1480.0f, 660.0f}, crown_orange);
    AppendBoxMinMax(m, {-1510.0f, 1660.0f, 520.0f}, {-1420.0f, 2020.0f, 660.0f}, crown_orange);

    // 6. Tile (1,0) crude oil storage tank farm & yellow offshore pedestal crane.
    AppendCylinderZ(m, {480.0f, -1880.0f, 455.0f}, 270.0f, 270.0f, 480.0f, 14, tank_steel);
    AppendCylinderZ(m, {1080.0f, -1320.0f, 455.0f}, 250.0f, 250.0f, 440.0f, 14, ShadeColor(tank_steel, 0.93f));
    AppendBoxMinMax(m, {320.0f, -1580.0f, 560.0f}, {1080.0f, -1480.0f, 620.0f}, pipe_steel);
    AppendCylinderZ(m, {1240.0f, -2060.0f, 455.0f}, 72.0f, 60.0f, 290.0f, 10, crane_yellow);
    AppendBoxMinMax(m, {1140.0f, -2160.0f, 720.0f}, {1340.0f, -1960.0f, 860.0f}, crane_yellow);
    AppendBoxMinMax(m, {820.0f, -2100.0f, 860.0f}, {1320.0f, -2020.0f, 925.0f}, crane_yellow);

    // 7. Tile (1,1) main drilling substructure and tall 5-tier tapered steel lattice derrick (z = 455..2265 cm).
    constexpr float dx = 820.0f;
    constexpr float dy = 40.0f;
    AppendBoxMinMax(m, {dx - 460.0f, dy - 460.0f, 455.0f}, {dx + 460.0f, dy + 460.0f, 690.0f}, jacket_steel);
    constexpr int32_t kDerrickTiers = 5;
    for (int32_t tier = 0; tier < kDerrickTiers; ++tier) {
        const float z0 = 690.0f + static_cast<float>(tier) * 286.0f;
        const float z1 = z0 + 286.0f;
        const float half_span = 330.0f - static_cast<float>(tier) * 48.0f;
        const float col_half = 30.0f - static_cast<float>(tier) * 2.5f;
        for (float sx : {-1.0f, 1.0f}) {
            for (float sy : {-1.0f, 1.0f}) {
                AppendBoxMinMax(
                    m,
                    {dx + sx * half_span - col_half, dy + sy * half_span - col_half, z0},
                    {dx + sx * half_span + col_half, dy + sy * half_span + col_half, z1},
                    derrick_steel);
            }
        }
        AppendBoxMinMax(m, {dx - half_span, dy - half_span - 18.0f, z1 - 36.0f}, {dx + half_span, dy - half_span + 18.0f, z1}, derrick_steel);
        AppendBoxMinMax(m, {dx - half_span, dy + half_span - 18.0f, z1 - 36.0f}, {dx + half_span, dy + half_span + 18.0f, z1}, derrick_steel);
        AppendBoxMinMax(m, {dx - half_span - 18.0f, dy - half_span, z1 - 36.0f}, {dx - half_span + 18.0f, dy + half_span, z1}, derrick_steel);
        AppendBoxMinMax(m, {dx + half_span - 18.0f, dy - half_span, z1 - 36.0f}, {dx + half_span + 18.0f, dy + half_span, z1}, derrick_steel);
    }
    // Crown block and aviation warning beacon atop the derrick (z = 2120..2265 cm)
    AppendBoxMinMax(m, {dx - 135.0f, dy - 135.0f, 2120.0f}, {dx + 135.0f, dy + 135.0f, 2205.0f}, crown_orange);
    AppendCylinderZ(m, {dx, dy, 2205.0f}, 28.0f, 20.0f, 60.0f, 8, flare_tip);

    // 8. Tile (1,2) turbine/compressor house and tall offshore gas flare stack.
    AppendBoxMinMax(m, {200.0f, 980.0f, 455.0f}, {1140.0f, 1880.0f, 840.0f}, tank_steel);
    AppendBoxMinMax(m, {180.0f, 960.0f, 840.0f}, {1160.0f, 1900.0f, 885.0f}, quarters_roof);
    AppendCylinderZ(m, {440.0f, 1420.0f, 885.0f}, 42.0f, 36.0f, 240.0f, 8, jacket_steel);
    AppendCylinderZ(m, {820.0f, 1420.0f, 885.0f}, 42.0f, 36.0f, 240.0f, 8, jacket_steel);
    AppendCylinderZ(m, {1340.0f, 2120.0f, 455.0f}, 48.0f, 24.0f, 1080.0f, 8, jacket_steel);
    AppendCylinderZ(m, {1340.0f, 2120.0f, 1535.0f}, 54.0f, 10.0f, 125.0f, 8, flare_tip);
    return m;
}

}  // namespace

AirportArchetypeSpec FacilityModels::GetAirportArchetypeSpec(AirportArchetype archetype) noexcept {
    switch (archetype) {
        case AirportArchetype::SmallAirfield:       return {archetype, 4u, 3u, true};
        case AirportArchetype::CityAirport:         return {archetype, 6u, 6u, true};
        case AirportArchetype::InternationalHub:    return {archetype, 7u, 7u, true};
        case AirportArchetype::IntercontinentalHub: return {archetype, 9u, 11u, true};
        case AirportArchetype::Heliport:            return {archetype, 1u, 1u, false};
        case AirportArchetype::Helidepot:           return {archetype, 2u, 2u, false};
        case AirportArchetype::Helistation:         return {archetype, 4u, 2u, false};
        case AirportArchetype::OilRig:              return {archetype, 2u, 3u, false};
        default:                                    return {AirportArchetype::SmallAirfield, 4u, 3u, true};
    }
}

TileSpan2D FacilityModels::VanillaAirportUnrotatedTiles(uint8_t native_airport_type) noexcept {
    switch (native_airport_type) {
        case kOpenTtdAirportSmall:            return {4u, 3u};
        case kOpenTtdAirportLarge:            return {6u, 6u};
        case kOpenTtdAirportHeliport:         return {1u, 1u};
        case kOpenTtdAirportMetropolitan:     return {6u, 6u};
        case kOpenTtdAirportInternational:    return {7u, 7u};
        case kOpenTtdAirportCommuter:         return {5u, 4u};
        case kOpenTtdAirportHelidepot:        return {2u, 2u};
        case kOpenTtdAirportIntercontinental: return {9u, 11u};
        case kOpenTtdAirportHelistation:      return {4u, 2u};
        case kOpenTtdAirportOilrig:           return {1u, 1u};
        default:                              return {0u, 0u};
    }
}

bool FacilityModels::DoesAirportRotationSwapDimensions(uint8_t native_rotation) noexcept {
    const uint8_t dir = native_rotation & 0x07u;
    return dir == 2u || dir == 6u; // OpenTTD Direction::E (2) or Direction::W (6)
}

float FacilityModels::AirportRotationToUnrealYawDeg(uint8_t native_rotation) noexcept {
    // OpenTTD Airport::GetRotatedTileFromOffset / RotateAirportMovingData:
    //   N (0): (u', v') = (+u, +v) -> Unreal Yaw   0 deg
    //   E (2): (u', v') = (+v, -u) -> Unreal Yaw 270 deg (-90 deg)
    //   S (4): (u', v') = (-u, -v) -> Unreal Yaw 180 deg
    //   W (6): (u', v') = (-v, +u) -> Unreal Yaw  90 deg
    switch (native_rotation & 0x07u) {
        case 0u: return 0.0f;
        case 2u: return 270.0f;
        case 4u: return 180.0f;
        case 6u: return 90.0f;
        default: {
            const float raw = 360.0f - static_cast<float>(native_rotation & 0x07u) * 45.0f;
            return raw >= 360.0f ? raw - 360.0f : raw;
        }
    }
}

TileSpan2D FacilityModels::ComputePlacedAirportTiles(
    TileSpan2D unrotated_tiles,
    uint8_t native_rotation) noexcept {
    const uint8_t sx = std::max<uint8_t>(unrotated_tiles.size_x, 1u);
    const uint8_t sy = std::max<uint8_t>(unrotated_tiles.size_y, 1u);
    if (DoesAirportRotationSwapDimensions(native_rotation)) {
        return {sy, sx};
    }
    return {sx, sy};
}

TileSpan2D FacilityModels::ResolveAirportUnrotatedTiles(const AirportPlacementInput& input) noexcept {
    if (input.catalog_size_x > 0u && input.catalog_size_y > 0u) {
        return {input.catalog_size_x, input.catalog_size_y};
    }

    const TileSpan2D vanilla = VanillaAirportUnrotatedTiles(input.native_airport_type);
    if (vanilla.size_x > 0u && vanilla.size_y > 0u) {
        return vanilla;
    }

    const int32_t obs_w_i = std::max<int32_t>(1, input.observed.max_tile_x - input.observed.min_tile_x + 1);
    const int32_t obs_h_i = std::max<int32_t>(1, input.observed.max_tile_y - input.observed.min_tile_y + 1);
    const uint8_t obs_w = static_cast<uint8_t>(std::min<int32_t>(obs_w_i, 255));
    const uint8_t obs_h = static_cast<uint8_t>(std::min<int32_t>(obs_h_i, 255));
    if (DoesAirportRotationSwapDimensions(input.native_rotation)) {
        return {obs_h, obs_w};
    }
    return {obs_w, obs_h};
}

AirportArchetype FacilityModels::SelectAirportArchetype(
    uint8_t native_airport_type,
    TileSpan2D unrotated_tiles) noexcept {
    const uint8_t sx = std::max<uint8_t>(unrotated_tiles.size_x, 1u);
    const uint8_t sy = std::max<uint8_t>(unrotated_tiles.size_y, 1u);

    // OpenTTD AT_OILRIG (9) is a 1x1 offshore oil rig station/industry facility,
    // distinct from the urban AT_HELIPORT (2) tower pad.
    if (native_airport_type == kOpenTtdAirportOilrig && sx <= 3u && sy <= 3u) {
        return AirportArchetype::OilRig;
    }

    if (sx <= 1u && sy <= 1u) {
        return AirportArchetype::Heliport;
    }

    // Respect semantic vanilla OpenTTD airport types when the authoritative
    // footprint is compatible; fall through to footprint-driven selection if
    // a NewGRF overrode a vanilla slot with a different class of footprint.
    switch (native_airport_type) {
        case kOpenTtdAirportHeliport:
            if (sx <= 2u && sy <= 2u) return AirportArchetype::Helidepot;
            break;
        case kOpenTtdAirportHelidepot:
            if (sx <= 2u && sy <= 2u) return AirportArchetype::Helidepot;
            if (sy <= 2u && sx <= 5u) return AirportArchetype::Helistation;
            break;
        case kOpenTtdAirportHelistation:
            if (sy <= 2u && sx >= 3u && sx <= 5u) return AirportArchetype::Helistation;
            if (sx <= 2u && sy <= 2u) return AirportArchetype::Helidepot;
            break;
        case kOpenTtdAirportSmall:
        case kOpenTtdAirportCommuter:
            if (sx <= 5u && sy <= 5u) return AirportArchetype::SmallAirfield;
            break;
        case kOpenTtdAirportLarge:
        case kOpenTtdAirportMetropolitan:
            if (sx >= 5u && sy >= 5u && sx <= 6u && sy <= 6u) return AirportArchetype::CityAirport;
            break;
        case kOpenTtdAirportInternational:
            if (sx >= 6u && sy >= 6u && sx <= 8u && sy <= 8u) return AirportArchetype::InternationalHub;
            break;
        case kOpenTtdAirportIntercontinental:
            if (sx >= 8u && sy >= 8u) return AirportArchetype::IntercontinentalHub;
            break;
        default:
            break;
    }

    // Generic / NewGRF footprint-driven fallback selection.
    if (sx <= 2u && sy <= 2u) return AirportArchetype::Helidepot;
    if (sy <= 2u && sx <= 5u) return AirportArchetype::Helistation;
    if (sx >= 8u && sy >= 9u) return AirportArchetype::IntercontinentalHub;
    if (sx >= 7u && sy >= 7u) return AirportArchetype::InternationalHub;
    if (sx >= 6u && sy >= 5u) return AirportArchetype::CityAirport;
    return AirportArchetype::SmallAirfield;
}

Vec3f FacilityModels::ComputeAirportInstanceScale(
    AirportArchetype archetype,
    TileSpan2D unrotated_tiles,
    float tile_size_cm) noexcept {
    const float safe_tile = tile_size_cm > 1.0f ? tile_size_cm : kReferenceTileSizeCm;
    const float tile_ratio = safe_tile / kReferenceTileSizeCm;

    // OpenTTD AT_OILRIG has a 1x1 AirportSpec helipad tile, while the authored
    // offshore oil-rig industry structure spans 2x3 tiles. Keep native world scale
    // rather than shrinking the 2x3 rig structure down to 1x1.
    if (archetype == AirportArchetype::OilRig) {
        return {tile_ratio, tile_ratio, tile_ratio};
    }

    const AirportArchetypeSpec spec = GetAirportArchetypeSpec(archetype);
    const float target_x = static_cast<float>(std::max<uint8_t>(unrotated_tiles.size_x, 1u));
    const float target_y = static_cast<float>(std::max<uint8_t>(unrotated_tiles.size_y, 1u));
    const float fit_x = target_x / static_cast<float>(spec.ref_size_x);
    const float fit_y = target_y / static_cast<float>(spec.ref_size_y);

    // Uniform XY scaling preserves architectural proportions (circular helipads,
    // towers, terminals) and guarantees the model never overflows the native footprint.
    const float uniform_fit = std::min(fit_x, fit_y);
    const float xy_scale = uniform_fit * tile_ratio;
    const float z_scale = std::clamp(uniform_fit, 0.75f, 1.30f) * tile_ratio;
    return {xy_scale, xy_scale, z_scale};
}

AirportPlacement FacilityModels::ComputeAirportPlacement(const AirportPlacementInput& input) noexcept {
    AirportPlacement out{};
    out.unrotated_tiles = ResolveAirportUnrotatedTiles(input);
    out.placed_tiles = ComputePlacedAirportTiles(out.unrotated_tiles, input.native_rotation);
    out.archetype = SelectAirportArchetype(input.native_airport_type, out.unrotated_tiles);
    out.yaw_deg = AirportRotationToUnrealYawDeg(input.native_rotation);
    out.scale = ComputeAirportInstanceScale(out.archetype, out.unrotated_tiles, input.tile_size_cm);

    const int32_t obs_min_x = std::min(input.observed.min_tile_x, input.observed.max_tile_x);
    const int32_t obs_max_x = std::max(input.observed.min_tile_x, input.observed.max_tile_x);
    const int32_t obs_min_y = std::min(input.observed.min_tile_y, input.observed.max_tile_y);
    const int32_t obs_max_y = std::max(input.observed.min_tile_y, input.observed.max_tile_y);
    const int32_t obs_w = obs_max_x - obs_min_x + 1;
    const int32_t obs_h = obs_max_y - obs_min_y + 1;

    // Anchor tile is OpenTTD's northernmost (min_x, min_y) corner of the airport
    // TileArea. When a chunk boundary clips part of the airport, accept
    // station->xy as anchor only if it tightly encloses every observed airport tile
    // (rejecting unrelated tiles on multi-facility joined stations).
    int32_t anchor_x = obs_min_x;
    int32_t anchor_y = obs_min_y;
    const bool possibly_clipped =
        obs_w < static_cast<int32_t>(out.placed_tiles.size_x) ||
        obs_h < static_cast<int32_t>(out.placed_tiles.size_y);
    if (possibly_clipped && input.has_station_entity_tile) {
        const int32_t ex = input.station_entity_tile_x;
        const int32_t ey = input.station_entity_tile_y;
        const bool encloses_observed =
            ex <= obs_min_x && obs_max_x < ex + static_cast<int32_t>(out.placed_tiles.size_x) &&
            ey <= obs_min_y && obs_max_y < ey + static_cast<int32_t>(out.placed_tiles.size_y);
        if (encloses_observed) {
            anchor_x = ex;
            anchor_y = ey;
        }
    }

    const float safe_tile = input.tile_size_cm > 1.0f ? input.tile_size_cm : kReferenceTileSizeCm;
    out.anchor_tile_x = anchor_x;
    out.anchor_tile_y = anchor_y;
    if (out.archetype == AirportArchetype::OilRig) {
        // Keep placed_tiles = {1, 1} to honestly reflect AirportSpec (AT_OILRIG),
        // while centering the 2x3 offshore rig mesh so its (0,0) helipad aligns
        // directly over anchor_tile (anchor_x, anchor_y).
        out.yaw_deg = 0.0f;
        out.world_center = {
            (static_cast<float>(anchor_x) + static_cast<float>(kOilRigIndustryTiles.size_x) * 0.5f) * safe_tile,
            (static_cast<float>(anchor_y) + static_cast<float>(kOilRigIndustryTiles.size_y) * 0.5f) * safe_tile,
            input.observed.ground_z_cm,
        };
    } else {
        out.world_center = {
            (static_cast<float>(anchor_x) + static_cast<float>(out.placed_tiles.size_x) * 0.5f) * safe_tile,
            (static_cast<float>(anchor_y) + static_cast<float>(out.placed_tiles.size_y) * 0.5f) * safe_tile,
            input.observed.ground_z_cm,
        };
    }
    return out;
}

OilRigPlacement FacilityModels::BuildOilRigPlacementFromAnchor(
    int32_t anchor_tile_x,
    int32_t anchor_tile_y,
    float ground_z_cm,
    float tile_size_cm,
    float height_step_cm) noexcept {
    const float safe_tile = tile_size_cm > 1.0f ? tile_size_cm : kReferenceTileSizeCm;
    const float safe_height = height_step_cm > 1.0f ? height_step_cm : kReferenceHeightStepCm;
    const float tile_ratio = safe_tile / kReferenceTileSizeCm;
    const float height_ratio = safe_height / kReferenceHeightStepCm;
    const float helipad_delta_z_cm =
        (safe_height / kOpenTtdPixelsPerHeightStep) * static_cast<float>(kOpenTtdOilRigDeltaZPixels);

    OilRigPlacement out{};
    out.anchor_tile_x = anchor_tile_x;
    out.anchor_tile_y = anchor_tile_y;
    out.helipad_tiles = kOilRigHelipadTiles;
    out.structure_tiles = kOilRigIndustryTiles;
    out.world_center = {
        (static_cast<float>(anchor_tile_x) + static_cast<float>(kOilRigIndustryTiles.size_x) * 0.5f) * safe_tile,
        (static_cast<float>(anchor_tile_y) + static_cast<float>(kOilRigIndustryTiles.size_y) * 0.5f) * safe_tile,
        ground_z_cm,
    };
    out.helipad_world_center = {
        (static_cast<float>(anchor_tile_x) + 0.5f) * safe_tile,
        (static_cast<float>(anchor_tile_y) + 0.5f) * safe_tile,
        ground_z_cm + helipad_delta_z_cm,
    };
    out.yaw_deg = 0.0f;
    out.scale = {tile_ratio, tile_ratio, height_ratio};
    return out;
}

std::vector<OilRigPlacement> FacilityModels::CollectOilRigPlacements(
    const std::vector<OilRigIndustryInput>& industries,
    const std::vector<OilRigStationInput>& stations) {
    std::vector<OilRigPlacement> results;
    results.reserve(industries.size() + stations.size());

    auto has_anchor = [&](int32_t ax, int32_t ay) noexcept {
        for (const OilRigPlacement& existing : results) {
            if (existing.anchor_tile_x == ax && existing.anchor_tile_y == ay) {
                return true;
            }
        }
        return false;
    };

    auto encloses_oilrig_footprint = [](int32_t ax, int32_t ay, int32_t min_x, int32_t max_x, int32_t min_y, int32_t max_y) noexcept {
        return ax <= min_x && max_x < ax + static_cast<int32_t>(kOilRigIndustryTiles.size_x) &&
               ay <= min_y && max_y < ay + static_cast<int32_t>(kOilRigIndustryTiles.size_y);
    };

    // 1. Resolve every observed IT_OIL_RIG industry to its true (0,0) anchor tile,
    //    preferring the authoritative industry->location.tile entity anchor (even when
    //    chunk clipping hides tile (0,0) or other rows/columns), then any enclosing
    //    StationType::Oilrig tile, and finally observed tile min bounds.
    for (const OilRigIndustryInput& ind : industries) {
        const int32_t min_x = std::min(ind.observed.min_tile_x, ind.observed.max_tile_x);
        const int32_t max_x = std::max(ind.observed.min_tile_x, ind.observed.max_tile_x);
        const int32_t min_y = std::min(ind.observed.min_tile_y, ind.observed.max_tile_y);
        const int32_t max_y = std::max(ind.observed.min_tile_y, ind.observed.max_tile_y);

        int32_t anchor_x = min_x;
        int32_t anchor_y = min_y;
        bool resolved = false;

        if (ind.has_industry_entity_anchor &&
            encloses_oilrig_footprint(ind.industry_entity_tile_x, ind.industry_entity_tile_y, min_x, max_x, min_y, max_y)) {
            anchor_x = ind.industry_entity_tile_x;
            anchor_y = ind.industry_entity_tile_y;
            resolved = true;
        }
        if (!resolved) {
            for (const OilRigStationInput& st : stations) {
                if (encloses_oilrig_footprint(st.tile_x, st.tile_y, min_x, max_x, min_y, max_y)) {
                    anchor_x = st.tile_x;
                    anchor_y = st.tile_y;
                    resolved = true;
                    break;
                }
            }
        }

        if (!has_anchor(anchor_x, anchor_y)) {
            results.push_back(BuildOilRigPlacementFromAnchor(
                anchor_x, anchor_y, ind.observed.ground_z_cm, ind.tile_size_cm, ind.height_step_cm));
        }
    }

    // 2. Emit any StationType::Oilrig / AT_OILRIG whose five surrounding IT_OIL_RIG
    //    industry tiles were clipped out of the loaded chunk snapshot, deduplicating
    //    against already-placed industry anchors.
    for (const OilRigStationInput& st : stations) {
        if (!has_anchor(st.tile_x, st.tile_y)) {
            results.push_back(BuildOilRigPlacementFromAnchor(
                st.tile_x, st.tile_y, st.ground_z_cm, st.tile_size_cm, st.height_step_cm));
        }
    }

    return results;
}

bool FacilityModels::IsDockLandTileSlope(uint8_t slope) noexcept {
    // OpenTTD CmdBuildDock accepts only the four inclined coastal slopes.
    // The adjacent water tile of a dock always has SLOPE_FLAT (0x00).
    return slope == kSlopeSw || slope == kSlopeSe || slope == kSlopeNw || slope == kSlopeNe;
}

TileOffset2D FacilityModels::DockDirectionTileOffset(uint8_t diag_direction) noexcept {
    // Matches OpenTTD _tileoffs_by_diagdir in src/map.cpp.
    switch (diag_direction & 0x03u) {
        case 0u: return {-1, 0}; // DiagDirection::NE (-X)
        case 1u: return {0, 1};  // DiagDirection::SE (+Y)
        case 2u: return {1, 0};  // DiagDirection::SW (+X)
        case 3u: return {0, -1}; // DiagDirection::NW (-Y)
        default: return {1, 0};
    }
}

float FacilityModels::DockDirectionToUnrealYawDeg(uint8_t diag_direction) noexcept {
    // Dock mesh is authored with landward abutment in -X and waterward pier in +X.
    // Rotating local +X by Unreal Z-yaw to match OpenTTD _tileoffs_by_diagdir:
    //   NE (0) -> (-1,  0) => 180 deg
    //   SE (1) -> ( 0, +1) =>  90 deg
    //   SW (2) -> (+1,  0) =>   0 deg
    //   NW (3) -> ( 0, -1) => 270 deg
    switch (diag_direction & 0x03u) {
        case 0u: return 180.0f;
        case 1u: return 90.0f;
        case 2u: return 0.0f;
        case 3u: return 270.0f;
        default: return 0.0f;
    }
}

DockPlacement FacilityModels::ComputeDockPlacement(const DockPlacementInput& input) noexcept {
    DockPlacement out{};
    if (!IsDockLandTileSlope(input.slope)) {
        out.should_render = false;
        return out;
    }

    const uint8_t dir = input.native_direction & 0x03u;
    const TileOffset2D water_offs = DockDirectionTileOffset(dir);
    const uint8_t min_corner = std::min(
        std::min(input.corner_north_height, input.corner_east_height),
        std::min(input.corner_south_height, input.corner_west_height));

    const float safe_tile = input.tile_size_cm > 1.0f ? input.tile_size_cm : kReferenceTileSizeCm;
    const float safe_height = input.height_step_cm > 1.0f ? input.height_step_cm : kReferenceHeightStepCm;

    out.should_render = true;
    out.diag_direction = dir;
    out.water_tile_x = input.tile_x + water_offs.dx;
    out.water_tile_y = input.tile_y + water_offs.dy;
    out.world_origin = {
        (static_cast<float>(input.tile_x) + 0.5f) * safe_tile,
        (static_cast<float>(input.tile_y) + 0.5f) * safe_tile,
        static_cast<float>(min_corner) * safe_height,
    };
    out.yaw_deg = DockDirectionToUnrealYawDeg(dir);
    out.scale = {
        safe_tile / kReferenceTileSizeCm,
        safe_tile / kReferenceTileSizeCm,
        safe_height / kReferenceHeightStepCm,
    };
    return out;
}

MeshData FacilityModels::BuildDockMesh() {
    MeshData m;
    const Vec3f stone_wall{0.48f, 0.46f, 0.42f};
    const Vec3f stone_cap{0.58f, 0.56f, 0.52f};
    const Vec3f pier_timber{0.44f, 0.34f, 0.23f};
    const Vec3f curb_col{0.25f, 0.27f, 0.29f};
    const Vec3f piling_col{0.26f, 0.22f, 0.17f};
    const Vec3f warehouse_wall{0.68f, 0.44f, 0.28f};
    const Vec3f roof_slate{0.28f, 0.32f, 0.38f};
    const Vec3f steel_blue{0.24f, 0.34f, 0.44f};
    const Vec3f crane_yellow{0.86f, 0.64f, 0.16f};
    const Vec3f cargo_wood{0.64f, 0.48f, 0.26f};
    const Vec3f beacon_red{0.88f, 0.20f, 0.16f};

    // Anchored at the sloped land tile center (0, 0) at water-level Z = 0.
    // Land tile occupies x in [-800, +800] (rising from z = 0 at x = +800 to z = 200 at x = -800).
    // Adjacent water tile occupies x in [+800, +2400] at z = 0.

    // 1. Landward masonry seawall & quay platform sitting solidly into the sloped bank.
    AppendBoxMinMax(m, {-760.0f, -600.0f, 0.0f}, {160.0f, 600.0f, 212.0f}, stone_wall);
    AppendBoxMinMax(m, {-770.0f, -616.0f, 212.0f}, {176.0f, 616.0f, 232.0f}, stone_cap);

    // 2. Stepped stone transition from bank platform down to the pier deck across shoreline.
    AppendBoxMinMax(m, {160.0f, -520.0f, 0.0f}, {480.0f, 520.0f, 152.0f}, stone_wall);
    AppendBoxMinMax(m, {480.0f, -480.0f, 0.0f}, {820.0f, 480.0f, 96.0f}, stone_wall);

    // 3. Quayside cargo warehouse on the upper bank platform (x < 0).
    AppendBoxMinMax(m, {-680.0f, -380.0f, 232.0f}, {-140.0f, 380.0f, 462.0f}, warehouse_wall);
    AppendGableRoof(m, {-410.0f, 0.0f, 462.0f}, 590.0f, 810.0f, 128.0f, false, roof_slate, warehouse_wall);
    // Loading bay doors facing the pier (+X)
    AppendBoxMinMax(m, {-144.0f, -240.0f, 232.0f}, {-126.0f, -60.0f, 396.0f}, curb_col);
    AppendBoxMinMax(m, {-144.0f, 60.0f, 232.0f}, {-126.0f, 240.0f, 396.0f}, curb_col);
    // Stacked cargo crates on the bank apron
    AppendBoxMinMax(m, {-60.0f, -460.0f, 232.0f}, {100.0f, -310.0f, 336.0f}, cargo_wood);
    AppendBoxMinMax(m, {-40.0f, -290.0f, 232.0f}, {95.0f, -170.0f, 310.0f}, ShadeColor(cargo_wood, 0.88f));

    // 4. Waterward pier deck projecting cleanly across the water tile (x in [+780, +2180]).
    AppendBoxMinMax(m, {780.0f, -440.0f, 52.0f}, {2180.0f, 440.0f, 96.0f}, pier_timber);
    // Heavy side curbs and end bumper
    AppendBoxMinMax(m, {780.0f, -456.0f, 96.0f}, {2200.0f, -408.0f, 124.0f}, curb_col);
    AppendBoxMinMax(m, {780.0f, 408.0f, 96.0f}, {2200.0f, 456.0f, 124.0f}, curb_col);
    AppendBoxMinMax(m, {2156.0f, -456.0f, 96.0f}, {2204.0f, 456.0f, 124.0f}, curb_col);

    // 5. Pilings descending below water level (z = -55) so the pier is anchored in water.
    for (float px : {940.0f, 1340.0f, 1740.0f, 2100.0f}) {
        for (float py : {-380.0f, 0.0f, 380.0f}) {
            AppendCylinderZ(m, {px, py, -55.0f}, 34.0f, 30.0f, 115.0f, 8, piling_col);
        }
    }

    // 6. Mooring bollards along both berthing flanks.
    for (float bx : {1020.0f, 1520.0f, 2020.0f}) {
        for (float by : {-426.0f, 426.0f}) {
            AppendCylinderZ(m, {bx, by, 124.0f}, 24.0f, 28.0f, 52.0f, 8, curb_col);
        }
    }

    // 7. Quayside cargo jib crane on the waterward pier.
    AppendBoxMinMax(m, {1400.0f, 80.0f, 96.0f}, {1620.0f, 300.0f, 210.0f}, steel_blue);
    AppendCylinderZ(m, {1510.0f, 190.0f, 210.0f}, 42.0f, 36.0f, 240.0f, 10, crane_yellow);
    AppendBoxMinMax(m, {1410.0f, 110.0f, 340.0f}, {1610.0f, 270.0f, 455.0f}, crane_yellow);
    AppendBoxMinMax(m, {1460.0f, 160.0f, 455.0f}, {1980.0f, 220.0f, 500.0f}, crane_yellow);
    // Hoist cable and suspended cargo block near berth side
    AppendBoxMinMax(m, {1920.0f, 182.0f, 215.0f}, {1936.0f, 198.0f, 455.0f}, curb_col);
    AppendBoxMinMax(m, {1884.0f, 146.0f, 155.0f}, {1972.0f, 234.0f, 215.0f}, cargo_wood);

    // 8. Pierhead harbor beacon post.
    AppendCylinderZ(m, {2120.0f, -340.0f, 124.0f}, 18.0f, 14.0f, 180.0f, 8, steel_blue);
    AppendCylinderZ(m, {2120.0f, -340.0f, 304.0f}, 24.0f, 20.0f, 44.0f, 8, beacon_red);
    return m;
}

MeshData FacilityModels::BuildShipDepotMesh() {
    MeshData m;
    const Vec3f pontoon_concrete{0.52f, 0.51f, 0.48f};
    const Vec3f pontoon_timber{0.38f, 0.28f, 0.18f};
    const Vec3f piling_col{0.24f, 0.20f, 0.15f};
    const Vec3f steel_frame{0.22f, 0.28f, 0.36f};
    const Vec3f roof_iron{0.58f, 0.26f, 0.18f};
    const Vec3f skylight_col{0.62f, 0.78f, 0.90f};
    const Vec3f hazard_yellow{0.92f, 0.74f, 0.14f};
    const Vec3f hazard_dark{0.16f, 0.18f, 0.20f};

    // Single-tile floating drydock/boathouse module along X ([-760..+760] x [-660..+660]).
    // Two adjacent instances along the ship depot axis form a continuous 2-tile covered drydock
    // with an unobstructed central water channel (|Y| <= 460 cm) for vessels.

    // Twin floating side pontoons + fender walkways.
    AppendBoxMinMax(m, {-760.0f, -660.0f, 0.0f}, {760.0f, -480.0f, 88.0f}, pontoon_concrete);
    AppendBoxMinMax(m, {-760.0f,  480.0f, 0.0f}, {760.0f,  660.0f, 88.0f}, pontoon_concrete);
    AppendBoxMinMax(m, {-750.0f, -490.0f, 76.0f}, {750.0f, -456.0f, 106.0f}, pontoon_timber);
    AppendBoxMinMax(m, {-750.0f,  456.0f, 76.0f}, {750.0f,  490.0f, 106.0f}, pontoon_timber);

    // Anchoring underwater pilings beneath both pontoons.
    for (float px : {-640.0f, -210.0f, 210.0f, 640.0f}) {
        AppendBoxMinMax(m, {px - 28.0f, -610.0f, -55.0f}, {px + 28.0f, -540.0f, 0.0f}, piling_col);
        AppendBoxMinMax(m, {px - 28.0f,  540.0f, -55.0f}, {px + 28.0f,  610.0f, 0.0f}, piling_col);
    }

    // Steel portal columns and overhead gantry beams spanning the open slipway.
    for (float px : {-620.0f, 0.0f, 620.0f}) {
        AppendBoxMinMax(m, {px - 26.0f, -620.0f, 88.0f}, {px + 26.0f, -540.0f, 410.0f}, steel_frame);
        AppendBoxMinMax(m, {px - 26.0f,  540.0f, 88.0f}, {px + 26.0f,  620.0f, 410.0f}, steel_frame);
        AppendBoxMinMax(m, {px - 22.0f, -620.0f, 382.0f}, {px + 22.0f,  620.0f, 418.0f}, steel_frame);
    }

    // Corrugated harbor boathouse roof & skylight clerestory ridge.
    AppendGableRoof(m, {0.0f, 0.0f, 418.0f}, 1520.0f, 1280.0f, 145.0f, true, roof_iron, steel_frame);
    AppendBoxMinMax(m, {-520.0f, -90.0f, 548.0f}, {520.0f, 90.0f, 588.0f}, skylight_col);

    // High-contrast slipway entrance bumper markers on both open ends so orientation reads from all angles.
    for (float ex : {-730.0f, 730.0f}) {
        AppendBoxMinMax(m, {ex - 24.0f, -640.0f, 88.0f}, {ex + 24.0f, -490.0f, 146.0f}, hazard_yellow);
        AppendBoxMinMax(m, {ex - 24.0f,  490.0f, 88.0f}, {ex + 24.0f,  640.0f, 146.0f}, hazard_yellow);
        AppendBoxMinMax(m, {ex - 26.0f, -642.0f, 146.0f}, {ex + 26.0f, -488.0f, 168.0f}, hazard_dark);
        AppendBoxMinMax(m, {ex - 26.0f,  488.0f, 146.0f}, {ex + 26.0f,  642.0f, 168.0f}, hazard_dark);
    }
    return m;
}

MeshData FacilityModels::BuildAirportMesh(AirportArchetype archetype, MeshData* ground) {
    switch (archetype) {
        case AirportArchetype::SmallAirfield:       return BuildSmallAirfieldMesh(ground);
        case AirportArchetype::CityAirport:         return BuildCityAirportMesh(ground);
        case AirportArchetype::InternationalHub:    return BuildInternationalHubMesh(ground);
        case AirportArchetype::IntercontinentalHub: return BuildIntercontinentalHubMesh(ground);
        case AirportArchetype::Heliport:            return BuildHeliportMesh(ground);
        case AirportArchetype::Helidepot:           return BuildHelidepotMesh(ground);
        case AirportArchetype::Helistation:         return BuildHelistationMesh(ground);
        case AirportArchetype::OilRig:              return BuildOilRigMesh();
        default:                                    return BuildSmallAirfieldMesh(ground);
    }
}

FacilityBounds FacilityModels::ComputeBounds(const MeshData& mesh) noexcept {
    FacilityBounds bounds{};
    if (mesh.positions.empty()) {
        return bounds;
    }

    bounds.min_point = {
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
    };
    bounds.max_point = {
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
    };

    for (const Vec3f& p : mesh.positions) {
        bounds.min_point.x = std::min(bounds.min_point.x, p.x);
        bounds.min_point.y = std::min(bounds.min_point.y, p.y);
        bounds.min_point.z = std::min(bounds.min_point.z, p.z);
        bounds.max_point.x = std::max(bounds.max_point.x, p.x);
        bounds.max_point.y = std::max(bounds.max_point.y, p.y);
        bounds.max_point.z = std::max(bounds.max_point.z, p.z);
    }
    return bounds;
}

}  // namespace ttd3d::presentation
