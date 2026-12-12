#include "presentation_3d/TownBuildingModels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace ttd3d::presentation {

namespace {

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

    // Subtle directional value contrast keeps planar facades crisp without fake lighting hacks.
    const Vec3f col_top = ShadeColor(color, 1.03f);
    const Vec3f col_bot = ShadeColor(color, 0.86f);
    const Vec3f col_x = ShadeColor(color, 0.96f);

    // +Z (top) and -Z (bottom)
    AppendQuadUE5(mesh, p001, p011, p111, p101, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {0.0f, uy}, {ux, uy}, {ux, 0.0f}, col_top);
    AppendQuadUE5(mesh, p000, p100, p110, p010, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {ux, 0.0f}, {ux, uy}, {0.0f, uy}, col_bot);
    // +X and -X
    AppendQuadUE5(mesh, p100, p101, p111, p110, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, uz}, {uy, uz}, {uy, 0.0f}, col_x);
    AppendQuadUE5(mesh, p000, p010, p011, p001, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {uy, 0.0f}, {uy, uz}, {0.0f, uz}, col_x);
    // +Y and -Y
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
    int segments,
    const Vec3f& color) {
    const float step = (2.0f * kPi) / static_cast<float>(segments);
    const float v_h = height / 200.0f;
    const float circ = (2.0f * kPi * std::max(radius_bottom, radius_top)) / 200.0f;
    const Vec3f c_bot{base_center.x, base_center.y, base_center.z};
    const Vec3f c_top{base_center.x, base_center.y, base_center.z + height};

    for (int i = 0; i < segments; ++i) {
        const float a0 = static_cast<float>(i) * step;
        const float a1 = static_cast<float>(i + 1) * step;
        const float c0 = std::cos(a0);
        const float s0 = std::sin(a0);
        const float c1 = std::cos(a1);
        const float s1 = std::sin(a1);

        const Vec3f b0{base_center.x + c0 * radius_bottom, base_center.y + s0 * radius_bottom, base_center.z};
        const Vec3f b1{base_center.x + c1 * radius_bottom, base_center.y + s1 * radius_bottom, base_center.z};
        const Vec3f t1{base_center.x + c1 * radius_top, base_center.y + s1 * radius_top, base_center.z + height};
        const Vec3f t0{base_center.x + c0 * radius_top, base_center.y + s0 * radius_top, base_center.z + height};

        const float mx = (c0 + c1) * 0.5f;
        const float my = (s0 + s1) * 0.5f;
        const float dr = radius_bottom - radius_top;
        const Vec3f n = Vec3f{mx * height, my * height, dr}.Normalized();

        const float u0 = (static_cast<float>(i) / static_cast<float>(segments)) * circ;
        const float u1 = (static_cast<float>(i + 1) / static_cast<float>(segments)) * circ;

        AppendQuadUE5(mesh, b0, b1, t1, t0, n, {u0, 0.0f}, {u1, 0.0f}, {u1, v_h}, {u0, v_h}, color);

        if (radius_top > 0.5f) {
            AppendTriUE5(mesh, c_top, t1, t0, {0.0f, 0.0f, 1.0f}, {0.5f, 0.5f}, {u1, 0.0f}, {u0, 0.0f}, ShadeColor(color, 1.04f));
        }
        if (radius_bottom > 0.5f) {
            AppendTriUE5(mesh, c_bot, b0, b1, {0.0f, 0.0f, -1.0f}, {0.5f, 0.5f}, {u0, 0.0f}, {u1, 0.0f}, ShadeColor(color, 0.85f));
        }
    }
}

/// Gable roof with ridge running along the X axis, plus soffit underside,
/// separate gable-wall color, and optional ridge cap.
void AppendGableRoofX(
    MeshData& mesh,
    const Vec3f& base_center,
    float length_x,
    float width_y,
    float peak_height,
    const Vec3f& roof_color,
    const Vec3f& gable_wall_color,
    const Vec3f& trim_color,
    bool add_ridge_cap = true) {
    const float hx = length_x * 0.5f;
    const float hy = width_y * 0.5f;

    const Vec3f fl{base_center.x - hx, base_center.y - hy, base_center.z};
    const Vec3f fr{base_center.x + hx, base_center.y - hy, base_center.z};
    const Vec3f br{base_center.x + hx, base_center.y + hy, base_center.z};
    const Vec3f bl{base_center.x - hx, base_center.y + hy, base_center.z};
    const Vec3f p0{base_center.x - hx, base_center.y, base_center.z + peak_height};
    const Vec3f p1{base_center.x + hx, base_center.y, base_center.z + peak_height};

    const float ux = length_x / 200.0f;
    const float uy = width_y / 200.0f;
    const float vz = peak_height / 200.0f;
    const float slope_v = std::sqrt(hy * hy + peak_height * peak_height) / 200.0f;

    const Vec3f n_neg_y = Vec3f{0.0f, -peak_height, hy}.Normalized();
    const Vec3f n_pos_y = Vec3f{0.0f, peak_height, hy}.Normalized();

    // Slopes
    AppendQuadUE5(mesh, fl, fr, p1, p0, n_neg_y, {0.0f, 0.0f}, {ux, 0.0f}, {ux, slope_v}, {0.0f, slope_v}, ShadeColor(roof_color, 0.96f));
    AppendQuadUE5(mesh, br, bl, p0, p1, n_pos_y, {0.0f, 0.0f}, {ux, 0.0f}, {ux, slope_v}, {0.0f, slope_v}, roof_color);
    // Underside soffit closes overhanging eaves cleanly
    AppendQuadUE5(mesh, fl, bl, br, fr, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {0.0f, uy}, {ux, uy}, {ux, 0.0f}, ShadeColor(trim_color, 0.85f));
    // Gables (-X and +X)
    AppendTriUE5(mesh, bl, fl, p0, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {uy, 0.0f}, {uy * 0.5f, vz}, gable_wall_color);
    AppendTriUE5(mesh, fr, br, p1, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {uy, 0.0f}, {uy * 0.5f, vz}, gable_wall_color);

    // Eaves fascia boards along -Y and +Y
    AppendBox(mesh, {base_center.x, base_center.y - hy + 5.0f, base_center.z - 5.0f}, {length_x, 12.0f, 14.0f}, trim_color);
    AppendBox(mesh, {base_center.x, base_center.y + hy - 5.0f, base_center.z - 5.0f}, {length_x, 12.0f, 14.0f}, trim_color);

    if (add_ridge_cap) {
        AppendBox(mesh, {base_center.x, base_center.y, base_center.z + peak_height + 4.0f}, {length_x + 8.0f, 22.0f, 14.0f}, ShadeColor(roof_color, 0.84f));
    }
}

/// Gable roof with ridge running along the Y axis (used for cross-gables and porticos).
void AppendGableRoofY(
    MeshData& mesh,
    const Vec3f& base_center,
    float width_x,
    float length_y,
    float peak_height,
    const Vec3f& roof_color,
    const Vec3f& gable_wall_color,
    const Vec3f& trim_color,
    bool add_ridge_cap = true) {
    const float hx = width_x * 0.5f;
    const float hy = length_y * 0.5f;

    const Vec3f fl{base_center.x - hx, base_center.y - hy, base_center.z};
    const Vec3f fr{base_center.x + hx, base_center.y - hy, base_center.z};
    const Vec3f br{base_center.x + hx, base_center.y + hy, base_center.z};
    const Vec3f bl{base_center.x - hx, base_center.y + hy, base_center.z};
    const Vec3f p0{base_center.x, base_center.y - hy, base_center.z + peak_height};
    const Vec3f p1{base_center.x, base_center.y + hy, base_center.z + peak_height};

    const float ux = width_x / 200.0f;
    const float uy = length_y / 200.0f;
    const float vz = peak_height / 200.0f;
    const float slope_v = std::sqrt(hx * hx + peak_height * peak_height) / 200.0f;

    const Vec3f n_neg_x = Vec3f{-peak_height, 0.0f, hx}.Normalized();
    const Vec3f n_pos_x = Vec3f{peak_height, 0.0f, hx}.Normalized();

    // Slopes (-X and +X)
    AppendQuadUE5(mesh, bl, fl, p0, p1, n_neg_x, {0.0f, 0.0f}, {uy, 0.0f}, {uy, slope_v}, {0.0f, slope_v}, ShadeColor(roof_color, 0.96f));
    AppendQuadUE5(mesh, fr, br, p1, p0, n_pos_x, {0.0f, 0.0f}, {uy, 0.0f}, {uy, slope_v}, {0.0f, slope_v}, roof_color);
    // Soffit underside
    AppendQuadUE5(mesh, fl, bl, br, fr, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {0.0f, uy}, {ux, uy}, {ux, 0.0f}, ShadeColor(trim_color, 0.85f));
    // Gables (-Y and +Y)
    AppendTriUE5(mesh, fl, fr, p0, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f}, {ux, 0.0f}, {ux * 0.5f, vz}, gable_wall_color);
    AppendTriUE5(mesh, br, bl, p1, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {ux, 0.0f}, {ux * 0.5f, vz}, gable_wall_color);

    // Eaves fascia boards along -X and +X
    AppendBox(mesh, {base_center.x - hx + 5.0f, base_center.y, base_center.z - 5.0f}, {12.0f, length_y, 14.0f}, trim_color);
    AppendBox(mesh, {base_center.x + hx - 5.0f, base_center.y, base_center.z - 5.0f}, {12.0f, length_y, 14.0f}, trim_color);

    if (add_ridge_cap) {
        AppendBox(mesh, {base_center.x, base_center.y, base_center.z + peak_height + 4.0f}, {22.0f, length_y + 8.0f, 14.0f}, ShadeColor(roof_color, 0.84f));
    }
}

/// 4-sided truncated pyramid frustum used for mansard roofs, hip roofs, and pyramid spires.
void AppendHipFrustum(
    MeshData& mesh,
    const Vec3f& base_center,
    float base_x,
    float base_y,
    float top_x,
    float top_y,
    float height,
    const Vec3f& color) {
    const float hbx = base_x * 0.5f;
    const float hby = base_y * 0.5f;
    const float htx = top_x * 0.5f;
    const float hty = top_y * 0.5f;
    const float z0 = base_center.z;
    const float z1 = base_center.z + height;

    const Vec3f b00{base_center.x - hbx, base_center.y - hby, z0};
    const Vec3f b10{base_center.x + hbx, base_center.y - hby, z0};
    const Vec3f b11{base_center.x + hbx, base_center.y + hby, z0};
    const Vec3f b01{base_center.x - hbx, base_center.y + hby, z0};

    const Vec3f t00{base_center.x - htx, base_center.y - hty, z1};
    const Vec3f t10{base_center.x + htx, base_center.y - hty, z1};
    const Vec3f t11{base_center.x + htx, base_center.y + hty, z1};
    const Vec3f t01{base_center.x - htx, base_center.y + hty, z1};

    const float dx = hbx - htx;
    const float dy = hby - hty;

    const Vec3f n_neg_y = Vec3f{0.0f, -height, dy}.Normalized();
    const Vec3f n_pos_y = Vec3f{0.0f, height, dy}.Normalized();
    const Vec3f n_neg_x = Vec3f{-height, 0.0f, dx}.Normalized();
    const Vec3f n_pos_x = Vec3f{height, 0.0f, dx}.Normalized();

    const float ux = base_x / 200.0f;
    const float uy = base_y / 200.0f;
    const float sy = std::sqrt(dy * dy + height * height) / 200.0f;
    const float sx = std::sqrt(dx * dx + height * height) / 200.0f;

    AppendQuadUE5(mesh, b00, b10, t10, t00, n_neg_y, {0.0f, 0.0f}, {ux, 0.0f}, {ux, sy}, {0.0f, sy}, ShadeColor(color, 0.94f));
    AppendQuadUE5(mesh, b11, b01, t01, t11, n_pos_y, {0.0f, 0.0f}, {ux, 0.0f}, {ux, sy}, {0.0f, sy}, color);
    AppendQuadUE5(mesh, b01, b00, t00, t01, n_neg_x, {0.0f, 0.0f}, {uy, 0.0f}, {uy, sx}, {0.0f, sx}, ShadeColor(color, 0.97f));
    AppendQuadUE5(mesh, b10, b11, t11, t10, n_pos_x, {0.0f, 0.0f}, {uy, 0.0f}, {uy, sx}, {0.0f, sx}, ShadeColor(color, 0.97f));

    // Underside base cap
    AppendQuadUE5(mesh, b00, b01, b11, b10, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {0.0f, uy}, {ux, uy}, {ux, 0.0f}, ShadeColor(color, 0.80f));
    if (top_x > 1.0f && top_y > 1.0f) {
        const float tux = top_x / 200.0f;
        const float tuy = top_y / 200.0f;
        AppendQuadUE5(mesh, t00, t01, t11, t10, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {0.0f, tuy}, {tux, tuy}, {tux, 0.0f}, ShadeColor(color, 1.04f));
    }
}

/// Sloped mono-pitch canopy/awning attached to a wall plane and projecting outward.
void AppendSlopedAwningY(
    MeshData& mesh,
    float x_min,
    float x_max,
    float y_wall,
    float projection,
    float outward_y,
    float z_wall_top,
    float z_front_top,
    float thickness,
    const Vec3f& color) {
    const float y_out = y_wall + outward_y * projection;
    const float y0 = std::min(y_wall, y_out);
    const float y1 = std::max(y_wall, y_out);
    const float z_y0_top = (outward_y > 0.0f) ? z_wall_top : z_front_top;
    const float z_y1_top = (outward_y > 0.0f) ? z_front_top : z_wall_top;
    const float z_y0_bot = z_y0_top - thickness;
    const float z_y1_bot = z_y1_top - thickness;

    const Vec3f t00{x_min, y0, z_y0_top};
    const Vec3f t10{x_max, y0, z_y0_top};
    const Vec3f t11{x_max, y1, z_y1_top};
    const Vec3f t01{x_min, y1, z_y1_top};

    const Vec3f b00{x_min, y0, z_y0_bot};
    const Vec3f b10{x_max, y0, z_y0_bot};
    const Vec3f b11{x_max, y1, z_y1_bot};
    const Vec3f b01{x_min, y1, z_y1_bot};

    const float drop = z_wall_top - z_front_top;
    const Vec3f n_top = Vec3f{0.0f, outward_y * drop, projection}.Normalized();
    const Vec3f n_bot = Vec3f{0.0f, -outward_y * drop, -projection}.Normalized();
    const float ux = (x_max - x_min) / 200.0f;
    const float sv = std::sqrt(projection * projection + drop * drop) / 200.0f;

    AppendQuadUE5(mesh, t00, t01, t11, t10, n_top, {0.0f, 0.0f}, {0.0f, sv}, {ux, sv}, {ux, 0.0f}, color);
    AppendQuadUE5(mesh, b00, b10, b11, b01, n_bot, {0.0f, 0.0f}, {ux, 0.0f}, {ux, sv}, {0.0f, sv}, ShadeColor(color, 0.78f));
    // Front edge and back edge
    AppendQuadUE5(mesh, b01, b11, t11, t01, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {ux, 0.0f}, {ux, 0.2f}, {0.0f, 0.2f}, ShadeColor(color, 0.90f));
    AppendQuadUE5(mesh, b00, t00, t10, b10, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.2f}, {ux, 0.2f}, {ux, 0.0f}, ShadeColor(color, 0.90f));
    // Side cheeks
    AppendQuadUE5(mesh, b00, b01, t01, t00, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {sv, 0.0f}, {sv, 0.2f}, {0.0f, 0.2f}, ShadeColor(color, 0.88f));
    AppendQuadUE5(mesh, b10, t10, t11, b11, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.2f}, {sv, 0.2f}, {sv, 0.0f}, ShadeColor(color, 0.88f));
}

void AppendSlopedAwningX(
    MeshData& mesh,
    float y_min,
    float y_max,
    float x_wall,
    float projection,
    float outward_x,
    float z_wall_top,
    float z_front_top,
    float thickness,
    const Vec3f& color) {
    const float x_out = x_wall + outward_x * projection;
    const float x0 = std::min(x_wall, x_out);
    const float x1 = std::max(x_wall, x_out);
    const float z_x0_top = (outward_x > 0.0f) ? z_wall_top : z_front_top;
    const float z_x1_top = (outward_x > 0.0f) ? z_front_top : z_wall_top;
    const float z_x0_bot = z_x0_top - thickness;
    const float z_x1_bot = z_x1_top - thickness;

    const Vec3f t00{x0, y_min, z_x0_top};
    const Vec3f t10{x1, y_min, z_x1_top};
    const Vec3f t11{x1, y_max, z_x1_top};
    const Vec3f t01{x0, y_max, z_x0_top};

    const Vec3f b00{x0, y_min, z_x0_bot};
    const Vec3f b10{x1, y_min, z_x1_bot};
    const Vec3f b11{x1, y_max, z_x1_bot};
    const Vec3f b01{x0, y_max, z_x0_bot};

    const float drop = z_wall_top - z_front_top;
    const Vec3f n_top = Vec3f{outward_x * drop, 0.0f, projection}.Normalized();
    const Vec3f n_bot = Vec3f{-outward_x * drop, 0.0f, -projection}.Normalized();
    const float uy = (y_max - y_min) / 200.0f;
    const float sv = std::sqrt(projection * projection + drop * drop) / 200.0f;

    AppendQuadUE5(mesh, t00, t01, t11, t10, n_top, {0.0f, 0.0f}, {0.0f, uy}, {sv, uy}, {sv, 0.0f}, color);
    AppendQuadUE5(mesh, b00, b10, b11, b01, n_bot, {0.0f, 0.0f}, {sv, 0.0f}, {sv, uy}, {0.0f, uy}, ShadeColor(color, 0.78f));
    AppendQuadUE5(mesh, b10, b11, t11, t10, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {uy, 0.0f}, {uy, 0.2f}, {0.0f, 0.2f}, ShadeColor(color, 0.90f));
    AppendQuadUE5(mesh, b00, t00, t01, b01, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.2f}, {uy, 0.2f}, {uy, 0.0f}, ShadeColor(color, 0.90f));
    AppendQuadUE5(mesh, b00, b10, t10, t00, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f}, {sv, 0.0f}, {sv, 0.2f}, {0.0f, 0.2f}, ShadeColor(color, 0.88f));
    AppendQuadUE5(mesh, b01, t01, t11, b11, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.2f}, {sv, 0.2f}, {sv, 0.0f}, ShadeColor(color, 0.88f));
}

struct WindowOptions {
    Vec3f frame_color{0.91f, 0.90f, 0.86f};
    Vec3f glass_color{0.16f, 0.28f, 0.40f};
    Vec3f sill_color{0.84f, 0.82f, 0.76f};
    Vec3f shutter_color{0.22f, 0.34f, 0.26f};
    bool add_lintel = true;
    bool add_shutters = false;
    bool add_transom_bar = true;
};

/// Architectural recessed facade window with outer frame, recessed glazing,
/// central mullion, transom bar, projecting stone sill, optional lintel & shutters.
void AppendArchitecturalWindow(
    MeshData& mesh,
    float x,
    float y,
    float z,
    float width,
    float height,
    bool on_x_facade,
    float outward,
    const WindowOptions& opt) {
    const auto Offset = [on_x_facade, outward](float cx, float cy, float cz, float along, float depth_out, float dz) -> Vec3f {
        return {
            cx + (on_x_facade ? outward * depth_out : along),
            cy + (on_x_facade ? along : outward * depth_out),
            cz + dz,
        };
    };
    const auto Size = [on_x_facade](float along, float depth, float vertical) -> Vec3f {
        return on_x_facade ? Vec3f{depth, along, vertical} : Vec3f{along, depth, vertical};
    };

    const float bar = std::clamp(width * 0.11f, 7.0f, 12.0f);
    const float frame_depth = 14.0f;

    // Left & right jambs
    for (float side : {-1.0f, 1.0f}) {
        AppendBox(mesh, Offset(x, y, z, side * (width * 0.5f - bar * 0.5f), frame_depth * 0.45f, 0.0f),
            Size(bar, frame_depth, height), opt.frame_color);
        AppendBox(mesh, Offset(x, y, z, 0.0f, frame_depth * 0.45f, side * (height * 0.5f - bar * 0.5f)),
            Size(width, frame_depth, bar), opt.frame_color);
    }

    // Recessed glazing pane
    AppendBox(mesh, Offset(x, y, z, 0.0f, 3.0f, 0.0f),
        Size(std::max(width - bar * 1.8f, 10.0f), 6.0f, std::max(height - bar * 1.8f, 10.0f)), opt.glass_color);

    // Central vertical mullion & optional horizontal sash transom bar
    const float mullion_w = std::clamp(bar * 0.65f, 5.0f, 8.0f);
    AppendBox(mesh, Offset(x, y, z, 0.0f, 7.0f, 0.0f),
        Size(mullion_w, 8.0f, std::max(height - bar * 1.5f, 8.0f)), opt.frame_color);
    if (opt.add_transom_bar) {
        AppendBox(mesh, Offset(x, y, z, 0.0f, 7.0f, height * 0.10f),
            Size(std::max(width - bar * 1.5f, 8.0f), 8.0f, mullion_w), opt.frame_color);
    }

    // Projecting stone sill
    AppendBox(mesh, Offset(x, y, z, 0.0f, 13.0f, -height * 0.5f - 6.0f),
        Size(width + 22.0f, 26.0f, 14.0f), opt.sill_color);

    // Optional projecting stone lintel
    if (opt.add_lintel) {
        AppendBox(mesh, Offset(x, y, z, 0.0f, 11.0f, height * 0.5f + 8.0f),
            Size(width + 24.0f, 22.0f, 18.0f), opt.sill_color);
    }

    // Optional timber shutters flanking the window
    if (opt.add_shutters) {
        const float shutter_w = std::clamp(width * 0.30f, 20.0f, 36.0f);
        for (float side : {-1.0f, 1.0f}) {
            AppendBox(mesh, Offset(x, y, z, side * (width * 0.5f + shutter_w * 0.5f + 2.0f), 6.0f, 0.0f),
                Size(shutter_w, 10.0f, height - 4.0f), opt.shutter_color);
        }
    }
}

void AppendDoorway(
    MeshData& mesh,
    float x,
    float y,
    float z_bottom,
    float width,
    float height,
    bool on_x_facade,
    float outward,
    const Vec3f& frame_color,
    const Vec3f& door_color,
    const Vec3f& glass_color,
    bool add_fanlight = true) {
    const auto Offset = [on_x_facade, outward](float cx, float cy, float cz, float along, float depth_out, float dz) -> Vec3f {
        return {
            cx + (on_x_facade ? outward * depth_out : along),
            cy + (on_x_facade ? along : outward * depth_out),
            cz + dz,
        };
    };
    const auto Size = [on_x_facade](float along, float depth, float vertical) -> Vec3f {
        return on_x_facade ? Vec3f{depth, along, vertical} : Vec3f{along, depth, vertical};
    };

    const float z_mid = z_bottom + height * 0.5f;
    const float jamb = 11.0f;
    for (float side : {-1.0f, 1.0f}) {
        AppendBox(mesh, Offset(x, y, z_mid, side * (width * 0.5f + jamb * 0.35f), 8.0f, 0.0f),
            Size(jamb, 18.0f, height), frame_color);
    }
    AppendBox(mesh, Offset(x, y, z_bottom + height + 9.0f, 0.0f, 12.0f, 0.0f),
        Size(width + jamb * 2.4f, 26.0f, 18.0f), frame_color);

    const float fanlight_h = add_fanlight ? height * 0.20f : 0.0f;
    const float leaf_h = height - fanlight_h;
    AppendBox(mesh, Offset(x, y, z_bottom + leaf_h * 0.5f, 0.0f, 3.0f, 0.0f),
        Size(width - 4.0f, 8.0f, leaf_h), door_color);
    // Subtle recessed door panels
    for (float side : {-1.0f, 1.0f}) {
        AppendBox(mesh, Offset(x, y, z_bottom + leaf_h * 0.52f, side * (width * 0.21f), 7.0f, 0.0f),
            Size(width * 0.28f, 4.0f, leaf_h * 0.62f), ShadeColor(door_color, 0.84f));
    }
    if (add_fanlight) {
        AppendBox(mesh, Offset(x, y, z_bottom + leaf_h + 3.0f, 0.0f, 8.0f, 0.0f),
            Size(width, 14.0f, 8.0f), frame_color);
        AppendBox(mesh, Offset(x, y, z_bottom + leaf_h + fanlight_h * 0.5f + 2.0f, 0.0f, 4.0f, 0.0f),
            Size(width - 10.0f, 6.0f, fanlight_h - 8.0f), glass_color);
    }
}

void AppendChimneyStack(
    MeshData& mesh,
    float x,
    float y,
    float z_base,
    float width_x,
    float depth_y,
    float height,
    const Vec3f& brick_color,
    const Vec3f& crown_color,
    int pot_count) {
    const float z_top = z_base + height;
    AppendBox(mesh, {x, y, z_base + height * 0.5f}, {width_x, depth_y, height}, brick_color);
    AppendBox(mesh, {x, y, z_top + 7.0f}, {width_x + 16.0f, depth_y + 16.0f, 14.0f}, crown_color);
    AppendBox(mesh, {x, y, z_top + 17.0f}, {width_x + 6.0f, depth_y + 6.0f, 8.0f}, ShadeColor(crown_color, 0.90f));

    const Vec3f pot_color{0.68f, 0.34f, 0.22f};
    if (pot_count <= 1) {
        AppendCylinderZ(mesh, {x, y, z_top + 21.0f}, 14.0f, 11.0f, 26.0f, 8, pot_color);
    } else {
        const float span = std::max(width_x * 0.44f, 26.0f);
        for (int i = 0; i < pot_count; ++i) {
            const float t = (pot_count == 1) ? 0.0f : (static_cast<float>(i) / static_cast<float>(pot_count - 1) - 0.5f);
            AppendCylinderZ(mesh, {x + t * span, y, z_top + 21.0f}, 12.0f, 9.5f, 26.0f, 8, pot_color);
        }
    }
}

void AppendDormerY(
    MeshData& mesh,
    float x,
    float y_front,
    float z_base,
    float width_x,
    float depth_y,
    float wall_h,
    float roof_h,
    float outward_y,
    const Vec3f& wall_color,
    const Vec3f& roof_color,
    const Vec3f& trim_color,
    const Vec3f& glass_color) {
    const float y_center = y_front - outward_y * (depth_y * 0.5f);
    AppendBox(mesh, {x, y_center, z_base + wall_h * 0.5f}, {width_x, depth_y, wall_h}, wall_color);
    AppendGableRoofY(mesh, {x, y_center, z_base + wall_h}, width_x + 22.0f, depth_y + 20.0f, roof_h, roof_color, wall_color, trim_color, true);
    WindowOptions win_opt{};
    win_opt.frame_color = trim_color;
    win_opt.glass_color = glass_color;
    win_opt.sill_color = trim_color;
    win_opt.add_lintel = false;
    win_opt.add_transom_bar = false;
    AppendArchitecturalWindow(mesh, x, y_front, z_base + wall_h * 0.50f, width_x * 0.64f, wall_h * 0.66f, false, outward_y, win_opt);
}

void AppendBalconyY(
    MeshData& mesh,
    float x,
    float y_wall,
    float z_floor,
    float width_x,
    float depth_y,
    float outward_y,
    const Vec3f& slab_color,
    const Vec3f& rail_color) {
    const float y_center = y_wall + outward_y * (depth_y * 0.5f);
    const float y_front = y_wall + outward_y * depth_y;

    // Molded cantilevered stone balcony floor + underside corbel brackets
    AppendBox(mesh, {x, y_center, z_floor}, {width_x, depth_y, 18.0f}, slab_color);
    for (float side : {-0.38f, 0.38f}) {
        AppendBox(mesh, {x + side * width_x, y_wall + outward_y * (depth_y * 0.32f), z_floor - 16.0f},
            {20.0f, depth_y * 0.58f, 18.0f}, ShadeColor(slab_color, 0.88f));
    }

    // Wrought-iron top rail, bottom rail, corner posts, and balusters
    const float rail_h = 56.0f;
    const float z_rail_top = z_floor + 9.0f + rail_h;
    const float z_rail_bot = z_floor + 16.0f;
    AppendBox(mesh, {x, y_front - outward_y * 5.0f, z_rail_top}, {width_x - 4.0f, 8.0f, 7.0f}, rail_color);
    AppendBox(mesh, {x, y_front - outward_y * 5.0f, z_rail_bot}, {width_x - 4.0f, 6.0f, 6.0f}, rail_color);

    for (float side : {-1.0f, 1.0f}) {
        const float sx = x + side * (width_x * 0.5f - 6.0f);
        AppendBox(mesh, {sx, y_center, z_rail_top}, {8.0f, depth_y - 4.0f, 7.0f}, rail_color);
        AppendBox(mesh, {sx, y_center, z_rail_bot}, {6.0f, depth_y - 4.0f, 6.0f}, rail_color);
        AppendBox(mesh, {sx, y_front - outward_y * 5.0f, z_floor + 9.0f + rail_h * 0.5f}, {9.0f, 9.0f, rail_h}, rail_color);
    }

    const int balusters = 5;
    for (int i = 1; i < balusters; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(balusters) - 0.5f;
        AppendBox(mesh, {x + t * (width_x - 24.0f), y_front - outward_y * 5.0f, z_floor + 9.0f + rail_h * 0.5f},
            {5.0f, 5.0f, rail_h - 6.0f}, rail_color);
    }
}

}  // namespace

TownBuildingArchetype TownBuildingModels::SelectArchetypeForNativeHouseId(uint32_t native_house_id) noexcept {
    // Authoritative OpenTTD 16.0-RC2 vanilla house spec table (src/table/town_land.h, IDs 0..109).
    // Church and stadium flags are dispatched separately by the world actor before calling this.
    switch (native_house_id) {
        // Detached homes / cottages / small residential houses
        case 25u: case 26u: case 37u: case 38u:
        case 46u: case 47u: case 56u: case 57u: case 84u:
        case 79u: case 80u: case 81u:
        case 93u: case 94u: case 96u: case 97u: case 99u: case 100u:
        case 102u: case 103u: case 108u: case 109u:
            return TownBuildingArchetype::DetachedHome;

        // Town houses / old row houses / terraced residential blocks
        case 6u: case 24u:
        case 48u: case 49u: case 62u: case 63u:
        case 78u:
        case 92u: case 95u:
            return TownBuildingArchetype::Terrace;

        // Hotels / theaters / stately historic buildings / civic landmarks
        case 3u: case 7u: case 8u: case 9u: case 10u: case 11u: case 12u: case 31u:
        case 60u: case 61u: case 66u: case 67u: case 68u: case 69u:
        case 83u:
        case 91u: case 107u:
            return TownBuildingArchetype::Manor;

        // Shops & offices / cinemas / warehouses / shopping malls
        case 14u: case 15u: case 16u: case 18u: case 29u: case 30u: case 39u:
        case 40u: case 41u: case 42u: case 43u:
        case 58u: case 59u: case 64u: case 65u: case 70u: case 71u:
        case 104u: case 105u:
            return TownBuildingArchetype::Shop;

        // Walk-up flats / multi-storey residential apartment blocks
        case 2u: case 27u:
        case 44u: case 45u:
        case 82u: case 85u: case 86u: case 89u:
            return TownBuildingArchetype::WalkUpApartment;

        // Office blocks / modern commercial buildings
        case 0u: case 1u: case 4u: case 5u: case 13u: case 17u: case 19u:
        case 20u: case 21u: case 22u: case 23u: case 28u:
        case 32u: case 33u: case 34u: case 35u: case 36u:
        case 50u: case 51u: case 52u: case 53u: case 54u: case 55u:
        case 72u: case 73u: case 74u: case 75u: case 76u: case 77u:
        case 87u: case 88u: case 90u:
        case 98u: case 101u: case 106u:
            return TownBuildingArchetype::GlazedLowRiseCommercial;

        default:
            return static_cast<TownBuildingArchetype>(native_house_id % kTownBuildingArchetypeCount);
    }
}

NativeTownVisualKind TownBuildingModels::SelectNativeTownVisualKind(
    uint32_t native_house_id,
    bool is_stadium,
    bool is_church) noexcept {
    if (is_stadium) {
        return NativeTownVisualKind::Stadium;
    }
    if (is_church) {
        return NativeTownVisualKind::Church;
    }
    if (native_house_id == 9u || native_house_id == 107u) {
        return NativeTownVisualKind::Statue;
    }
    if (native_house_id == 10u) {
        return NativeTownVisualKind::Fountain;
    }
    if (native_house_id == 11u || native_house_id == 12u) {
        return NativeTownVisualKind::Park;
    }
    switch (native_house_id) {
        // Tall / large / modern office towers (OpenTTD town_land.h IDs 0..109).
        // Shorter office blocks (1, 13, 19) remain on GlazedLowRiseCommercial.
        case 0u:
        case 4u: case 5u:
        case 17u:
        case 28u:
        case 36u:
        case 50u: case 51u: case 52u: case 53u: case 54u: case 55u:
        case 72u: case 73u: case 74u: case 75u: case 76u: case 77u:
        case 87u: case 88u: case 90u:
        case 98u: case 101u: case 106u:
            return NativeTownVisualKind::OfficeTower;

        // High-rise residential flats (pop 80..120). Lower-density flats (2, 82)
        // remain on WalkUpApartment.
        case 27u:
        case 44u: case 45u:
        case 85u: case 86u: case 89u:
            return NativeTownVisualKind::TallFlats;

        default:
            return NativeTownVisualKind::Building;
    }
}

uint8_t TownBuildingModels::ComputeNativeTileVariant2Bit(
    uint32_t tile_x,
    uint32_t tile_y) noexcept {
    // Matches OpenTTD's TileHash2Bit(tile_x * TILE_SIZE, tile_y * TILE_SIZE)
    // in src/tile_map.h where TILE_SIZE == 16.
    const uint32_t hash = (tile_x ^ (tile_x >> 2u) ^ tile_y) - (tile_y >> 2u);
    return static_cast<uint8_t>(hash & 0x03u);
}

bool TownBuildingModels::HasVisibleBuildingGeometryAtStage(
    uint32_t native_house_id,
    uint8_t construction_stage,
    uint8_t tile_variant_2bit) noexcept {
    if (native_house_id >= 110u) {
        return true;
    }
    const uint8_t stage = construction_stage & 0x03u;
    const uint8_t variant = tile_variant_2bit & 0x03u;

    // Authoritative OpenTTD 16.0-RC2 _town_draw_tile_data[house_id << 4 | variant << 2 | stage]
    // (third_party/openttd/src/table/town_land.h): stages where building.sprite == 0x0.
    // Variant-dependent absent-sprite cases:
    if (native_house_id == 26u) {
        // HOUSES_1 (0x1A): variant 0 has building.sprite == 0x0 at stages 0 and 1;
        // variants 1..3 have visible building sprites at all stages.
        return !(variant == 0u && stage <= 1u);
    }
    if (native_house_id == 27u) {
        // FLATS_1 (0x1B): variants 0 and 1 have building.sprite == 0x0 at stage 0;
        // variants 2 and 3 have visible building sprites at all stages.
        return !(variant <= 1u && stage == 0u);
    }

    // Variant-independent absent-sprite cases (building.sprite == 0x0 across all 4 variants):
    if (native_house_id == 43u) {
        // SHOPPING_MALL_1 SE continuation tile (0x2B): ground-only at all stages 0..3.
        return false;
    }
    if (stage == 0u) {
        switch (native_house_id) {
            case 9u: case 10u: case 11u: case 12u:
            case 20u: case 21u: case 22u: case 23u:
            case 25u: case 29u: case 31u:
            case 32u: case 33u: case 34u: case 35u:
            case 36u: case 37u: case 38u: case 39u:
            case 41u: case 42u:
            case 58u: case 59u: case 60u: case 61u:
            case 64u: case 65u: case 66u: case 67u: case 68u: case 69u:
            case 81u: case 83u:
            case 107u: case 109u:
                return false;
            default:
                return true;
        }
    }
    if (stage == 1u) {
        switch (native_house_id) {
            case 9u: case 10u:
            case 41u: case 42u:
                return false;
            default:
                return true;
        }
    }
    return true;
}

bool TownBuildingModels::HasVisibleBuildingGeometryAtStage(
    uint32_t native_house_id,
    uint8_t construction_stage) noexcept {
    return HasVisibleBuildingGeometryAtStage(native_house_id, construction_stage, 0u) ||
           HasVisibleBuildingGeometryAtStage(native_house_id, construction_stage, 1u) ||
           HasVisibleBuildingGeometryAtStage(native_house_id, construction_stage, 2u) ||
           HasVisibleBuildingGeometryAtStage(native_house_id, construction_stage, 3u);
}

float TownBuildingModels::ComputeLeveledFoundationZ(
    float z_north,
    float z_east,
    float z_south,
    float z_west) noexcept {
    return std::max({z_north, z_east, z_south, z_west});
}

TownSlopeFoundation TownBuildingModels::ComputeSlopeFoundation(
    uint8_t footprint_bits,
    float house_level_z,
    std::span<const TownFoundationTileCorners> tile_corners,
    float tile_size_cm) noexcept {
    const size_t tiles_x = (footprint_bits & 0x01u) != 0u ? 2u : 1u;
    const size_t tiles_y = (footprint_bits & 0x02u) != 0u ? 2u : 1u;
    if (tile_corners.size() != tiles_x * tiles_y || !std::isfinite(house_level_z)) return {};

    float min_z = std::numeric_limits<float>::max();
    float max_z = std::numeric_limits<float>::lowest();
    for (const TownFoundationTileCorners& tile : tile_corners) {
        for (const float z : tile.z) {
            if (!std::isfinite(z)) return {};
            min_z = std::min(min_z, z);
            max_z = std::max(max_z, z);
        }
    }
    // The authored house mesh is leveled from the root tile. If any
    // continuation terrain rises above that native level, a spanning skirt
    // would intersect it; suppress the skirt rather than moving the house.
    if (max_z > house_level_z) return {};
    if (house_level_z - min_z <= 1.0f) return {};

    constexpr float kHouseFootprintRatio = 0.78f;
    const float tile_size = std::isfinite(tile_size_cm) && tile_size_cm > 1e-3f
        ? tile_size_cm
        : kReferenceTileSizeCm;
    const float size_z = (house_level_z - min_z) + 20.0f;
    return {
        house_level_z - size_z * 0.5f,
        tile_size * static_cast<float>(tiles_x) * kHouseFootprintRatio,
        tile_size * static_cast<float>(tiles_y) * kHouseFootprintRatio,
        size_z,
        {0.46f, 0.44f, 0.40f},
    };
}

Vec3f TownBuildingModels::ComputeInstanceScale(
    uint8_t footprint_bits,
    uint8_t construction_stage,
    float tile_size_cm) noexcept {
    constexpr std::array<float, 4> kStageScales = {0.38f, 0.58f, 0.80f, 1.0f};
    const float footprint_x = (footprint_bits & 0x01u) != 0u ? 2.0f : 1.0f;
    const float footprint_y = (footprint_bits & 0x02u) != 0u ? 2.0f : 1.0f;
    const float stage_scale = kStageScales[construction_stage & 0x03u];
    const float tile_scale = (tile_size_cm > 1e-3f) ? (tile_size_cm / kReferenceTileSizeCm) : 1.0f;
    return {
        footprint_x * stage_scale * tile_scale,
        footprint_y * stage_scale * tile_scale,
        stage_scale * tile_scale,
    };
}

MeshData TownBuildingModels::BuildMesh(TownBuildingArchetype archetype) {
    switch (archetype) {
        case TownBuildingArchetype::DetachedHome:
            return BuildDetachedHomeMesh();
        case TownBuildingArchetype::Terrace:
            return BuildTerraceMesh();
        case TownBuildingArchetype::Manor:
            return BuildManorMesh();
        case TownBuildingArchetype::Shop:
            return BuildShopMesh();
        case TownBuildingArchetype::WalkUpApartment:
            return BuildWalkUpApartmentMesh();
        case TownBuildingArchetype::GlazedLowRiseCommercial:
            return BuildGlazedLowRiseCommercialMesh();
    }
    return BuildDetachedHomeMesh();
}

MeshData TownBuildingModels::BuildSnowCover(const MeshData& building_mesh) {
    MeshData snow;
    if (building_mesh.indices.size() < 3u || building_mesh.positions.empty() ||
        building_mesh.normals.size() != building_mesh.positions.size()) {
        return snow;
    }

    float min_z = std::numeric_limits<float>::max();
    float max_z = std::numeric_limits<float>::lowest();
    for (const Vec3f& position : building_mesh.positions) {
        min_z = std::min(min_z, position.z);
        max_z = std::max(max_z, position.z);
    }
    const float vertical_span = max_z - min_z;
    if (vertical_span <= 1e-3f) return snow;

    // OpenTTD's native snow flag identifies the tile's snow region. Model the
    // accumulation only on upper exposed surfaces; the small world-space lift
    // avoids z-fighting while preserving each archetype's roof silhouette.
    constexpr float kMinimumUpNormalZ = 0.34f;
    constexpr float kMinimumRelativeHeight = 0.40f;
    constexpr float kSnowSurfaceLift = 2.5f;
    const float minimum_surface_z = min_z + vertical_span * kMinimumRelativeHeight;
    const Vec3f snow_white{0.91f, 0.95f, 0.99f};

    for (size_t index = 0; index + 2u < building_mesh.indices.size(); index += 3u) {
        const uint32_t i0 = building_mesh.indices[index];
        const uint32_t i1 = building_mesh.indices[index + 1u];
        const uint32_t i2 = building_mesh.indices[index + 2u];
        if (i0 >= building_mesh.positions.size() || i1 >= building_mesh.positions.size() ||
            i2 >= building_mesh.positions.size()) {
            continue;
        }

        const Vec3f& p0 = building_mesh.positions[i0];
        const Vec3f& p1 = building_mesh.positions[i1];
        const Vec3f& p2 = building_mesh.positions[i2];
        const Vec3f normal = (building_mesh.normals[i0] + building_mesh.normals[i1] +
                              building_mesh.normals[i2]).Normalized();
        const float center_z = (p0.z + p1.z + p2.z) / 3.0f;
        if (normal.z < kMinimumUpNormalZ || center_z < minimum_surface_z) continue;

        Vec2f uv0{};
        Vec2f uv1{};
        Vec2f uv2{};
        if (building_mesh.uvs.size() == building_mesh.positions.size()) {
            uv0 = building_mesh.uvs[i0];
            uv1 = building_mesh.uvs[i1];
            uv2 = building_mesh.uvs[i2];
        }
        const Vec3f lift{0.0f, 0.0f, kSnowSurfaceLift};
        const float shade = 0.94f + 0.06f * std::clamp(normal.z, 0.0f, 1.0f);
        AppendTriUE5(snow, p0 + lift, p1 + lift, p2 + lift, normal, uv0, uv1, uv2,
                     ShadeColor(snow_white, shade));
    }

    return snow;
}

MeshData TownBuildingModels::BuildDetachedHomeMesh() {
    MeshData m;

    const Vec3f stone_plinth{0.50f, 0.48f, 0.44f};
    const Vec3f stucco{0.89f, 0.85f, 0.77f};
    const Vec3f trim_white{0.93f, 0.92f, 0.88f};
    const Vec3f timber{0.40f, 0.27f, 0.18f};
    const Vec3f terracotta{0.64f, 0.28f, 0.18f};
    const Vec3f lead_roof{0.34f, 0.37f, 0.40f};
    const Vec3f brick{0.62f, 0.30f, 0.22f};
    const Vec3f glass{0.17f, 0.30f, 0.42f};
    const Vec3f shutter_green{0.22f, 0.36f, 0.26f};
    const Vec3f door_oak{0.42f, 0.24f, 0.14f};

    // L-shaped dressed stone plinth strictly within the building footprint (Z = 0..28)
    AppendBoxMinMax(m, {-452.0f, -362.0f, 0.0f}, {372.0f, 162.0f, 28.0f}, stone_plinth);
    AppendBoxMinMax(m, {-452.0f, 150.0f, 0.0f}, {12.0f, 356.0f, 28.0f}, stone_plinth);
    // Side garden sunroom base (+X extension)
    AppendBoxMinMax(m, {355.0f, -190.0f, 0.0f}, {468.0f, 105.0f, 26.0f}, stone_plinth);

    // Main 2-storey L-shaped stucco walls (Z = 28..336)
    AppendBoxMinMax(m, {-440.0f, -350.0f, 28.0f}, {360.0f, 150.0f, 336.0f}, stucco);
    AppendBoxMinMax(m, {-440.0f, 140.0f, 28.0f}, {0.0f, 344.0f, 336.0f}, stucco);

    // Subtle timber belt beam & corner framing trims for cottage warmth
    AppendBoxMinMax(m, {-446.0f, -356.0f, 184.0f}, {366.0f, 156.0f, 198.0f}, timber);
    AppendBoxMinMax(m, {-446.0f, 146.0f, 184.0f}, {6.0f, 350.0f, 198.0f}, timber);

    // Side garden sunroom (+X) with wrap-around tall glazing and lean-to roof
    AppendBoxMinMax(m, {358.0f, -180.0f, 26.0f}, {458.0f, 95.0f, 82.0f}, stucco);
    AppendBoxMinMax(m, {360.0f, -172.0f, 82.0f}, {452.0f, 87.0f, 196.0f}, glass);
    for (float sy : {-176.0f, -90.0f, 0.0f, 91.0f}) {
        AppendBox(m, {454.0f, sy, 139.0f}, {12.0f, 12.0f, 118.0f}, trim_white);
    }
    AppendBoxMinMax(m, {356.0f, -184.0f, 194.0f}, {462.0f, 99.0f, 206.0f}, trim_white);
    AppendSlopedAwningX(m, -188.0f, 103.0f, 356.0f, 116.0f, 1.0f, 260.0f, 204.0f, 14.0f, terracotta);

    // Projecting front ground-floor bay window on the front cross-wing (+Y = 344..404)
    AppendBoxMinMax(m, {-336.0f, 340.0f, 0.0f}, {-104.0f, 404.0f, 70.0f}, stone_plinth);
    AppendBoxMinMax(m, {-330.0f, 342.0f, 70.0f}, {-110.0f, 398.0f, 182.0f}, glass);
    for (float bx : {-330.0f, -256.0f, -184.0f, -110.0f}) {
        AppendBox(m, {bx, 398.0f, 126.0f}, {12.0f, 12.0f, 116.0f}, trim_white);
    }
    AppendBoxMinMax(m, {-338.0f, 340.0f, 66.0f}, {-102.0f, 408.0f, 78.0f}, trim_white);
    AppendBoxMinMax(m, {-338.0f, 340.0f, 178.0f}, {-102.0f, 408.0f, 190.0f}, trim_white);
    AppendSlopedAwningY(m, -346.0f, -94.0f, 342.0f, 74.0f, 1.0f, 224.0f, 188.0f, 12.0f, lead_roof);

    // Recessed L-corner covered front porch (X = 56..270, Y = 150..312)
    AppendBoxMinMax(m, {56.0f, 150.0f, 0.0f}, {270.0f, 306.0f, 28.0f}, stone_plinth);
    AppendBoxMinMax(m, {104.0f, 306.0f, 0.0f}, {222.0f, 344.0f, 14.0f}, ShadeColor(stone_plinth, 1.06f));
    for (float px : {72.0f, 254.0f}) {
        AppendBox(m, {px, 288.0f, 114.0f}, {18.0f, 18.0f, 172.0f}, timber);
        AppendBox(m, {px, 288.0f, 36.0f}, {26.0f, 26.0f, 18.0f}, stone_plinth);
    }
    AppendBox(m, {163.0f, 288.0f, 198.0f}, {204.0f, 20.0f, 18.0f}, timber);
    AppendSlopedAwningY(m, 48.0f, 278.0f, 148.0f, 174.0f, 1.0f, 266.0f, 204.0f, 14.0f, terracotta);
    AppendDoorway(m, 163.0f, 150.0f, 28.0f, 84.0f, 154.0f, false, 1.0f, trim_white, door_oak, glass, true);

    // Framed sash windows on all four facades
    WindowOptions front_win{};
    front_win.frame_color = trim_white;
    front_win.glass_color = glass;
    front_win.sill_color = trim_white;
    front_win.shutter_color = shutter_green;
    front_win.add_lintel = false;
    front_win.add_shutters = true;

    WindowOptions plain_win = front_win;
    plain_win.add_shutters = false;

    // Front (+Y) upper windows
    AppendArchitecturalWindow(m, -220.0f, 344.0f, 262.0f, 96.0f, 92.0f, false, 1.0f, front_win);
    AppendArchitecturalWindow(m, 163.0f, 150.0f, 262.0f, 88.0f, 88.0f, false, 1.0f, front_win);

    // Rear (-Y) lower & upper windows
    for (float wx : {-285.0f, -40.0f, 205.0f}) {
        AppendArchitecturalWindow(m, wx, -350.0f, 118.0f, 84.0f, 92.0f, false, -1.0f, plain_win);
        AppendArchitecturalWindow(m, wx, -350.0f, 262.0f, 84.0f, 88.0f, false, -1.0f, plain_win);
    }

    // Left (-X) lower & upper windows
    for (float wy : {-175.0f, 130.0f}) {
        AppendArchitecturalWindow(m, -440.0f, wy, 118.0f, 84.0f, 92.0f, true, -1.0f, plain_win);
        AppendArchitecturalWindow(m, -440.0f, wy, 262.0f, 84.0f, 88.0f, true, -1.0f, plain_win);
    }
    // Right (+X) upper window above sunroom
    AppendArchitecturalWindow(m, 360.0f, -42.0f, 264.0f, 86.0f, 86.0f, true, 1.0f, plain_win);

    // Cross-gabled terracotta roof (main ridge along X + perpendicular cross-gable over front wing)
    AppendGableRoofX(m, {-40.0f, -100.0f, 336.0f}, 868.0f, 568.0f, 174.0f, terracotta, stucco, trim_white, true);
    AppendGableRoofY(m, {-220.0f, 128.0f, 336.0f}, 504.0f, 504.0f, 160.0f, terracotta, stucco, trim_white, true);

    // Front attic dormer on right half of the main roof slope
    AppendDormerY(m, 175.0f, 134.0f, 360.0f, 112.0f, 128.0f, 76.0f, 46.0f, 1.0f, stucco, terracotta, trim_white, glass);

    // Brick chimney stack with stepped crown & twin terracotta chimney pots (peaking ~548 cm)
    AppendChimneyStack(m, -310.0f, -180.0f, 336.0f, 76.0f, 68.0f, 164.0f, brick, stone_plinth, 2);

    return m;
}

MeshData TownBuildingModels::BuildTerraceMesh() {
    MeshData m;

    const Vec3f stone_plinth{0.54f, 0.52f, 0.48f};
    const Vec3f stone_trim{0.86f, 0.84f, 0.78f};
    const Vec3f slate_roof{0.24f, 0.27f, 0.33f};
    const Vec3f glass{0.15f, 0.27f, 0.39f};
    const Vec3f frame_white{0.92f, 0.91f, 0.87f};
    const Vec3f brick_chimney{0.58f, 0.27f, 0.21f};

    const std::array<Vec3f, 3> unit_bricks = {
        Vec3f{0.64f, 0.30f, 0.23f},
        Vec3f{0.69f, 0.36f, 0.25f},
        Vec3f{0.58f, 0.28f, 0.22f},
    };
    const std::array<Vec3f, 3> unit_doors = {
        Vec3f{0.20f, 0.31f, 0.44f},
        Vec3f{0.19f, 0.35f, 0.25f},
        Vec3f{0.44f, 0.19f, 0.21f},
    };

    // Continuous stone plinth across the 3-unit terraced row (X = -626..+626)
    AppendBoxMinMax(m, {-626.0f, -304.0f, 0.0f}, {626.0f, 322.0f, 34.0f}, stone_plinth);
    // Mid-floor stone string course & eaves cornice across entire front/rear facade
    AppendBoxMinMax(m, {-622.0f, -298.0f, 196.0f}, {622.0f, 318.0f, 212.0f}, stone_trim);
    AppendBoxMinMax(m, {-628.0f, -308.0f, 474.0f}, {628.0f, 328.0f, 492.0f}, stone_trim);

    WindowOptions sash_opt{};
    sash_opt.frame_color = frame_white;
    sash_opt.glass_color = glass;
    sash_opt.sill_color = stone_trim;
    sash_opt.add_lintel = true;
    sash_opt.add_transom_bar = true;

    const float unit_w = 410.0f;
    for (int u = 0; u < 3; ++u) {
        const float ux = static_cast<float>(u - 1) * unit_w;
        const Vec3f& brick = unit_bricks[static_cast<size_t>(u)];
        const Vec3f& door_col = unit_doors[static_cast<size_t>(u)];

        // Main 2.5-storey townhouse body
        AppendBox(m, {ux, 10.0f, 260.0f}, {unit_w, 600.0f, 452.0f}, brick);

        // Stepped stone stoop + recessed heritage door on left of each unit
        const float door_x = ux - 106.0f;
        AppendBoxMinMax(m, {door_x - 54.0f, 310.0f, 0.0f}, {door_x + 54.0f, 368.0f, 34.0f}, stone_plinth);
        AppendBoxMinMax(m, {door_x - 50.0f, 368.0f, 0.0f}, {door_x + 50.0f, 396.0f, 17.0f}, ShadeColor(stone_plinth, 1.06f));
        AppendDoorway(m, door_x, 310.0f, 34.0f, 76.0f, 146.0f, false, 1.0f, stone_trim, door_col, glass, true);

        // Projecting front ground-floor square bay window on right of each unit
        const float bay_x = ux + 86.0f;
        AppendBoxMinMax(m, {bay_x - 92.0f, 306.0f, 0.0f}, {bay_x + 92.0f, 390.0f, 74.0f}, stone_plinth);
        AppendBoxMinMax(m, {bay_x - 86.0f, 308.0f, 74.0f}, {bay_x + 86.0f, 384.0f, 184.0f}, glass);
        for (float mx : {-84.0f, -28.0f, 28.0f, 84.0f}) {
            AppendBox(m, {bay_x + mx, 384.0f, 129.0f}, {10.0f, 10.0f, 112.0f}, frame_white);
        }
        AppendBoxMinMax(m, {bay_x - 98.0f, 306.0f, 184.0f}, {bay_x + 98.0f, 398.0f, 206.0f}, stone_trim);

        // Front upper sash windows (2nd floor & 3rd floor)
        for (float wx : {ux - 102.0f, ux + 88.0f}) {
            AppendArchitecturalWindow(m, wx, 310.0f, 286.0f, 76.0f, 102.0f, false, 1.0f, sash_opt);
            AppendArchitecturalWindow(m, wx, 310.0f, 414.0f, 74.0f, 84.0f, false, 1.0f, sash_opt);
        }

        // Classic rear 2-storey kitchen outrigger extension (-Y = -444..-290)
        const float out_x = ux - 66.0f;
        AppendBoxMinMax(m, {out_x - 106.0f, -448.0f, 0.0f}, {out_x + 106.0f, -290.0f, 30.0f}, stone_plinth);
        AppendBoxMinMax(m, {out_x - 100.0f, -440.0f, 30.0f}, {out_x + 100.0f, -290.0f, 326.0f}, ShadeColor(brick, 0.94f));
        AppendSlopedAwningY(m, out_x - 108.0f, out_x + 108.0f, -290.0f, 160.0f, -1.0f, 368.0f, 322.0f, 14.0f, slate_roof);
        AppendArchitecturalWindow(m, out_x, -440.0f, 120.0f, 72.0f, 84.0f, false, -1.0f, sash_opt);
        AppendArchitecturalWindow(m, out_x, -440.0f, 252.0f, 70.0f, 80.0f, false, -1.0f, sash_opt);

        // Main rear wall windows next to outrigger
        AppendArchitecturalWindow(m, ux + 104.0f, -290.0f, 122.0f, 72.0f, 88.0f, false, -1.0f, sash_opt);
        AppendArchitecturalWindow(m, ux + 104.0f, -290.0f, 286.0f, 72.0f, 92.0f, false, -1.0f, sash_opt);
        AppendArchitecturalWindow(m, ux + 104.0f, -290.0f, 414.0f, 72.0f, 80.0f, false, -1.0f, sash_opt);
    }

    // End-of-terrace gable wall side windows (-X = -615, +X = +615)
    for (float side : {-1.0f, 1.0f}) {
        const float sx = side * 615.0f;
        AppendArchitecturalWindow(m, sx, 15.0f, 286.0f, 74.0f, 92.0f, true, side, sash_opt);
        AppendArchitecturalWindow(m, sx, 15.0f, 414.0f, 70.0f, 80.0f, true, side, sash_opt);
    }

    // Main slate pitched roof spanning all three units (X = -640..+640, eave Z = 488, peak Z = 638)
    AppendGableRoofX(m, {0.0f, 10.0f, 488.0f}, 1280.0f, 672.0f, 150.0f, slate_roof, unit_bricks[1], stone_trim, true);

    // Raised brick party-wall firebreak parapets with pale limestone coping between & at ends of units
    for (float px : {-614.0f, -205.0f, 205.0f, 614.0f}) {
        AppendGableRoofX(m, {px, 10.0f, 492.0f}, 24.0f, 650.0f, 166.0f, stone_trim, brick_chimney, stone_trim, false);
    }

    // Three front attic dormers aligned with each terraced unit
    for (int u = 0; u < 3; ++u) {
        const float ux = static_cast<float>(u - 1) * unit_w;
        AppendDormerY(m, ux, 272.0f, 514.0f, 114.0f, 134.0f, 72.0f, 42.0f, 1.0f, frame_white, slate_roof, stone_trim, glass);
    }

    // Two shared twin-flue brick chimney stacks straddling the inner party walls (peak ~676 cm)
    AppendChimneyStack(m, -205.0f, -45.0f, 520.0f, 74.0f, 62.0f, 108.0f, brick_chimney, stone_trim, 2);
    AppendChimneyStack(m, 205.0f, -45.0f, 520.0f, 74.0f, 62.0f, 108.0f, brick_chimney, stone_trim, 2);

    return m;
}

MeshData TownBuildingModels::BuildManorMesh() {
    MeshData m;

    const Vec3f plinth_stone{0.62f, 0.60f, 0.55f};
    const Vec3f sandstone{0.78f, 0.66f, 0.49f};
    const Vec3f limestone{0.90f, 0.87f, 0.80f};
    const Vec3f mansard_slate{0.23f, 0.26f, 0.32f};
    const Vec3f copper_green{0.28f, 0.50f, 0.43f};
    const Vec3f brass{0.84f, 0.69f, 0.26f};
    const Vec3f glass{0.15f, 0.27f, 0.40f};
    const Vec3f frame_cream{0.93f, 0.91f, 0.86f};
    const Vec3f door_dark_oak{0.28f, 0.17f, 0.11f};
    const Vec3f brick_chimney{0.64f, 0.34f, 0.24f};

    // Elevated rusticated limestone plinth + projecting center pavilion plinth (Z = 0..52)
    AppendBoxMinMax(m, {-566.0f, -408.0f, 0.0f}, {566.0f, 384.0f, 52.0f}, plinth_stone);
    AppendBoxMinMax(m, {-220.0f, -430.0f, 0.0f}, {220.0f, 412.0f, 52.0f}, plinth_stone);

    // Grand central entrance landing and stepped stone staircase (+Y = 412..526)
    AppendBoxMinMax(m, {-190.0f, 404.0f, 0.0f}, {190.0f, 490.0f, 52.0f}, plinth_stone);
    AppendBoxMinMax(m, {-168.0f, 488.0f, 0.0f}, {168.0f, 508.0f, 34.0f}, limestone);
    AppendBoxMinMax(m, {-168.0f, 508.0f, 0.0f}, {168.0f, 526.0f, 17.0f}, limestone);
    for (float side : {-1.0f, 1.0f}) {
        AppendBoxMinMax(m, {side * 168.0f - 14.0f, 488.0f, 0.0f}, {side * 168.0f + 14.0f, 526.0f, 56.0f}, limestone);
    }

    // Main 2-storey classical mansion body & projecting central pavilion (Z = 52..474)
    AppendBoxMinMax(m, {-550.0f, -394.0f, 52.0f}, {550.0f, 370.0f, 474.0f}, sandstone);
    AppendBoxMinMax(m, {-204.0f, -414.0f, 52.0f}, {204.0f, 396.0f, 474.0f}, ShadeColor(sandstone, 1.03f));

    // Alternating pale limestone corner quoins on all four main exterior corners
    for (int row = 0; row < 10; ++row) {
        const float qz = 74.0f + static_cast<float>(row) * 40.0f;
        const bool wide_x = (row % 2) == 0;
        const float qx_size = wide_x ? 46.0f : 30.0f;
        const float qy_size = wide_x ? 30.0f : 46.0f;
        for (float sx : {-1.0f, 1.0f}) {
            for (float sy : {-1.0f, 1.0f}) {
                const float cx = sx * (550.0f - qx_size * 0.5f + 6.0f);
                const float cy = (sy > 0.0f ? 370.0f : -394.0f) - sy * (qy_size * 0.5f - 6.0f);
                AppendBox(m, {cx, cy, qz}, {qx_size, qy_size, 32.0f}, limestone);
            }
        }
    }

    // Mid-level limestone belt course & bracketed classical eaves cornice
    AppendBoxMinMax(m, {-562.0f, -406.0f, 254.0f}, {562.0f, 382.0f, 272.0f}, limestone);
    AppendBoxMinMax(m, {-216.0f, -426.0f, 254.0f}, {216.0f, 408.0f, 272.0f}, limestone);
    AppendBoxMinMax(m, {-582.0f, -424.0f, 466.0f}, {582.0f, 400.0f, 492.0f}, limestone);
    for (int b = -5; b <= 5; ++b) {
        const float bx = static_cast<float>(b) * 102.0f;
        AppendBox(m, {bx, 384.0f, 456.0f}, {18.0f, 26.0f, 20.0f}, ShadeColor(limestone, 0.92f));
        AppendBox(m, {bx, -408.0f, 456.0f}, {18.0f, 26.0f, 20.0f}, ShadeColor(limestone, 0.92f));
    }

    // Classical 4-column front portico with triangular pediment (Y = 396..490)
    for (float col_x : {-152.0f, -56.0f, 56.0f, 152.0f}) {
        AppendBox(m, {col_x, 474.0f, 64.0f}, {38.0f, 38.0f, 24.0f}, limestone);
        AppendCylinderZ(m, {col_x, 474.0f, 76.0f}, 16.0f, 13.5f, 256.0f, 10, limestone);
        AppendBox(m, {col_x, 474.0f, 342.0f}, {42.0f, 42.0f, 20.0f}, limestone);
    }
    // Portico entablature & triangular classical pediment
    AppendBoxMinMax(m, {-184.0f, 392.0f, 352.0f}, {184.0f, 496.0f, 388.0f}, limestone);
    AppendGableRoofY(m, {0.0f, 444.0f, 388.0f}, 392.0f, 120.0f, 74.0f, mansard_slate, limestone, limestone, true);

    // Grand double-leaf entrance doorway behind portico
    AppendDoorway(m, 0.0f, 396.0f, 52.0f, 114.0f, 182.0f, false, 1.0f, limestone, door_dark_oak, glass, true);

    // Formal 5-bay symmetrical tall sash windows (front & rear) + 3-bay sides
    WindowOptions formal_win{};
    formal_win.frame_color = frame_cream;
    formal_win.glass_color = glass;
    formal_win.sill_color = limestone;
    formal_win.add_lintel = true;
    formal_win.add_transom_bar = true;

    for (float wx : {-430.0f, -285.0f, 285.0f, 430.0f}) {
        AppendArchitecturalWindow(m, wx, 370.0f, 156.0f, 82.0f, 128.0f, false, 1.0f, formal_win);
        AppendArchitecturalWindow(m, wx, 370.0f, 366.0f, 82.0f, 122.0f, false, 1.0f, formal_win);
        AppendArchitecturalWindow(m, wx, -394.0f, 156.0f, 82.0f, 128.0f, false, -1.0f, formal_win);
        AppendArchitecturalWindow(m, wx, -394.0f, 366.0f, 82.0f, 122.0f, false, -1.0f, formal_win);
    }
    // Center bay rear windows + upper front pavilion window
    AppendArchitecturalWindow(m, 0.0f, -414.0f, 156.0f, 92.0f, 132.0f, false, -1.0f, formal_win);
    AppendArchitecturalWindow(m, 0.0f, -414.0f, 366.0f, 92.0f, 124.0f, false, -1.0f, formal_win);
    AppendArchitecturalWindow(m, -108.0f, 396.0f, 366.0f, 68.0f, 112.0f, false, 1.0f, formal_win);
    AppendArchitecturalWindow(m, 108.0f, 396.0f, 366.0f, 68.0f, 112.0f, false, 1.0f, formal_win);

    for (float wy : {-242.0f, -12.0f, 218.0f}) {
        AppendArchitecturalWindow(m, -550.0f, wy, 156.0f, 80.0f, 126.0f, true, -1.0f, formal_win);
        AppendArchitecturalWindow(m, -550.0f, wy, 366.0f, 80.0f, 120.0f, true, -1.0f, formal_win);
        AppendArchitecturalWindow(m, 550.0f, wy, 156.0f, 80.0f, 126.0f, true, 1.0f, formal_win);
        AppendArchitecturalWindow(m, 550.0f, wy, 366.0f, 80.0f, 120.0f, true, 1.0f, formal_win);
    }

    // Two-tier 4-sided mansard slate roof (Z = 488..650) + pale limestone crest curb
    AppendHipFrustum(m, {0.0f, -12.0f, 488.0f}, 1152.0f, 832.0f, 910.0f, 610.0f, 124.0f, mansard_slate);
    AppendHipFrustum(m, {0.0f, -12.0f, 612.0f}, 910.0f, 610.0f, 700.0f, 410.0f, 38.0f, ShadeColor(mansard_slate, 0.92f));
    AppendBox(m, {0.0f, -12.0f, 650.0f}, {716.0f, 426.0f, 12.0f}, limestone);

    // Symmetrical mansard dormers on front & rear slopes
    for (float dx : {-335.0f, 0.0f, 335.0f}) {
        AppendDormerY(m, dx, 368.0f, 502.0f, 92.0f, 118.0f, 72.0f, 34.0f, 1.0f, limestone, mansard_slate, limestone, glass);
        AppendDormerY(m, dx, -392.0f, 502.0f, 92.0f, 118.0f, 72.0f, 34.0f, -1.0f, limestone, mansard_slate, limestone, glass);
    }

    // Central glazed cupola lantern with verdigris copper pyramid spire & brass finial (peak ~788 cm)
    AppendBox(m, {0.0f, -12.0f, 666.0f}, {204.0f, 204.0f, 32.0f}, limestone);
    AppendBox(m, {0.0f, -12.0f, 706.0f}, {152.0f, 152.0f, 54.0f}, glass);
    for (float sx : {-1.0f, 1.0f}) {
        for (float sy : {-1.0f, 1.0f}) {
            AppendBox(m, {sx * 76.0f, -12.0f + sy * 76.0f, 706.0f}, {22.0f, 22.0f, 58.0f}, limestone);
        }
    }
    AppendBox(m, {0.0f, -12.0f, 738.0f}, {192.0f, 192.0f, 14.0f}, limestone);
    AppendHipFrustum(m, {0.0f, -12.0f, 745.0f}, 186.0f, 186.0f, 12.0f, 12.0f, 34.0f, copper_green);
    AppendCylinderZ(m, {0.0f, -12.0f, 777.0f}, 6.0f, 2.0f, 14.0f, 8, brass);

    // Symmetrical twin end chimney stacks
    AppendChimneyStack(m, -435.0f, -12.0f, 512.0f, 72.0f, 68.0f, 146.0f, brick_chimney, limestone, 2);
    AppendChimneyStack(m, 435.0f, -12.0f, 512.0f, 72.0f, 68.0f, 146.0f, brick_chimney, limestone, 2);

    return m;
}

MeshData TownBuildingModels::BuildShopMesh() {
    MeshData m;

    const Vec3f plinth_stone{0.48f, 0.46f, 0.42f};
    const Vec3f limestone_base{0.75f, 0.70f, 0.60f};
    const Vec3f upper_brick{0.82f, 0.70f, 0.54f};
    const Vec3f trim_cream{0.92f, 0.89f, 0.82f};
    const Vec3f iron_dark{0.20f, 0.22f, 0.24f};
    const Vec3f shop_glass{0.12f, 0.24f, 0.33f};
    const Vec3f display_warm{0.76f, 0.65f, 0.44f};
    const Vec3f awning_red{0.68f, 0.20f, 0.16f};
    const Vec3f awning_cream{0.94f, 0.91f, 0.84f};
    const Vec3f sign_green{0.15f, 0.29f, 0.25f};
    const Vec3f sign_gold{0.86f, 0.72f, 0.34f};
    const Vec3f shutter_teal{0.18f, 0.32f, 0.30f};
    const Vec3f gravel_roof{0.34f, 0.34f, 0.33f};
    const Vec3f brick_chimney{0.60f, 0.30f, 0.22f};

    // Main ground-floor commercial podium (X = -520..+490, Y = -410..+376, Z = 0..256)
    AppendBoxMinMax(m, {-528.0f, -418.0f, 0.0f}, {498.0f, 382.0f, 52.0f}, plinth_stone);
    AppendBoxMinMax(m, {-520.0f, -410.0f, 52.0f}, {490.0f, 376.0f, 256.0f}, limestone_base);

    // Recessed ground-floor display shopfronts on Front (+Y = 376)
    // Left display bay & center display bay with stallrisers, dark iron mullions & warm interior depth
    for (float bay_cx : {-310.0f, 55.0f}) {
        AppendBox(m, {bay_cx, 374.0f, 146.0f}, {304.0f, 14.0f, 162.0f}, shop_glass);
        AppendBox(m, {bay_cx, 366.0f, 142.0f}, {288.0f, 8.0f, 144.0f}, display_warm);
        // Dark iron frame + mullions + transom bar
        AppendBox(m, {bay_cx, 382.0f, 62.0f}, {318.0f, 16.0f, 16.0f}, iron_dark);
        AppendBox(m, {bay_cx, 382.0f, 232.0f}, {318.0f, 16.0f, 16.0f}, iron_dark);
        AppendBox(m, {bay_cx, 381.0f, 194.0f}, {306.0f, 10.0f, 10.0f}, iron_dark);
        for (float mx : {-152.0f, -50.0f, 50.0f, 152.0f}) {
            AppendBox(m, {bay_cx + mx, 382.0f, 147.0f}, {12.0f, 16.0f, 174.0f}, iron_dark);
        }
    }

    // Recessed glazed corner shop entry on Front-Right (X = 280..454, Y = 376)
    AppendBoxMinMax(m, {282.0f, 376.0f, 0.0f}, {448.0f, 408.0f, 18.0f}, plinth_stone);
    AppendDoorway(m, 365.0f, 376.0f, 18.0f, 102.0f, 198.0f, false, 1.0f, iron_dark, sign_green, shop_glass, true);

    // Side corner display window on Right facade (+X = 490, Y = -140..+200)
    AppendBox(m, {488.0f, 30.0f, 146.0f}, {14.0f, 316.0f, 162.0f}, shop_glass);
    AppendBox(m, {496.0f, 30.0f, 62.0f}, {16.0f, 330.0f, 16.0f}, iron_dark);
    AppendBox(m, {496.0f, 30.0f, 232.0f}, {16.0f, 330.0f, 16.0f}, iron_dark);
    AppendBox(m, {495.0f, 30.0f, 194.0f}, {10.0f, 318.0f, 10.0f}, iron_dark);
    for (float my : {-128.0f, -22.0f, 82.0f, 188.0f}) {
        AppendBox(m, {496.0f, my, 147.0f}, {16.0f, 12.0f, 174.0f}, iron_dark);
    }

    // Iconic sloped alternating red-and-cream striped projecting shop awning (+Y = 376..494)
    const int front_stripes = 9;
    const float awning_x0 = -488.0f;
    const float awning_x1 = 248.0f;
    const float stripe_w = (awning_x1 - awning_x0) / static_cast<float>(front_stripes);
    for (int i = 0; i < front_stripes; ++i) {
        const float sx0 = awning_x0 + static_cast<float>(i) * stripe_w;
        const float sx1 = sx0 + stripe_w;
        const Vec3f& stripe_col = ((i % 2) == 0) ? awning_red : awning_cream;
        AppendSlopedAwningY(m, sx0, sx1, 376.0f, 118.0f, 1.0f, 250.0f, 196.0f, 10.0f, stripe_col);
        // Hanging valance skirt at front edge of awning
        AppendBox(m, {(sx0 + sx1) * 0.5f, 492.0f, 182.0f}, {stripe_w, 8.0f, 22.0f}, ShadeColor(stripe_col, 0.93f));
    }

    // Side corner striped awning on +X (X = 490..576)
    const int side_stripes = 5;
    const float side_y0 = -138.0f;
    const float side_y1 = 198.0f;
    const float side_sw = (side_y1 - side_y0) / static_cast<float>(side_stripes);
    for (int i = 0; i < side_stripes; ++i) {
        const float sy0 = side_y0 + static_cast<float>(i) * side_sw;
        const float sy1 = sy0 + side_sw;
        const Vec3f& stripe_col = ((i % 2) == 0) ? awning_red : awning_cream;
        AppendSlopedAwningX(m, sy0, sy1, 490.0f, 86.0f, 1.0f, 248.0f, 202.0f, 10.0f, stripe_col);
        AppendBox(m, {574.0f, (sy0 + sy1) * 0.5f, 189.0f}, {8.0f, side_sw, 20.0f}, ShadeColor(stripe_col, 0.93f));
    }

    // Raised commercial fascia signboard above storefront (+Y and +X)
    AppendBoxMinMax(m, {-502.0f, 376.0f, 248.0f}, {478.0f, 404.0f, 300.0f}, sign_green);
    AppendBoxMinMax(m, {-484.0f, 401.0f, 258.0f}, {460.0f, 408.0f, 290.0f}, sign_gold);
    AppendBoxMinMax(m, {-474.0f, 403.0f, 264.0f}, {450.0f, 410.0f, 284.0f}, sign_green);
    AppendBoxMinMax(m, {490.0f, -158.0f, 248.0f}, {516.0f, 218.0f, 300.0f}, sign_green);

    // Stone dividing cornice & upper residential storey (Z = 256..514)
    AppendBoxMinMax(m, {-536.0f, -422.0f, 252.0f}, {506.0f, 414.0f, 272.0f}, trim_cream);
    AppendBoxMinMax(m, {-518.0f, -408.0f, 272.0f}, {488.0f, 374.0f, 514.0f}, upper_brick);

    // Decorative corner stone pilasters on upper floor
    for (float px : {-514.0f, 484.0f}) {
        for (float py : {-404.0f, 370.0f}) {
            AppendBox(m, {px, py, 393.0f}, {32.0f, 32.0f, 242.0f}, trim_cream);
        }
    }

    // Upper residential windows with shutters (Front +Y) & plain sash windows (Rear/Sides)
    WindowOptions upper_front_win{};
    upper_front_win.frame_color = trim_cream;
    upper_front_win.glass_color = shop_glass;
    upper_front_win.sill_color = trim_cream;
    upper_front_win.shutter_color = shutter_teal;
    upper_front_win.add_lintel = true;
    upper_front_win.add_shutters = true;

    WindowOptions upper_side_win = upper_front_win;
    upper_side_win.add_shutters = false;

    for (float wx : {-320.0f, -15.0f, 290.0f}) {
        AppendArchitecturalWindow(m, wx, 374.0f, 402.0f, 92.0f, 114.0f, false, 1.0f, upper_front_win);
        AppendArchitecturalWindow(m, wx, -408.0f, 402.0f, 88.0f, 110.0f, false, -1.0f, upper_side_win);
    }
    // Rear service door & loading awning
    AppendDoorway(m, -260.0f, -410.0f, 20.0f, 88.0f, 168.0f, false, -1.0f, trim_cream, iron_dark, shop_glass, false);
    AppendSlopedAwningY(m, -330.0f, -190.0f, -410.0f, 64.0f, -1.0f, 224.0f, 198.0f, 10.0f, iron_dark);
    AppendArchitecturalWindow(m, 145.0f, -410.0f, 146.0f, 96.0f, 92.0f, false, -1.0f, upper_side_win);

    // Side upper windows (-X and +X)
    for (float wy : {-180.0f, 136.0f}) {
        AppendArchitecturalWindow(m, -518.0f, wy, 402.0f, 86.0f, 110.0f, true, -1.0f, upper_side_win);
        AppendArchitecturalWindow(m, 488.0f, wy, 402.0f, 86.0f, 110.0f, true, 1.0f, upper_side_win);
    }

    // Overhanging roof cornice + stepped Victorian high-street parapet + central pediment tablet
    AppendBoxMinMax(m, {-544.0f, -434.0f, 510.0f}, {514.0f, 404.0f, 534.0f}, trim_cream);
    // Recessed gravel flat roof deck
    AppendBoxMinMax(m, {-510.0f, -400.0f, 514.0f}, {480.0f, 366.0f, 536.0f}, gravel_roof);
    // Perimeter parapet walls (Z = 534..580)
    AppendBoxMinMax(m, {-530.0f, 356.0f, 534.0f}, {500.0f, 386.0f, 582.0f}, upper_brick);
    AppendBoxMinMax(m, {-530.0f, -418.0f, 534.0f}, {500.0f, -390.0f, 574.0f}, upper_brick);
    AppendBoxMinMax(m, {-530.0f, -418.0f, 534.0f}, {-502.0f, 386.0f, 574.0f}, upper_brick);
    AppendBoxMinMax(m, {472.0f, -418.0f, 534.0f}, {500.0f, 386.0f, 574.0f}, upper_brick);
    // Parapet stone coping caps
    AppendBoxMinMax(m, {-538.0f, 352.0f, 582.0f}, {508.0f, 392.0f, 594.0f}, trim_cream);
    AppendBoxMinMax(m, {-538.0f, -424.0f, 574.0f}, {508.0f, -386.0f, 586.0f}, trim_cream);
    AppendBoxMinMax(m, {-538.0f, -424.0f, 574.0f}, {-498.0f, 392.0f, 586.0f}, trim_cream);
    AppendBoxMinMax(m, {468.0f, -424.0f, 574.0f}, {508.0f, 392.0f, 586.0f}, trim_cream);

    // Raised stepped central parapet tablet on front skyline (Z = 582..642)
    AppendBoxMinMax(m, {-220.0f, 354.0f, 582.0f}, {190.0f, 390.0f, 622.0f}, upper_brick);
    AppendBoxMinMax(m, {-232.0f, 350.0f, 620.0f}, {202.0f, 396.0f, 634.0f}, trim_cream);
    AppendBoxMinMax(m, {-115.0f, 352.0f, 634.0f}, {85.0f, 394.0f, 646.0f}, trim_cream);

    // Glazed rooftop skylight lantern & brick chimney + small HVAC box
    AppendBoxMinMax(m, {-155.0f, -130.0f, 536.0f}, {115.0f, 90.0f, 558.0f}, trim_cream);
    AppendGableRoofX(m, {-20.0f, -20.0f, 558.0f}, 266.0f, 216.0f, 44.0f, shop_glass, iron_dark, iron_dark, true);
    AppendChimneyStack(m, -390.0f, -260.0f, 536.0f, 64.0f, 58.0f, 68.0f, brick_chimney, trim_cream, 1);
    AppendBoxMinMax(m, {210.0f, -255.0f, 536.0f}, {345.0f, -145.0f, 588.0f}, {0.58f, 0.60f, 0.62f});

    return m;
}

MeshData TownBuildingModels::BuildWalkUpApartmentMesh() {
    MeshData m;

    const Vec3f rusticated_stone{0.61f, 0.58f, 0.52f};
    const Vec3f stone_trim{0.83f, 0.80f, 0.74f};
    const Vec3f plaster_ochre{0.78f, 0.64f, 0.49f};
    const Vec3f plaster_bay{0.74f, 0.59f, 0.44f};
    const Vec3f wrought_iron{0.18f, 0.20f, 0.23f};
    const Vec3f glass{0.16f, 0.28f, 0.40f};
    const Vec3f frame_cream{0.92f, 0.90f, 0.85f};
    const Vec3f door_wood{0.34f, 0.21f, 0.14f};
    const Vec3f roof_slate{0.27f, 0.29f, 0.33f};
    const Vec3f brick{0.60f, 0.30f, 0.22f};

    // Ground plinth & rusticated stone base storey (Z = 0..202)
    AppendBoxMinMax(m, {-590.0f, -440.0f, 0.0f}, {590.0f, 440.0f, 30.0f}, ShadeColor(rusticated_stone, 0.88f));
    AppendBoxMinMax(m, {-576.0f, -426.0f, 30.0f}, {576.0f, 426.0f, 202.0f}, rusticated_stone);
    // Horizontal rustication groove relief bands on base storey
    for (float bz : {64.0f, 112.0f, 160.0f}) {
        AppendBox(m, {0.0f, 0.0f, bz}, {1164.0f, 864.0f, 12.0f}, ShadeColor(rusticated_stone, 1.07f));
    }

    // Three upper residential storeys in warm ochre plaster (Z = 202..736)
    AppendBoxMinMax(m, {-574.0f, -424.0f, 202.0f}, {574.0f, 424.0f, 736.0f}, plaster_ochre);
    // Slightly projecting vertical center stairwell bay articulation
    AppendBoxMinMax(m, {-104.0f, 412.0f, 202.0f}, {104.0f, 442.0f, 736.0f}, plaster_bay);
    AppendBoxMinMax(m, {-104.0f, -442.0f, 202.0f}, {104.0f, -412.0f, 736.0f}, plaster_bay);

    // Corner masonry piers & floor-dividing limestone string courses
    for (float sx : {-566.0f, 566.0f}) {
        for (float sy : {-416.0f, 416.0f}) {
            AppendBox(m, {sx, sy, 469.0f}, {32.0f, 32.0f, 536.0f}, stone_trim);
        }
    }
    for (float cz : {202.0f, 380.0f, 558.0f}) {
        AppendBox(m, {0.0f, 0.0f, cz}, {1178.0f, 878.0f, 16.0f}, stone_trim);
    }

    // Shared central apartment lobby entry (+Y = 426) with stone stoop & portico surround
    AppendBoxMinMax(m, {-96.0f, 426.0f, 0.0f}, {96.0f, 474.0f, 26.0f}, stone_trim);
    AppendBoxMinMax(m, {-88.0f, 474.0f, 0.0f}, {88.0f, 502.0f, 13.0f}, ShadeColor(stone_trim, 0.94f));
    AppendDoorway(m, 0.0f, 426.0f, 26.0f, 108.0f, 162.0f, false, 1.0f, stone_trim, door_wood, glass, true);

    WindowOptions apt_win{};
    apt_win.frame_color = frame_cream;
    apt_win.glass_color = glass;
    apt_win.sill_color = stone_trim;
    apt_win.add_lintel = true;
    apt_win.add_transom_bar = true;

    // Ground-floor parlor windows flanking entry (+Y and -Y)
    for (float wx : {-410.0f, -230.0f, 230.0f, 410.0f}) {
        AppendArchitecturalWindow(m, wx, 426.0f, 118.0f, 82.0f, 102.0f, false, 1.0f, apt_win);
        AppendArchitecturalWindow(m, wx, -426.0f, 118.0f, 82.0f, 102.0f, false, -1.0f, apt_win);
    }
    AppendDoorway(m, 0.0f, -426.0f, 20.0f, 92.0f, 152.0f, false, -1.0f, stone_trim, door_wood, glass, true);

    // Upper 3 residential floors: rhythmic French balcony bays + sash windows + half-level stairwell windows
    for (int floor = 0; floor < 3; ++floor) {
        const float z_floor = 210.0f + static_cast<float>(floor) * 178.0f;
        const float z_win = z_floor + 86.0f;

        // Projecting balconies with wrought-iron railings at X = -360 and +360 on Front & Rear
        for (float bx : {-360.0f, 360.0f}) {
            AppendBalconyY(m, bx, 424.0f, z_floor + 6.0f, 214.0f, 82.0f, 1.0f, stone_trim, wrought_iron);
            AppendArchitecturalWindow(m, bx, 424.0f, z_floor + 82.0f, 106.0f, 134.0f, false, 1.0f, apt_win);

            AppendBalconyY(m, bx, -424.0f, z_floor + 6.0f, 214.0f, 74.0f, -1.0f, stone_trim, wrought_iron);
            AppendArchitecturalWindow(m, bx, -424.0f, z_floor + 82.0f, 106.0f, 134.0f, false, -1.0f, apt_win);
        }

        // Flanking sash windows between balconies and central stair bay
        for (float wx : {-172.0f, 172.0f}) {
            AppendArchitecturalWindow(m, wx, 424.0f, z_win, 78.0f, 104.0f, false, 1.0f, apt_win);
            AppendArchitecturalWindow(m, wx, -424.0f, z_win, 78.0f, 104.0f, false, -1.0f, apt_win);
        }

        // Center stairwell vertical landing windows (offset slightly upward for authentic walk-up rhythm)
        AppendArchitecturalWindow(m, 0.0f, 442.0f, z_win + 14.0f, 70.0f, 114.0f, false, 1.0f, apt_win);
        AppendArchitecturalWindow(m, 0.0f, -442.0f, z_win + 14.0f, 70.0f, 114.0f, false, -1.0f, apt_win);
    }

    // Side facade windows (-X and +X) across all 4 storeys
    for (int floor = 0; floor < 4; ++floor) {
        const float z_win = (floor == 0) ? 118.0f : (296.0f + static_cast<float>(floor - 1) * 178.0f);
        for (float wy : {-255.0f, 0.0f, 255.0f}) {
            AppendArchitecturalWindow(m, -574.0f, wy, z_win, 78.0f, 100.0f, true, -1.0f, apt_win);
            AppendArchitecturalWindow(m, 574.0f, wy, z_win, 78.0f, 100.0f, true, 1.0f, apt_win);
        }
    }

    // Heavy bracketed roof cornice (Z = 734..762)
    AppendBoxMinMax(m, {-608.0f, -458.0f, 736.0f}, {608.0f, 458.0f, 762.0f}, stone_trim);
    for (int c = -5; c <= 5; ++c) {
        const float cx = static_cast<float>(c) * 108.0f;
        AppendBox(m, {cx, 440.0f, 724.0f}, {20.0f, 28.0f, 24.0f}, ShadeColor(stone_trim, 0.90f));
        AppendBox(m, {cx, -440.0f, 724.0f}, {20.0f, 28.0f, 24.0f}, ShadeColor(stone_trim, 0.90f));
    }

    // Perimeter parapet wall + recessed flat slate roof deck
    AppendBoxMinMax(m, {-562.0f, -412.0f, 738.0f}, {562.0f, 412.0f, 758.0f}, roof_slate);
    AppendBoxMinMax(m, {-586.0f, 404.0f, 762.0f}, {586.0f, 434.0f, 792.0f}, plaster_ochre);
    AppendBoxMinMax(m, {-586.0f, -434.0f, 762.0f}, {586.0f, -404.0f, 792.0f}, plaster_ochre);
    AppendBoxMinMax(m, {-586.0f, -434.0f, 762.0f}, {-556.0f, 434.0f, 792.0f}, plaster_ochre);
    AppendBoxMinMax(m, {556.0f, -434.0f, 762.0f}, {586.0f, 434.0f, 792.0f}, plaster_ochre);
    AppendBoxMinMax(m, {-594.0f, 400.0f, 792.0f}, {594.0f, 440.0f, 804.0f}, stone_trim);
    AppendBoxMinMax(m, {-594.0f, -440.0f, 792.0f}, {594.0f, -400.0f, 804.0f}, stone_trim);
    AppendBoxMinMax(m, {-594.0f, -440.0f, 792.0f}, {-552.0f, 440.0f, 804.0f}, stone_trim);
    AppendBoxMinMax(m, {552.0f, -440.0f, 792.0f}, {594.0f, 440.0f, 804.0f}, stone_trim);

    // Rooftop stair bulkhead penthouse (Z = 758..866) + twin apartment chimney stacks
    AppendBoxMinMax(m, {-156.0f, -124.0f, 758.0f}, {156.0f, 134.0f, 854.0f}, plaster_bay);
    AppendBoxMinMax(m, {-172.0f, -140.0f, 852.0f}, {172.0f, 150.0f, 868.0f}, stone_trim);
    AppendBox(m, {0.0f, 136.0f, 822.0f}, {180.0f, 8.0f, 34.0f}, glass);
    AppendDoorway(m, 156.0f, 0.0f, 758.0f, 64.0f, 90.0f, true, 1.0f, stone_trim, wrought_iron, glass, false);

    AppendChimneyStack(m, -405.0f, -225.0f, 758.0f, 72.0f, 60.0f, 56.0f, brick, stone_trim, 2);
    AppendChimneyStack(m, 405.0f, -225.0f, 758.0f, 72.0f, 60.0f, 56.0f, brick, stone_trim, 2);

    return m;
}

MeshData TownBuildingModels::BuildGlazedLowRiseCommercialMesh() {
    MeshData m;

    const Vec3f plaza_stone{0.58f, 0.60f, 0.61f};
    const Vec3f concrete{0.68f, 0.70f, 0.72f};
    const Vec3f concrete_dark{0.52f, 0.55f, 0.57f};
    const Vec3f alum_dark{0.22f, 0.26f, 0.30f};
    const Vec3f alum_silver{0.72f, 0.76f, 0.79f};
    const Vec3f glass_a{0.11f, 0.27f, 0.37f};
    const Vec3f glass_b{0.15f, 0.32f, 0.42f};
    const Vec3f roof_membr{0.32f, 0.35f, 0.37f};
    const Vec3f planter_foliage{0.21f, 0.36f, 0.24f};

    // Contemporary ground plaza plinth (Z = 0..24)
    AppendBoxMinMax(m, {-616.0f, -496.0f, 0.0f}, {616.0f, 496.0f, 24.0f}, plaza_stone);

    // Recessed double-height glazed ground lobby core (Z = 24..228)
    AppendBoxMinMax(m, {-500.0f, -386.0f, 24.0f}, {500.0f, 386.0f, 228.0f}, glass_a);
    // Lobby vertical aluminum mullions
    for (int i = -4; i <= 4; ++i) {
        const float mx = static_cast<float>(i) * 116.0f;
        AppendBox(m, {mx, 388.0f, 126.0f}, {12.0f, 12.0f, 204.0f}, alum_dark);
        AppendBox(m, {mx, -388.0f, 126.0f}, {12.0f, 12.0f, 204.0f}, alum_dark);
    }
    for (int i = -3; i <= 3; ++i) {
        const float my = static_cast<float>(i) * 114.0f;
        AppendBox(m, {-502.0f, my, 126.0f}, {12.0f, 12.0f, 204.0f}, alum_dark);
        AppendBox(m, {502.0f, my, 126.0f}, {12.0f, 12.0f, 204.0f}, alum_dark);
    }

    // Exposed perimeter structural colonnade columns creating a deep ground arcade
    for (float cx : {-568.0f, -284.0f, 0.0f, 284.0f, 568.0f}) {
        AppendBox(m, {cx, 456.0f, 126.0f}, {44.0f, 44.0f, 204.0f}, concrete);
        AppendBox(m, {cx, -456.0f, 126.0f}, {44.0f, 44.0f, 204.0f}, concrete);
    }
    for (float cy : {-228.0f, 0.0f, 228.0f}) {
        AppendBox(m, {-568.0f, cy, 126.0f}, {44.0f, 44.0f, 204.0f}, concrete);
        AppendBox(m, {568.0f, cy, 126.0f}, {44.0f, 44.0f, 204.0f}, concrete);
    }

    // Cantilevered steel-and-glass main entrance canopy (+Y = 386..538)
    AppendBoxMinMax(m, {-216.0f, 384.0f, 156.0f}, {216.0f, 538.0f, 174.0f}, alum_dark);
    AppendBoxMinMax(m, {-196.0f, 404.0f, 168.0f}, {196.0f, 522.0f, 178.0f}, glass_b);
    // Double revolving/glazed entrance portal framing
    AppendBoxMinMax(m, {-118.0f, 384.0f, 24.0f}, {118.0f, 406.0f, 156.0f}, alum_silver);
    AppendBoxMinMax(m, {-102.0f, 398.0f, 24.0f}, {102.0f, 410.0f, 148.0f}, glass_b);
    AppendBox(m, {0.0f, 408.0f, 86.0f}, {12.0f, 10.0f, 124.0f}, alum_dark);

    // Main 3-storey glazed commercial podium (Z = 228..756)
    // Inner structural dark-glass core
    AppendBoxMinMax(m, {-564.0f, -454.0f, 228.0f}, {564.0f, 454.0f, 756.0f}, glass_a);

    // Four bold L-shaped precast architectural concrete corner service cores/piers
    for (float sx : {-1.0f, 1.0f}) {
        for (float sy : {-1.0f, 1.0f}) {
            AppendBox(m, {sx * 572.0f, sy * 432.0f, 502.0f}, {58.0f, 108.0f, 548.0f}, concrete);
            AppendBox(m, {sx * 538.0f, sy * 462.0f, 502.0f}, {124.0f, 48.0f, 548.0f}, concrete);
        }
    }

    // Three main office levels: alternating tinted glazing, horizontal spandrel beams & projecting sunshade fins
    for (int floor = 0; floor < 3; ++floor) {
        const float z_spandrel = 228.0f + static_cast<float>(floor) * 176.0f;
        const float z_glass_mid = z_spandrel + 96.0f;
        const Vec3f& pane_col = ((floor % 2) == 0) ? glass_b : glass_a;

        // Horizontal anodized aluminum floor slab spandrel band
        AppendBox(m, {0.0f, 0.0f, z_spandrel + 14.0f}, {1188.0f, 964.0f, 28.0f}, alum_dark);
        // Projecting sunshade brise-soleil fin above the glazing on front & rear
        AppendBox(m, {0.0f, 476.0f, z_spandrel + 154.0f}, {944.0f, 34.0f, 10.0f}, alum_silver);
        AppendBox(m, {0.0f, -476.0f, z_spandrel + 154.0f}, {944.0f, 34.0f, 10.0f}, alum_silver);
        // Subtle recessed glazing accent bands
        AppendBox(m, {0.0f, 458.0f, z_glass_mid}, {944.0f, 10.0f, 134.0f}, pane_col);
        AppendBox(m, {0.0f, -458.0f, z_glass_mid}, {944.0f, 10.0f, 134.0f}, pane_col);
        AppendBox(m, {568.0f, 0.0f, z_glass_mid}, {10.0f, 756.0f, 134.0f}, pane_col);
        AppendBox(m, {-568.0f, 0.0f, z_glass_mid}, {10.0f, 756.0f, 134.0f}, pane_col);
    }
    // Top roof slab cornice of main 4-storey mass (Z = 756..782)
    AppendBox(m, {0.0f, 0.0f, 769.0f}, {1212.0f, 988.0f, 26.0f}, concrete);
    AppendBoxMinMax(m, {-582.0f, -470.0f, 756.0f}, {582.0f, 470.0f, 784.0f}, roof_membr);

    // Continuous vertical aluminum curtain-wall mullions on all 4 facades
    for (int i = -4; i <= 4; ++i) {
        const float mx = static_cast<float>(i) * 114.0f;
        AppendBox(m, {mx, 466.0f, 492.0f}, {12.0f, 18.0f, 536.0f}, alum_dark);
        AppendBox(m, {mx, -466.0f, 492.0f}, {12.0f, 18.0f, 536.0f}, alum_dark);
    }
    for (int i = -3; i <= 3; ++i) {
        const float my = static_cast<float>(i) * 116.0f;
        AppendBox(m, {576.0f, my, 492.0f}, {18.0f, 12.0f, 536.0f}, alum_dark);
        AppendBox(m, {-576.0f, my, 492.0f}, {18.0f, 12.0f, 536.0f}, alum_dark);
    }

    // Perimeter glass-and-metal roof terrace guardrail around setback deck (Z = 782..824)
    AppendBoxMinMax(m, {-594.0f, 474.0f, 782.0f}, {594.0f, 486.0f, 818.0f}, glass_b);
    AppendBoxMinMax(m, {-594.0f, -486.0f, 782.0f}, {594.0f, -474.0f, 818.0f}, glass_b);
    AppendBoxMinMax(m, {-594.0f, -486.0f, 782.0f}, {-582.0f, 486.0f, 818.0f}, glass_b);
    AppendBoxMinMax(m, {582.0f, -486.0f, 782.0f}, {594.0f, 486.0f, 818.0f}, glass_b);
    AppendBox(m, {0.0f, 480.0f, 821.0f}, {1194.0f, 14.0f, 8.0f}, alum_dark);
    AppendBox(m, {0.0f, -480.0f, 821.0f}, {1194.0f, 14.0f, 8.0f}, alum_dark);
    AppendBox(m, {-588.0f, 0.0f, 821.0f}, {14.0f, 972.0f, 8.0f}, alum_dark);
    AppendBox(m, {588.0f, 0.0f, 821.0f}, {14.0f, 972.0f, 8.0f}, alum_dark);

    // Elevated concrete terrace planter troughs along front terrace ledge (nowhere near ground)
    for (float px : {-365.0f, 365.0f}) {
        AppendBox(m, {px, 412.0f, 798.0f}, {220.0f, 54.0f, 28.0f}, concrete_dark);
        AppendBox(m, {px, 412.0f, 820.0f}, {204.0f, 38.0f, 20.0f}, planter_foliage);
    }

    // Stepped-back 5th-storey glazed penthouse pavilion (X = -410..+410, Y = -310..+310, Z = 782..916)
    AppendBoxMinMax(m, {-410.0f, -310.0f, 782.0f}, {410.0f, 310.0f, 916.0f}, glass_b);
    for (int i = -3; i <= 3; ++i) {
        const float mx = static_cast<float>(i) * 126.0f;
        AppendBox(m, {mx, 314.0f, 849.0f}, {12.0f, 14.0f, 134.0f}, alum_dark);
        AppendBox(m, {mx, -314.0f, 849.0f}, {12.0f, 14.0f, 134.0f}, alum_dark);
    }
    for (int i = -2; i <= 2; ++i) {
        const float my = static_cast<float>(i) * 136.0f;
        AppendBox(m, {414.0f, my, 849.0f}, {14.0f, 12.0f, 134.0f}, alum_dark);
        AppendBox(m, {-414.0f, my, 849.0f}, {14.0f, 12.0f, 134.0f}, alum_dark);
    }
    // Deep cantilevered modern penthouse roof canopy slab (Z = 914..940)
    AppendBoxMinMax(m, {-482.0f, -374.0f, 914.0f}, {482.0f, 374.0f, 940.0f}, concrete);
    AppendBoxMinMax(m, {-486.0f, -378.0f, 914.0f}, {486.0f, 378.0f, 922.0f}, alum_dark);

    // Rooftop louvered mechanical screen + twin cylindrical HVAC exhaust stacks (peak ~988 cm)
    AppendBoxMinMax(m, {-215.0f, -145.0f, 940.0f}, {155.0f, 125.0f, 984.0f}, concrete_dark);
    for (float lz : {950.0f, 962.0f, 974.0f}) {
        AppendBox(m, {-30.0f, -10.0f, lz}, {382.0f, 282.0f, 6.0f}, alum_silver);
    }
    AppendCylinderZ(m, {218.0f, -45.0f, 940.0f}, 24.0f, 20.0f, 48.0f, 10, alum_silver);
    AppendCylinderZ(m, {218.0f, 48.0f, 940.0f}, 24.0f, 20.0f, 44.0f, 10, alum_silver);

    return m;
}

TownBuildingBounds TownBuildingModels::ComputeBounds(const MeshData& mesh) noexcept {
    TownBuildingBounds bounds{};
    if (mesh.positions.empty()) {
        return bounds;
    }
    constexpr float kInf = std::numeric_limits<float>::infinity();
    bounds.min_point = {kInf, kInf, kInf};
    bounds.max_point = {-kInf, -kInf, -kInf};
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
