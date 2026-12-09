#include "presentation_3d/ProceduralModels.hpp"

#include <algorithm>
#include <cmath>

namespace ttd3d::presentation {

namespace {

[[nodiscard]] constexpr float Dot(const Vec3f& a, const Vec3f& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/// Appends a triangle guaranteed to be front-facing in UE5 left-handed Z-up
/// with outward normal `desired_n` (UE5 front-facing iff Dot(Cross(c - a, b - a), N) > 0).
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

    // +Z (top) and -Z (bottom)
    AppendQuadUE5(mesh, p001, p011, p111, p101, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {0.0f, uy}, {ux, uy}, {ux, 0.0f}, color);
    AppendQuadUE5(mesh, p000, p100, p110, p010, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {ux, 0.0f}, {ux, uy}, {0.0f, uy}, color);
    // +X and -X
    AppendQuadUE5(mesh, p100, p101, p111, p110, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, uz}, {uy, uz}, {uy, 0.0f}, color);
    AppendQuadUE5(mesh, p000, p010, p011, p001, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {uy, 0.0f}, {uy, uz}, {0.0f, uz}, color);
    // +Y and -Y
    AppendQuadUE5(mesh, p010, p110, p111, p011, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {ux, 0.0f}, {ux, uz}, {0.0f, uz}, color);
    AppendQuadUE5(mesh, p000, p001, p101, p100, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, uz}, {ux, uz}, {ux, 0.0f}, color);
}

void RotateMeshRangeAroundY(MeshData& mesh, size_t first_vertex, const Vec3f& pivot, float radians) {
    const float c = std::cos(radians);
    const float s = std::sin(radians);
    for (size_t i = first_vertex; i < mesh.positions.size(); ++i) {
        Vec3f& p = mesh.positions[i];
        const float x = p.x - pivot.x;
        const float z = p.z - pivot.z;
        p.x = pivot.x + c * x + s * z;
        p.z = pivot.z - s * x + c * z;

        Vec3f& n = mesh.normals[i];
        const float nx = n.x;
        const float nz = n.z;
        n.x = c * nx + s * nz;
        n.z = -s * nx + c * nz;
    }
}

void AppendCylinderX(
    MeshData& mesh,
    const Vec3f& center,
    float radius,
    float length,
    int segments,
    const Vec3f& color) {
    const float hx = length * 0.5f;
    const float step = (2.0f * kPi) / static_cast<float>(segments);
    const float u_len = length / 200.0f;
    const float circ = (2.0f * kPi * radius) / 200.0f;

    for (int i = 0; i < segments; ++i) {
        const float a0 = static_cast<float>(i) * step;
        const float a1 = static_cast<float>(i + 1) * step;
        const float y0 = std::cos(a0) * radius;
        const float z0 = std::sin(a0) * radius;
        const float y1 = std::cos(a1) * radius;
        const float z1 = std::sin(a1) * radius;

        const Vec3f n = Vec3f{0.0f, (y0 + y1) * 0.5f, (z0 + z1) * 0.5f}.Normalized();
        const float v0 = (static_cast<float>(i) / static_cast<float>(segments)) * circ;
        const float v1 = (static_cast<float>(i + 1) / static_cast<float>(segments)) * circ;

        const Vec3f p0{center.x - hx, center.y + y0, center.z + z0};
        const Vec3f p1{center.x + hx, center.y + y0, center.z + z0};
        const Vec3f p2{center.x + hx, center.y + y1, center.z + z1};
        const Vec3f p3{center.x - hx, center.y + y1, center.z + z1};

        AppendQuadUE5(mesh, p0, p1, p2, p3, n, {0.0f, v0}, {u_len, v0}, {u_len, v1}, {0.0f, v1}, color);

        // End caps
        const Vec3f c_neg{center.x - hx, center.y, center.z};
        const Vec3f c_pos{center.x + hx, center.y, center.z};
        AppendTriUE5(mesh, c_neg, p0, p3, {-1.0f, 0.0f, 0.0f}, {0.5f, 0.5f}, {0.0f, v0}, {0.0f, v1}, color);
        AppendTriUE5(mesh, c_pos, p2, p1, {1.0f, 0.0f, 0.0f}, {0.5f, 0.5f}, {0.0f, v1}, {0.0f, v0}, color);
    }
}

void AppendCylinderY(
    MeshData& mesh,
    const Vec3f& center,
    float radius,
    float length_y,
    int segments,
    const Vec3f& color) {
    const float hy = length_y * 0.5f;
    const float step = (2.0f * kPi) / static_cast<float>(segments);
    const float u_len = length_y / 200.0f;
    const float circ = (2.0f * kPi * radius) / 200.0f;

    for (int i = 0; i < segments; ++i) {
        const float a0 = static_cast<float>(i) * step;
        const float a1 = static_cast<float>(i + 1) * step;
        const float x0 = std::cos(a0) * radius;
        const float z0 = std::sin(a0) * radius;
        const float x1 = std::cos(a1) * radius;
        const float z1 = std::sin(a1) * radius;

        const Vec3f n = Vec3f{(x0 + x1) * 0.5f, 0.0f, (z0 + z1) * 0.5f}.Normalized();
        const float v0 = (static_cast<float>(i) / static_cast<float>(segments)) * circ;
        const float v1 = (static_cast<float>(i + 1) / static_cast<float>(segments)) * circ;

        const Vec3f p0{center.x + x0, center.y - hy, center.z + z0};
        const Vec3f p1{center.x + x0, center.y + hy, center.z + z0};
        const Vec3f p2{center.x + x1, center.y + hy, center.z + z1};
        const Vec3f p3{center.x + x1, center.y - hy, center.z + z1};

        AppendQuadUE5(mesh, p0, p1, p2, p3, n, {0.0f, v0}, {u_len, v0}, {u_len, v1}, {0.0f, v1}, color);

        const Vec3f c_neg{center.x, center.y - hy, center.z};
        const Vec3f c_pos{center.x, center.y + hy, center.z};
        AppendTriUE5(mesh, c_neg, p3, p0, {0.0f, -1.0f, 0.0f}, {0.5f, 0.5f}, {0.0f, v1}, {0.0f, v0}, color);
        AppendTriUE5(mesh, c_pos, p1, p2, {0.0f, 1.0f, 0.0f}, {0.5f, 0.5f}, {0.0f, v0}, {0.0f, v1}, color);
    }
}

void AppendWheelPair(
    MeshData& mesh,
    float x,
    float track_half_y,
    float radius,
    float tire_width,
    const Vec3f& tire_col,
    const Vec3f& hub_col) {
    AppendCylinderY(mesh, {x, -track_half_y, radius}, radius, tire_width, 12, tire_col);
    AppendCylinderY(mesh, {x,  track_half_y, radius}, radius, tire_width, 12, tire_col);
    AppendCylinderY(mesh, {x, -track_half_y - 2.0f, radius}, radius * 0.56f, tire_width + 2.0f, 10, hub_col);
    AppendCylinderY(mesh, {x,  track_half_y + 2.0f, radius}, radius * 0.56f, tire_width + 2.0f, 10, hub_col);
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

        if (radius_top > 1.0f) {
            const Vec3f c_top{base_center.x, base_center.y, base_center.z + height};
            AppendTriUE5(mesh, c_top, t1, t0, {0.0f, 0.0f, 1.0f}, {0.5f, 0.5f}, {u1, 0.0f}, {u0, 0.0f}, color);
        }
    }
}

void AppendEllipsoid(
    MeshData& mesh,
    const Vec3f& center,
    const Vec3f& radii,
    int longitude_segments,
    int latitude_segments,
    const Vec3f& color) {
    const float pi = kPi;
    const auto Point = [&](int latitude, int longitude) {
        const float v = static_cast<float>(latitude) / static_cast<float>(latitude_segments);
        const float u = static_cast<float>(longitude) / static_cast<float>(longitude_segments);
        const float phi = -0.5f * pi + v * pi;
        const float theta = u * 2.0f * pi;
        const float cp = std::cos(phi);
        return Vec3f{center.x + radii.x * cp * std::cos(theta),
                     center.y + radii.y * cp * std::sin(theta),
                     center.z + radii.z * std::sin(phi)};
    };
    for (int latitude = 0; latitude < latitude_segments; ++latitude) {
        for (int longitude = 0; longitude < longitude_segments; ++longitude) {
            const Vec3f a = Point(latitude, longitude);
            const Vec3f b = Point(latitude, longitude + 1);
            const Vec3f c = Point(latitude + 1, longitude + 1);
            const Vec3f d = Point(latitude + 1, longitude);
            const Vec3f n = Vec3f{(a.x + b.x + c.x + d.x) * 0.25f - center.x,
                                  (a.y + b.y + c.y + d.y) * 0.25f - center.y,
                                  (a.z + b.z + c.z + d.z) * 0.25f - center.z}.Normalized();
            const size_t first_vertex = mesh.positions.size();
            AppendQuadUE5(mesh, a, b, c, d, n,
                          {static_cast<float>(longitude) / longitude_segments, static_cast<float>(latitude) / latitude_segments},
                          {static_cast<float>(longitude + 1) / longitude_segments, static_cast<float>(latitude) / latitude_segments},
                          {static_cast<float>(longitude + 1) / longitude_segments, static_cast<float>(latitude + 1) / latitude_segments},
                          {static_cast<float>(longitude) / longitude_segments, static_cast<float>(latitude + 1) / latitude_segments}, color);
            // AppendQuadUE5 duplicates vertices to keep independent UVs. Restore
            // an ellipsoid's analytic surface normal for each duplicate so its
            // shading stays smooth instead of exposing every triangulated face.
            for (size_t vertex = first_vertex; vertex < mesh.positions.size(); ++vertex) {
                const Vec3f& p = mesh.positions[vertex];
                mesh.normals[vertex] = Vec3f{
                    (p.x - center.x) / (radii.x * radii.x),
                    (p.y - center.y) / (radii.y * radii.y),
                    (p.z - center.z) / (radii.z * radii.z)
                }.Normalized();
            }
        }
    }
}

void AppendPitchedRoof(
    MeshData& mesh,
    const Vec3f& base_center,
    float length_x,
    float width_y,
    float peak_height,
    const Vec3f& color) {
    const float hx = length_x * 0.5f;
    const float hy = width_y * 0.5f;

    const Vec3f fl{base_center.x - hx, base_center.y - hy, base_center.z};
    const Vec3f fr{base_center.x + hx, base_center.y - hy, base_center.z};
    const Vec3f br{base_center.x + hx, base_center.y + hy, base_center.z};
    const Vec3f bl{base_center.x - hx, base_center.y + hy, base_center.z};
    const Vec3f p0{base_center.x - hx, base_center.y, base_center.z + peak_height};
    const Vec3f p1{base_center.x + hx, base_center.y, base_center.z + peak_height};

    const float ux = length_x / 200.0f;
    const float slope_v = std::sqrt(hy * hy + peak_height * peak_height) / 200.0f;
    const float uy = width_y / 200.0f;
    const float vz = peak_height / 200.0f;

    const Vec3f n_neg_y = Vec3f{0.0f, -peak_height, hy}.Normalized();
    const Vec3f n_pos_y = Vec3f{0.0f, peak_height, hy}.Normalized();

    // Slope -Y
    AppendQuadUE5(mesh, fl, fr, p1, p0, n_neg_y, {0.0f, 0.0f}, {ux, 0.0f}, {ux, slope_v}, {0.0f, slope_v}, color);
    // Slope +Y
    AppendQuadUE5(mesh, br, bl, p0, p1, n_pos_y, {0.0f, 0.0f}, {ux, 0.0f}, {ux, slope_v}, {0.0f, slope_v}, color);
    // Gables (-X and +X)
    AppendTriUE5(mesh, bl, fl, p0, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {uy, 0.0f}, {uy * 0.5f, vz}, color);
    AppendTriUE5(mesh, fr, br, p1, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {uy, 0.0f}, {uy * 0.5f, vz}, color);
}

void AppendFacadeWindow(
    MeshData& mesh,
    float x,
    float y,
    float z,
    float width,
    float height,
    bool bXFacade,
    float outward,
    const Vec3f& frame_color,
    const Vec3f& glass_color) {
    // Build a shallow, framed opening on one exterior wall. The previous
    // fallback used window boxes as deep as the whole house, which created
    // colored bands across side walls and roofs instead of windows.
    const Vec3f frame_center{
        x + (bXFacade ? outward * 4.0f : 0.0f),
        y + (bXFacade ? 0.0f : outward * 4.0f),
        z
    };
    const auto FacadeSize = [bXFacade](float along, float depth, float vertical)
    {
        return bXFacade ? Vec3f{depth, along, vertical} : Vec3f{along, depth, vertical};
    };
    const float FrameBar = 8.0f;
    for (float Side : {-1.0f, 1.0f})
    {
        const float AlongOffset = Side * (width * 0.5f - FrameBar * 0.5f);
        AppendBox(mesh,
            {x + (bXFacade ? 0.0f : AlongOffset), y + (bXFacade ? AlongOffset : 0.0f), z},
            FacadeSize(FrameBar, 8.0f, height), frame_color);
        const float VerticalOffset = Side * (height * 0.5f - FrameBar * 0.5f);
        AppendBox(mesh, frame_center + Vec3f{0.0f, 0.0f, VerticalOffset},
            FacadeSize(width, 8.0f, FrameBar), frame_color);
    }

    const Vec3f glass_center{
        x + (bXFacade ? outward * 2.0f : 0.0f),
        y + (bXFacade ? 0.0f : outward * 2.0f),
        z
    };
    const Vec3f glass_size = bXFacade
        ? Vec3f{4.0f, width - 16.0f, height - 16.0f}
        : Vec3f{width - 16.0f, 4.0f, height - 16.0f};
    AppendBox(mesh, glass_center, glass_size, glass_color);

    // A central mullion and a sill keep the window readable at the native
    // town-camera scale without adding a separate material or draw call.
    const Vec3f mullion_center{
        glass_center.x + (bXFacade ? 0.0f : outward * 2.5f),
        glass_center.y + (bXFacade ? outward * 2.5f : 0.0f),
        z
    };
    const Vec3f mullion_size = bXFacade
        ? Vec3f{6.0f, 5.0f, height - 18.0f}
        : Vec3f{5.0f, 6.0f, height - 18.0f};
    AppendBox(mesh, mullion_center, mullion_size, frame_color);
    const Vec3f CrossbarCenter{
        glass_center.x + (bXFacade ? 0.0f : outward * 2.5f),
        glass_center.y + (bXFacade ? outward * 2.5f : 0.0f),
        z
    };
    AppendBox(mesh, CrossbarCenter, FacadeSize(width - 16.0f, 5.0f, 5.0f), frame_color);
    const Vec3f sill_center{
        x + (bXFacade ? outward * 4.0f : 0.0f),
        y + (bXFacade ? 0.0f : outward * 4.0f),
        z - height * 0.5f - 3.0f
    };
    const Vec3f sill_size = bXFacade
        ? Vec3f{14.0f, width + 12.0f, 8.0f}
        : Vec3f{width + 12.0f, 14.0f, 8.0f};
    AppendBox(mesh, sill_center, sill_size, frame_color);
}

}  // namespace

MeshData ProceduralModels::BuildLocomotiveMesh(uint8_t model_id) {
    MeshData m;
    const Vec3f chassis_col{0.16f, 0.17f, 0.19f};
    const Vec3f tire_col{0.22f, 0.23f, 0.26f};
    const Vec3f hub_col{0.68f, 0.70f, 0.74f};
    const Vec3f brass_col{0.88f, 0.70f, 0.22f};
    const Vec3f headlight_col{1.0f, 0.95f, 0.58f};
    const Vec3f glass_col{0.16f, 0.26f, 0.38f};
    const Vec3f dark_col{0.10f, 0.11f, 0.13f};

    Vec3f body_col{0.78f, 0.16f, 0.14f};  // steam default red
    if (model_id == 1u) body_col = {0.15f, 0.36f, 0.74f};      // electric blue
    else if (model_id == 2u) body_col = {0.84f, 0.48f, 0.14f}; // diesel orange
    else if (model_id == 3u) body_col = {0.18f, 0.62f, 0.40f}; // monorail green
    else if (model_id == 4u) body_col = {0.72f, 0.78f, 0.84f}; // maglev silver

    // Common heavy steel underframe + end buffers (skipped or lowered for maglev/monorail)
    if (model_id < 3u) {
        AppendBox(m, {0.0f, 0.0f, 52.0f}, {640.0f, 196.0f, 28.0f}, chassis_col);
        AppendBox(m, {326.0f, -68.0f, 52.0f}, {22.0f, 26.0f, 26.0f}, hub_col);
        AppendBox(m, {326.0f,  68.0f, 52.0f}, {22.0f, 26.0f, 26.0f}, hub_col);
        AppendBox(m, {-326.0f, -68.0f, 52.0f}, {22.0f, 26.0f, 26.0f}, hub_col);
        AppendBox(m, {-326.0f,  68.0f, 52.0f}, {22.0f, 26.0f, 26.0f}, hub_col);
    }

    if (model_id == 0u) {
        // Classic steam: large driving wheels, rods, boiler, chimney, dome, cab
        for (int i = -1; i <= 1; ++i) {
            AppendWheelPair(m, static_cast<float>(i) * 145.0f + 25.0f, 82.0f, 36.0f, 20.0f, tire_col, body_col);
        }
        AppendWheelPair(m, 235.0f, 82.0f, 24.0f, 16.0f, tire_col, hub_col);
        AppendBox(m, {25.0f, -95.0f, 36.0f}, {340.0f, 10.0f, 14.0f}, hub_col);
        AppendBox(m, {25.0f,  95.0f, 36.0f}, {340.0f, 10.0f, 14.0f}, hub_col);
        // Boiler + smokebox + brass bands
        AppendCylinderX(m, {40.0f, 0.0f, 145.0f}, 76.0f, 340.0f, 16, body_col);
        AppendCylinderX(m, {230.0f, 0.0f, 145.0f}, 78.0f, 100.0f, 16, chassis_col);
        for (int b = -1; b <= 1; ++b) {
            AppendCylinderX(m, {40.0f + static_cast<float>(b) * 100.0f, 0.0f, 145.0f}, 78.5f, 12.0f, 16, brass_col);
        }
        AppendBox(m, {55.0f, -98.0f, 86.0f}, {400.0f, 24.0f, 12.0f}, chassis_col);
        AppendBox(m, {55.0f,  98.0f, 86.0f}, {400.0f, 24.0f, 12.0f}, chassis_col);
        // Cab
        AppendBox(m, {-190.0f, 0.0f, 165.0f}, {170.0f, 210.0f, 200.0f}, body_col);
        AppendBox(m, {-190.0f, 0.0f, 210.0f}, {125.0f, 216.0f, 55.0f}, glass_col);
        AppendBox(m, {-190.0f, 0.0f, 270.0f}, {200.0f, 228.0f, 18.0f}, chassis_col);
        // Tall chimney and steam dome for distinctive silhouette
        AppendCylinderZ(m, {230.0f, 0.0f, 210.0f}, 22.0f, 32.0f, 90.0f, 12, chassis_col);
        AppendCylinderZ(m, {40.0f, 0.0f, 210.0f}, 28.0f, 22.0f, 45.0f, 12, brass_col);
        // Pistons
        AppendBox(m, {180.0f, -90.0f, 60.0f}, {40.0f, 16.0f, 20.0f}, hub_col);
        AppendBox(m, {180.0f,  90.0f, 60.0f}, {40.0f, 16.0f, 20.0f}, hub_col);
    } else if (model_id == 1u) {
        // Electric: streamlined body, pantograph, smaller wheels
        AppendWheelPair(m, -200.0f, 82.0f, 28.0f, 16.0f, tire_col, hub_col);
        AppendWheelPair(m, -120.0f, 82.0f, 28.0f, 16.0f, tire_col, hub_col);
        AppendWheelPair(m,  120.0f, 82.0f, 28.0f, 16.0f, tire_col, hub_col);
        AppendWheelPair(m,  200.0f, 82.0f, 28.0f, 16.0f, tire_col, hub_col);
        AppendBox(m, {0.0f, 0.0f, 150.0f}, {600.0f, 200.0f, 160.0f}, body_col);
        AppendBox(m, {0.0f, 0.0f, 120.0f}, {610.0f, 210.0f, 24.0f}, {0.90f, 0.90f, 0.88f});
        // Windshields
        AppendBox(m, {250.0f, 0.0f, 175.0f}, {80.0f, 210.0f, 50.0f}, glass_col);
        AppendBox(m, {-250.0f, 0.0f, 175.0f}, {80.0f, 210.0f, 50.0f}, glass_col);
        // Roof equipment
        AppendBox(m, {0.0f, 0.0f, 240.0f}, {520.0f, 160.0f, 16.0f}, chassis_col);
        // Distinctive pantograph (tall diamond-like structure)
        AppendBox(m, {0.0f, 0.0f, 280.0f}, {40.0f, 20.0f, 80.0f}, dark_col);
        AppendBox(m, {-30.0f, 0.0f, 310.0f}, {80.0f, 8.0f, 8.0f}, hub_col);
        AppendBox(m, { 30.0f, 0.0f, 310.0f}, {80.0f, 8.0f, 8.0f}, hub_col);
        AppendBox(m, {0.0f, 0.0f, 340.0f}, {12.0f, 40.0f, 12.0f}, brass_col);
    } else if (model_id == 2u) {
        // Diesel: boxier body, exhaust stacks, roof fans, bogies
        AppendWheelPair(m, -210.0f, 82.0f, 26.0f, 18.0f, tire_col, hub_col);
        AppendWheelPair(m, -110.0f, 82.0f, 26.0f, 18.0f, tire_col, hub_col);
        AppendWheelPair(m,  110.0f, 82.0f, 26.0f, 18.0f, tire_col, hub_col);
        AppendWheelPair(m,  210.0f, 82.0f, 26.0f, 18.0f, tire_col, hub_col);
        AppendBox(m, {0.0f, 0.0f, 145.0f}, {570.0f, 210.0f, 170.0f}, body_col);
        AppendBox(m, {0.0f, 0.0f, 115.0f}, {580.0f, 216.0f, 22.0f}, {0.92f, 0.92f, 0.88f});
        AppendBox(m, {240.0f, 0.0f, 170.0f}, {100.0f, 214.0f, 48.0f}, glass_col);
        AppendBox(m, {-240.0f, 0.0f, 170.0f}, {100.0f, 214.0f, 48.0f}, glass_col);
        AppendBox(m, {0.0f, 0.0f, 175.0f}, {280.0f, 214.0f, 40.0f}, chassis_col);
        // Exhaust stacks (distinctive for diesel)
        AppendCylinderZ(m, {-40.0f, 0.0f, 250.0f}, 16.0f, 16.0f, 40.0f, 8, dark_col);
        AppendCylinderZ(m, { 40.0f, 0.0f, 250.0f}, 16.0f, 16.0f, 40.0f, 8, dark_col);
        AppendBox(m, {0.0f, 0.0f, 235.0f}, {500.0f, 180.0f, 14.0f}, {0.36f, 0.38f, 0.42f});
        AppendCylinderZ(m, {0.0f, 0.0f, 245.0f}, 36.0f, 36.0f, 12.0f, 10, chassis_col);
    } else if (model_id == 3u) {
        // Monorail: elevated body on a central beam, side guide wheels, no traditional dual track wheels
        AppendBox(m, {0.0f, 0.0f, 80.0f}, {620.0f, 40.0f, 30.0f}, chassis_col);  // guide beam
        AppendBox(m, {0.0f, 0.0f, 155.0f}, {560.0f, 180.0f, 140.0f}, body_col);
        AppendBox(m, {0.0f, 0.0f, 125.0f}, {570.0f, 190.0f, 20.0f}, {0.90f, 0.90f, 0.88f});
        // Side guide wheels
        for (float x : {-200.0f, 0.0f, 200.0f}) {
            AppendCylinderY(m, {x, -100.0f, 90.0f}, 18.0f, 12.0f, 8, tire_col);
            AppendCylinderY(m, {x,  100.0f, 90.0f}, 18.0f, 12.0f, 8, tire_col);
        }
        AppendBox(m, {250.0f, 0.0f, 170.0f}, {70.0f, 190.0f, 40.0f}, glass_col);
        AppendBox(m, {-250.0f, 0.0f, 170.0f}, {70.0f, 190.0f, 40.0f}, glass_col);
        AppendBox(m, {0.0f, 0.0f, 230.0f}, {500.0f, 150.0f, 12.0f}, chassis_col);
    } else {
        // Maglev (4): ultra-sleek low profile, no wheels, magnetic skirt, rounded ends
        AppendBox(m, {0.0f, 0.0f, 40.0f}, {650.0f, 220.0f, 20.0f}, dark_col);  // magnetic underbody
        // Streamlined body using boxes + ellipsoid-like ends approximated
        AppendBox(m, {0.0f, 0.0f, 110.0f}, {540.0f, 190.0f, 100.0f}, body_col);
        AppendBox(m, {0.0f, 0.0f, 90.0f}, {560.0f, 200.0f, 16.0f}, {0.85f, 0.88f, 0.92f});
        // Rounded nose approximations
        AppendCylinderX(m, {280.0f, 0.0f, 110.0f}, 70.0f, 40.0f, 12, body_col);
        AppendCylinderX(m, {-280.0f, 0.0f, 110.0f}, 70.0f, 40.0f, 12, body_col);
        AppendBox(m, {200.0f, 0.0f, 130.0f}, {60.0f, 180.0f, 30.0f}, glass_col);
        AppendBox(m, {-200.0f, 0.0f, 130.0f}, {60.0f, 180.0f, 30.0f}, glass_col);
        // Low roof ridge
        AppendBox(m, {0.0f, 0.0f, 165.0f}, {480.0f, 140.0f, 10.0f}, chassis_col);
    }

    // Common front headlights (position adjusted for low maglev)
    const float head_z = (model_id == 4u) ? 70.0f : 105.0f;
    AppendBox(m, {295.0f, -55.0f, head_z}, {16.0f, 28.0f, 24.0f}, headlight_col);
    AppendBox(m, {295.0f,  55.0f, head_z}, {16.0f, 28.0f, 24.0f}, headlight_col);
    if (model_id < 3u) {
        AppendBox(m, {322.0f, 0.0f, 28.0f}, {28.0f, 178.0f, 28.0f}, chassis_col);  // cowcatcher
    }

    return m;
}

MeshData ProceduralModels::BuildWagonMesh(uint8_t cargo_slot) {
    MeshData m;
    const Vec3f chassis_col{0.18f, 0.19f, 0.21f};
    const Vec3f tire_col{0.24f, 0.25f, 0.28f};
    const Vec3f hub_col{0.66f, 0.68f, 0.72f};
    const Vec3f wood_col{0.46f, 0.30f, 0.18f};

    AppendBox(m, {0.0f, 0.0f, 46.0f}, {530.0f, 192.0f, 24.0f}, chassis_col);
    AppendWheelPair(m, -190.0f, 82.0f, 22.0f, 16.0f, tire_col, hub_col);
    AppendWheelPair(m, -120.0f, 82.0f, 22.0f, 16.0f, tire_col, hub_col);
    AppendWheelPair(m,  120.0f, 82.0f, 22.0f, 16.0f, tire_col, hub_col);
    AppendWheelPair(m,  190.0f, 82.0f, 22.0f, 16.0f, tire_col, hub_col);

    if (cargo_slot == 0u) {
        // Passenger coach: more window detail, roof, doors
        AppendBox(m, {0.0f, 0.0f, 130.0f}, {505.0f, 202.0f, 146.0f}, {0.18f, 0.42f, 0.78f});
        AppendBox(m, {0.0f, 0.0f, 150.0f}, {509.0f, 206.0f, 46.0f}, {0.92f, 0.92f, 0.86f});
        for (int w = -3; w <= 3; ++w) {
            AppendBox(m, {static_cast<float>(w) * 64.0f, 0.0f, 152.0f}, {40.0f, 210.0f, 38.0f}, {0.16f, 0.26f, 0.38f});
        }
        // Door
        AppendBox(m, {-220.0f, 0.0f, 140.0f}, {50.0f, 210.0f, 80.0f}, {0.30f, 0.32f, 0.36f});
        AppendBox(m, {0.0f, 0.0f, 210.0f}, {510.0f, 208.0f, 20.0f}, {0.72f, 0.74f, 0.78f});
    } else if (cargo_slot == 3u) {
        // Tank wagon: cylinder + access ladder + end caps emphasis
        AppendCylinderX(m, {0.0f, 0.0f, 132.0f}, 80.0f, 480.0f, 16, {0.82f, 0.84f, 0.86f});
        AppendCylinderZ(m, {0.0f, 0.0f, 205.0f}, 30.0f, 30.0f, 28.0f, 10, chassis_col);
        AppendBox(m, {0.0f, 0.0f, 220.0f}, {340.0f, 48.0f, 10.0f}, hub_col);
        // Ladder
        for (int r = 0; r < 5; ++r) {
            AppendBox(m, {200.0f, 90.0f, 80.0f + static_cast<float>(r) * 25.0f}, {8.0f, 8.0f, 18.0f}, chassis_col);
        }
        AppendBox(m, {200.0f, 90.0f, 140.0f}, {8.0f, 8.0f, 140.0f}, chassis_col);
    } else if (cargo_slot == 7u) {
        // Wood / open freight with stacked logs
        AppendBox(m, {0.0f, 0.0f, 66.0f}, {495.0f, 196.0f, 22.0f}, wood_col);
        for (int s = -2; s <= 2; ++s) {
            const float sx = static_cast<float>(s) * 105.0f;
            AppendBox(m, {sx, -94.0f, 130.0f}, {14.0f, 14.0f, 110.0f}, chassis_col);
            AppendBox(m, {sx,  94.0f, 130.0f}, {14.0f, 14.0f, 110.0f}, chassis_col);
        }
        AppendCylinderX(m, {0.0f, -44.0f, 108.0f}, 36.0f, 470.0f, 12, {0.56f, 0.36f, 0.20f});
        AppendCylinderX(m, {0.0f,  44.0f, 108.0f}, 36.0f, 470.0f, 12, {0.52f, 0.33f, 0.18f});
        AppendCylinderX(m, {0.0f,   0.0f, 155.0f}, 36.0f, 470.0f, 12, {0.60f, 0.40f, 0.22f});
        // Extra top log for better recognition
        AppendCylinderX(m, {0.0f, 0.0f, 190.0f}, 28.0f, 420.0f, 10, {0.58f, 0.38f, 0.21f});
    } else if (cargo_slot == 1u || cargo_slot == 8u) {
        // Open hopper / bulk with ribs and visible load
        AppendBox(m, {0.0f, 0.0f, 112.0f}, {495.0f, 196.0f, 110.0f}, {0.54f, 0.28f, 0.20f});
        for (int r = -2; r <= 2; ++r) {
            AppendBox(m, {static_cast<float>(r) * 95.0f, 0.0f, 112.0f}, {16.0f, 206.0f, 112.0f}, {0.42f, 0.20f, 0.14f});
        }
        const Vec3f load_col = (cargo_slot == 1u) ? Vec3f{0.14f, 0.15f, 0.17f} : Vec3f{0.52f, 0.30f, 0.24f};
        AppendBox(m, {0.0f, 0.0f, 170.0f}, {460.0f, 170.0f, 36.0f}, load_col);
        // Side stakes
        for (float x : {-200.0f, 0.0f, 200.0f}) {
            AppendBox(m, {x, -100.0f, 140.0f}, {8.0f, 8.0f, 50.0f}, chassis_col);
            AppendBox(m, {x,  100.0f, 140.0f}, {8.0f, 8.0f, 50.0f}, chassis_col);
        }
    } else {
        // Covered / box wagon with pitched roof
        AppendBox(m, {0.0f, 0.0f, 130.0f}, {498.0f, 200.0f, 145.0f}, {0.74f, 0.26f, 0.22f});
        AppendPitchedRoof(m, {0.0f, 0.0f, 205.0f}, 504.0f, 206.0f, 28.0f, {0.48f, 0.48f, 0.52f});
        // Side doors
        AppendBox(m, {0.0f, 0.0f, 140.0f}, {80.0f, 204.0f, 90.0f}, {0.55f, 0.35f, 0.28f});
    }

    return m;
}

MeshData ProceduralModels::BuildDepotMesh() {
    MeshData m;
    const Vec3f brick_col{0.66f, 0.30f, 0.24f};
    const Vec3f trim_col{0.82f, 0.80f, 0.76f};
    const Vec3f roof_col{0.34f, 0.38f, 0.42f};
    const Vec3f door_col{0.18f, 0.20f, 0.22f};

    AppendBox(m, {0.0f, -240.0f, 180.0f}, {860.0f, 60.0f, 360.0f}, brick_col);
    AppendBox(m, {0.0f,  240.0f, 180.0f}, {860.0f, 60.0f, 360.0f}, brick_col);
    AppendBox(m, {-400.0f, 0.0f, 180.0f}, {60.0f, 440.0f, 360.0f}, brick_col);
    AppendBox(m, {415.0f, 0.0f, 145.0f}, {20.0f, 340.0f, 290.0f}, door_col);
    AppendBox(m, {420.0f, 0.0f, 315.0f}, {36.0f, 440.0f, 36.0f}, trim_col);
    AppendPitchedRoof(m, {0.0f, 0.0f, 360.0f}, 920.0f, 580.0f, 165.0f, roof_col);
    return m;
}

MeshData ProceduralModels::BuildStationMesh() {
    MeshData m;
    const Vec3f stone_col{0.76f, 0.74f, 0.69f};
    const Vec3f stripe_col{0.94f, 0.80f, 0.20f};
    const Vec3f canopy_col{0.22f, 0.48f, 0.78f};
    const Vec3f post_col{0.30f, 0.32f, 0.36f};

    AppendBox(m, {0.0f, 0.0f, 45.0f}, {1320.0f, 380.0f, 90.0f}, stone_col);
    AppendBox(m, {0.0f, -182.0f, 92.0f}, {1320.0f, 24.0f, 8.0f}, stripe_col);

    for (int i = -1; i <= 1; i += 2) {
        const float px = static_cast<float>(i) * 440.0f;
        AppendBox(m, {px, -90.0f, 190.0f}, {28.0f, 28.0f, 200.0f}, post_col);
        AppendBox(m, {px,  90.0f, 190.0f}, {28.0f, 28.0f, 200.0f}, post_col);
    }
    AppendPitchedRoof(m, {0.0f, 0.0f, 290.0f}, 1160.0f, 340.0f, 95.0f, canopy_col);
    return m;
}

MeshData ProceduralModels::BuildWaypointMarkerMesh() {
    MeshData m;
    const Vec3f steel{0.20f, 0.23f, 0.25f};
    const Vec3f enamel{0.86f, 0.85f, 0.77f};
    const Vec3f lettering{0.10f, 0.12f, 0.13f};
    const Vec3f warning{0.91f, 0.68f, 0.16f};

    // Compact rail-side marker: two galvanized legs, an enamel name board,
    // and a high-contrast lower band. Track geometry remains unobstructed.
    AppendCylinderZ(m, {-150.0f, 0.0f, 0.0f}, 14.0f, 11.0f, 295.0f, 8, steel);
    AppendCylinderZ(m, { 150.0f, 0.0f, 0.0f}, 14.0f, 11.0f, 295.0f, 8, steel);
    AppendBox(m, {0.0f, 0.0f, 286.0f}, {430.0f, 34.0f, 174.0f}, enamel);
    AppendBox(m, {0.0f, -18.0f, 225.0f}, {420.0f, 8.0f, 22.0f}, warning);
    // Raised dark bars evoke a legible destination glyph without baking a
    // language-specific label into the native-world fallback model.
    AppendBox(m, {-58.0f, -21.0f, 300.0f}, {176.0f, 8.0f, 16.0f}, lettering);
    AppendBox(m, { 62.0f, -21.0f, 270.0f}, {168.0f, 8.0f, 16.0f}, lettering);
    return m;
}

MeshData ProceduralModels::BuildDockMesh() {
    MeshData m;
    const Vec3f pier_col{0.42f, 0.32f, 0.22f};
    const Vec3f edge_col{0.26f, 0.27f, 0.28f};
    const Vec3f roof_col{0.30f, 0.34f, 0.38f};
    const Vec3f steel_col{0.24f, 0.26f, 0.29f};
    // Quay slab projects from the shoreline toward the water; the instance yaw
    // comes from OpenTTD's native dock direction.
    AppendBox(m, {170.0f, 0.0f, 28.0f}, {720.0f, 520.0f, 56.0f}, pier_col);
    AppendBox(m, {170.0f, -258.0f, 60.0f}, {730.0f, 28.0f, 32.0f}, edge_col);
    AppendBox(m, {170.0f,  258.0f, 60.0f}, {730.0f, 28.0f, 32.0f}, edge_col);
    AppendBox(m, {-230.0f, 0.0f, 118.0f}, {250.0f, 340.0f, 180.0f}, {0.68f, 0.52f, 0.32f});
    AppendPitchedRoof(m, {-230.0f, 0.0f, 208.0f}, 270.0f, 360.0f, 72.0f, roof_col);
    AppendCylinderZ(m, {420.0f, 70.0f, 56.0f}, 24.0f, 24.0f, 250.0f, 10, steel_col);
    AppendBox(m, {420.0f, 70.0f, 300.0f}, {300.0f, 36.0f, 30.0f}, steel_col);
    AppendCylinderZ(m, {530.0f, 70.0f, 230.0f}, 12.0f, 12.0f, 145.0f, 8, steel_col);
    AppendBox(m, {550.0f, 70.0f, 82.0f}, {12.0f, 12.0f, 115.0f}, edge_col);
    return m;
}

MeshData ProceduralModels::BuildAirportMesh() {
    MeshData m;
    const Vec3f asphalt{0.20f, 0.22f, 0.23f};
    const Vec3f concrete{0.48f, 0.49f, 0.47f};
    const Vec3f terminal{0.72f, 0.69f, 0.60f};
    const Vec3f glass{0.20f, 0.37f, 0.48f};
    const Vec3f marking{0.93f, 0.91f, 0.80f};
    // Readable fallback airfield footprint. Native airport type/rotation select
    // the tile's overall scale and orientation; NewGRF layouts remain unknown.
    AppendBox(m, {0.0f, 0.0f, 18.0f}, {3600.0f, 2800.0f, 36.0f}, concrete);
    AppendBox(m, {0.0f, -660.0f, 42.0f}, {3400.0f, 520.0f, 20.0f}, asphalt);
    for (int32_t stripe = -5; stripe <= 5; ++stripe)
        AppendBox(m, {static_cast<float>(stripe) * 280.0f, -660.0f, 54.0f}, {150.0f, 28.0f, 4.0f}, marking);
    AppendBox(m, {-740.0f, 500.0f, 150.0f}, {1180.0f, 720.0f, 260.0f}, terminal);
    AppendBox(m, {-740.0f, 500.0f, 270.0f}, {1200.0f, 740.0f, 28.0f}, asphalt);
    AppendBox(m, {-740.0f, 132.0f, 172.0f}, {1020.0f, 24.0f, 108.0f}, glass);
    AppendBox(m, {-740.0f, 870.0f, 132.0f}, {1340.0f, 280.0f, 220.0f}, concrete);
    AppendBox(m, {40.0f, 820.0f, 290.0f}, {320.0f, 300.0f, 560.0f}, terminal);
    AppendBox(m, {40.0f, 820.0f, 585.0f}, {360.0f, 340.0f, 30.0f}, glass);
    AppendBox(m, {0.0f, 820.0f, 900.0f}, {36.0f, 36.0f, 600.0f}, concrete);
    return m;
}

MeshData ProceduralModels::BuildSignalPostMesh(bool green_aspect) {
    MeshData m;
    const Vec3f post_col{0.28f, 0.30f, 0.34f};
    const Vec3f lamp_col = green_aspect ? Vec3f{0.14f, 0.96f, 0.30f} : Vec3f{0.98f, 0.16f, 0.16f};

    AppendCylinderZ(m, {0.0f, 0.0f, 0.0f}, 16.0f, 12.0f, 280.0f, 8, post_col);
    AppendBox(m, {0.0f, 0.0f, 275.0f}, {44.0f, 52.0f, 95.0f}, {0.16f, 0.16f, 0.18f});
    AppendBox(m, {20.0f, 0.0f, 278.0f}, {16.0f, 36.0f, 36.0f}, lamp_col);
    return m;
}

MeshData ProceduralModels::BuildSemaphoreSignalMesh(bool green_aspect) {
    MeshData m;
    const Vec3f post_col{0.22f, 0.24f, 0.27f};
    const Vec3f arm_col{0.92f, 0.89f, 0.77f};
    AppendCylinderZ(m, {0.0f, 0.0f, 0.0f}, 17.0f, 12.0f, 290.0f, 10, post_col);
    AppendBox(m, {0.0f, 0.0f, 280.0f}, {58.0f, 54.0f, 34.0f}, {0.25f, 0.27f, 0.29f});
    // Mechanical semaphore arm is horizontal for stop and raised for clear.
    // A high-contrast band keeps the state readable from the isometric camera.
    if (green_aspect) {
        const size_t arm_start = m.positions.size();
        constexpr Vec3f hinge{0.0f, 0.0f, 280.0f};
        AppendBox(m, {70.0f, 0.0f, 280.0f}, {138.0f, 22.0f, 22.0f}, arm_col);
        RotateMeshRangeAroundY(m, arm_start, hinge, -0.785398163f);
        const size_t tip_start = m.positions.size();
        AppendBox(m, {128.0f, 0.0f, 280.0f}, {30.0f, 25.0f, 26.0f}, {0.18f, 0.74f, 0.28f});
        RotateMeshRangeAroundY(m, tip_start, hinge, -0.785398163f);
    } else {
        AppendBox(m, {80.0f, 0.0f, 342.0f}, {160.0f, 24.0f, 22.0f}, arm_col);
        AppendBox(m, {128.0f, 0.0f, 342.0f}, {54.0f, 27.0f, 24.0f}, {0.86f, 0.12f, 0.08f});
    }
    AppendBox(m, {-26.0f, 0.0f, 268.0f}, {32.0f, 18.0f, 18.0f}, {0.52f, 0.42f, 0.20f});
    return m;
}

MeshData ProceduralModels::BuildTownHouseMesh(uint32_t variant) {
    MeshData m;
    const uint32_t v = variant % 6u;
    const Vec3f foundation_col{0.48f, 0.46f, 0.42f};
    const Vec3f brick_col{0.68f, 0.32f, 0.24f};
    const Vec3f slate_col{0.28f, 0.31f, 0.36f};
    const Vec3f terra_col{0.58f, 0.28f, 0.20f};
    const Vec3f win_col{0.22f, 0.34f, 0.48f};
    const Vec3f trim_col{0.90f, 0.89f, 0.85f};
    const Vec3f door_col{0.34f, 0.22f, 0.16f};

    // Keep the foundation within the building footprint. The native world
    // owns the surrounding ground cover; a large lawn slab makes every house
    // look like a detached model placed on a floating green display base.
    AppendBox(m, {0.0f, 0.0f, 6.0f}, {462.0f, 382.0f, 12.0f}, foundation_col);

    if (v == 0u) {
        // White-washed cottage with timber trim, windows, porch, terracotta pitched roof & chimney
        AppendBox(m, {0.0f, 0.0f, 120.0f}, {400.0f, 330.0f, 220.0f}, {0.90f, 0.88f, 0.82f});
        // Ground-floor windows sit on the four wall planes rather than
        // spanning the building depth as oversized colored slabs.
        for (int wx : {-1, 1}) {
            const float x = static_cast<float>(wx) * 105.0f;
            AppendFacadeWindow(m, x, 165.0f, 132.0f, 68.0f, 78.0f, false, 1.0f, trim_col, win_col);
            AppendFacadeWindow(m, x, -165.0f, 132.0f, 68.0f, 78.0f, false, -1.0f, trim_col, win_col);
        }
        AppendFacadeWindow(m, -200.0f, 0.0f, 132.0f, 72.0f, 78.0f, true, -1.0f, trim_col, win_col);
        AppendFacadeWindow(m, 200.0f, 0.0f, 132.0f, 72.0f, 78.0f, true, 1.0f, trim_col, win_col);
        AppendBox(m, {0.0f, 168.0f, 80.0f}, {64.0f, 18.0f, 130.0f}, door_col);
        AppendBox(m, {0.0f, 194.0f, 18.0f}, {100.0f, 54.0f, 18.0f}, foundation_col);
        AppendPitchedRoof(m, {0.0f, 0.0f, 230.0f}, 440.0f, 370.0f, 135.0f, terra_col);
        AppendBox(m, {-115.0f, 60.0f, 325.0f}, {48.0f, 48.0f, 95.0f}, brick_col);
        AppendBox(m, {-115.0f, 60.0f, 375.0f}, {60.0f, 60.0f, 14.0f}, trim_col);
    } else if (v == 1u) {
        // Red-brick terraced townhouse pair (Sonnville's iconic rows)
        for (int side = -1; side <= 1; side += 2) {
            const float bx = static_cast<float>(side) * 145.0f;
            AppendBox(m, {bx, 0.0f, 160.0f}, {250.0f, 340.0f, 300.0f}, brick_col);
            // Stone foundation plinth
            AppendBox(m, {bx, 0.0f, 28.0f}, {258.0f, 348.0f, 32.0f}, {0.66f, 0.65f, 0.62f});
            // Ground & upper floor windows with white sills/frames
            for (int f = 0; f < 2; ++f) {
                const float wz = 115.0f + static_cast<float>(f) * 115.0f;
                for (float wx : {-52.0f, 52.0f}) {
                    AppendFacadeWindow(m, bx + wx, 170.0f, wz, 48.0f, 58.0f, false, 1.0f, trim_col, win_col);
                    AppendFacadeWindow(m, bx + wx, -170.0f, wz, 48.0f, 58.0f, false, -1.0f, trim_col, win_col);
                }
            }
            AppendFacadeWindow(m, bx - 125.0f, 0.0f, 155.0f, 62.0f, 72.0f, true, -1.0f, trim_col, win_col);
            AppendFacadeWindow(m, bx + 125.0f, 0.0f, 155.0f, 62.0f, 72.0f, true, 1.0f, trim_col, win_col);
            AppendBox(m, {bx, 174.0f, 75.0f}, {56.0f, 16.0f, 118.0f}, door_col);
            AppendPitchedRoof(m, {bx, 0.0f, 310.0f}, 270.0f, 380.0f, 115.0f, slate_col);
            AppendBox(m, {bx, -85.0f, 405.0f}, {44.0f, 44.0f, 75.0f}, brick_col);
        }
    } else if (v == 2u) {
        // Red-brick corner manor house with quoins, windows, eaves & chimney
        AppendBox(m, {0.0f, 0.0f, 200.0f}, {440.0f, 390.0f, 380.0f}, {0.72f, 0.36f, 0.28f});
        AppendBox(m, {0.0f, 0.0f, 30.0f}, {452.0f, 402.0f, 36.0f}, {0.68f, 0.67f, 0.64f});
        for (int f = 0; f < 2; ++f) {
            const float wz = 130.0f + static_cast<float>(f) * 135.0f;
            for (int wx = -1; wx <= 1; ++wx) {
                const float x = static_cast<float>(wx) * 125.0f;
                AppendFacadeWindow(m, x, 195.0f, wz, 58.0f, 68.0f, false, 1.0f, trim_col, win_col);
                AppendFacadeWindow(m, x, -195.0f, wz, 58.0f, 68.0f, false, -1.0f, trim_col, win_col);
            }
        }
        for (float y : {-110.0f, 110.0f}) {
            AppendFacadeWindow(m, -220.0f, y, 190.0f, 58.0f, 68.0f, true, -1.0f, trim_col, win_col);
            AppendFacadeWindow(m, 220.0f, y, 190.0f, 58.0f, 68.0f, true, 1.0f, trim_col, win_col);
        }
        AppendPitchedRoof(m, {0.0f, 0.0f, 390.0f}, 480.0f, 430.0f, 135.0f, slate_col);
        AppendBox(m, {120.0f, -70.0f, 490.0f}, {52.0f, 52.0f, 90.0f}, brick_col);
    } else if (v == 3u) {
        // Corner shop with a recessed glazed storefront, upper residence and
        // a stone parapet. The shopfront sits in the facade instead of reading
        // as a colored slab pasted across the whole building.
        const Vec3f limestone{0.72f, 0.67f, 0.57f};
        const Vec3f shopGlass{0.12f, 0.25f, 0.31f};
        const Vec3f canopy{0.58f, 0.20f, 0.14f};
        AppendBox(m, {0.0f, 0.0f, 145.0f}, {410.0f, 350.0f, 278.0f}, limestone);
        AppendBox(m, {0.0f, 176.0f, 77.0f}, {280.0f, 10.0f, 128.0f}, shopGlass);
        AppendBox(m, {0.0f, 183.0f, 145.0f}, {304.0f, 24.0f, 18.0f}, trim_col);
        AppendBox(m, {0.0f, 205.0f, 158.0f}, {318.0f, 76.0f, 20.0f}, canopy);
        AppendBox(m, {-165.0f, 180.0f, 75.0f}, {44.0f, 18.0f, 134.0f}, door_col);
        for (float x : {-112.0f, 0.0f, 112.0f}) {
            AppendFacadeWindow(m, x, -176.0f, 222.0f, 58.0f, 70.0f, false, -1.0f, trim_col, win_col);
        }
        AppendFacadeWindow(m, -205.0f, 0.0f, 220.0f, 62.0f, 72.0f, true, -1.0f, trim_col, win_col);
        AppendFacadeWindow(m, 205.0f, 0.0f, 220.0f, 62.0f, 72.0f, true, 1.0f, trim_col, win_col);
        AppendBox(m, {0.0f, 0.0f, 292.0f}, {438.0f, 378.0f, 18.0f}, {0.38f, 0.36f, 0.33f});
        AppendBox(m, {0.0f, 0.0f, 312.0f}, {430.0f, 370.0f, 22.0f}, limestone);
    } else if (v == 4u) {
        // Three-storey walk-up apartment block with repeated sash windows,
        // stone string courses, a shared entry and a shallow hipped roof.
        const Vec3f plaster{0.76f, 0.69f, 0.57f};
        const Vec3f course{0.60f, 0.56f, 0.48f};
        AppendBox(m, {0.0f, 0.0f, 250.0f}, {420.0f, 360.0f, 480.0f}, plaster);
        AppendBox(m, {0.0f, 0.0f, 38.0f}, {432.0f, 372.0f, 28.0f}, course);
        for (int floor = 0; floor < 3; ++floor) {
            const float z = 125.0f + static_cast<float>(floor) * 142.0f;
            for (float x : {-130.0f, 0.0f, 130.0f}) {
                AppendFacadeWindow(m, x, 180.0f, z, 58.0f, 82.0f, false, 1.0f, trim_col, win_col);
                AppendFacadeWindow(m, x, -180.0f, z, 58.0f, 82.0f, false, -1.0f, trim_col, win_col);
            }
            AppendBox(m, {0.0f, 0.0f, z + 69.0f}, {420.0f, 366.0f, 10.0f}, course);
        }
        AppendBox(m, {0.0f, 0.0f, 500.0f}, {448.0f, 388.0f, 24.0f}, course);
        AppendBox(m, {0.0f, 0.0f, 522.0f}, {406.0f, 348.0f, 20.0f}, slate_col);
        AppendBox(m, {0.0f, 184.0f, 73.0f}, {70.0f, 16.0f, 118.0f}, door_col);
        AppendBox(m, {150.0f, -80.0f, 548.0f}, {62.0f, 58.0f, 72.0f}, brick_col);
    } else {
        // Compact modern office/residential block with a glazed curtain wall,
        // projecting floor bands and a planted roof deck.
        const Vec3f concrete{0.55f, 0.58f, 0.56f};
        const Vec3f glass{0.12f, 0.30f, 0.38f};
        const Vec3f metal{0.30f, 0.34f, 0.36f};
        AppendBox(m, {0.0f, 0.0f, 300.0f}, {410.0f, 350.0f, 580.0f}, concrete);
        for (int floor = 0; floor < 5; ++floor) {
            const float z = 92.0f + static_cast<float>(floor) * 112.0f;
            AppendBox(m, {0.0f, 179.0f, z}, {390.0f, 12.0f, 78.0f}, glass);
            AppendBox(m, {0.0f, -179.0f, z}, {390.0f, 12.0f, 78.0f}, glass);
            AppendBox(m, {0.0f, 0.0f, z + 48.0f}, {432.0f, 372.0f, 16.0f}, metal);
        }
        for (float x : {-195.0f, 195.0f}) {
            AppendBox(m, {x, 0.0f, 300.0f}, {24.0f, 370.0f, 600.0f}, concrete);
        }
        AppendBox(m, {0.0f, 0.0f, 604.0f}, {448.0f, 388.0f, 24.0f}, metal);
        AppendBox(m, {0.0f, 0.0f, 624.0f}, {352.0f, 284.0f, 18.0f}, {0.18f, 0.34f, 0.20f});
        AppendBox(m, {0.0f, 182.0f, 58.0f}, {92.0f, 16.0f, 104.0f}, glass);
    }
    return m;
}

MeshData ProceduralModels::BuildIndustryMesh(uint8_t cargo_slot) {
    MeshData m;
    if (cargo_slot == 1u || cargo_slot == 8u) {
        const Vec3f pile_col = (cargo_slot == 1u) ? Vec3f{0.16f, 0.17f, 0.19f} : Vec3f{0.52f, 0.26f, 0.20f};
        AppendBox(m, {-220.0f, 0.0f, 180.0f}, {460.0f, 380.0f, 360.0f}, {0.50f, 0.48f, 0.45f});
        AppendPitchedRoof(m, {-220.0f, 0.0f, 360.0f}, 480.0f, 400.0f, 90.0f, {0.32f, 0.34f, 0.38f});
        AppendBox(m, {180.0f, -150.0f, 340.0f}, {160.0f, 160.0f, 680.0f}, {0.36f, 0.38f, 0.40f});
        AppendCylinderZ(m, {220.0f, 220.0f, 0.0f}, 240.0f, 40.0f, 220.0f, 10, pile_col);
    } else if (cargo_slot == 7u) {
        AppendBox(m, {-120.0f, 0.0f, 130.0f}, {560.0f, 340.0f, 260.0f}, {0.60f, 0.38f, 0.22f});
        AppendPitchedRoof(m, {-120.0f, 0.0f, 260.0f}, 580.0f, 370.0f, 110.0f, {0.40f, 0.28f, 0.20f});
        AppendCylinderX(m, {260.0f, 120.0f, 60.0f}, 55.0f, 360.0f, 10, {0.56f, 0.36f, 0.20f});
    } else if (cargo_slot == 6u) {
        AppendBox(m, {-160.0f, 0.0f, 150.0f}, {480.0f, 360.0f, 300.0f}, {0.76f, 0.22f, 0.18f});
        AppendPitchedRoof(m, {-160.0f, 0.0f, 300.0f}, 500.0f, 380.0f, 120.0f, {0.40f, 0.36f, 0.34f});
        AppendCylinderZ(m, {250.0f, 120.0f, 0.0f}, 115.0f, 115.0f, 480.0f, 12, {0.86f, 0.86f, 0.82f});
    } else if (cargo_slot == 9u) {
        // Steel Mill: blast furnace + hot-stove towers + rolling hall
        AppendBox(m, {-150.0f, 0.0f, 170.0f}, {520.0f, 440.0f, 340.0f}, {0.42f, 0.36f, 0.34f});
        AppendPitchedRoof(m, {-150.0f, 0.0f, 340.0f}, 540.0f, 460.0f, 95.0f, {0.26f, 0.28f, 0.32f});
        AppendCylinderZ(m, {220.0f, -120.0f, 0.0f}, 110.0f, 80.0f, 520.0f, 12, {0.34f, 0.36f, 0.40f});
        AppendCylinderZ(m, {240.0f,  140.0f, 0.0f},  68.0f, 64.0f, 460.0f, 10, {0.64f, 0.30f, 0.22f});
        AppendCylinderZ(m, {100.0f,  160.0f, 0.0f},  58.0f, 54.0f, 430.0f, 10, {0.64f, 0.30f, 0.22f});
    } else if (cargo_slot == 2u) {
        // Power Station: twin hyperboloid cooling towers + turbine hall
        AppendBox(m, {-180.0f, 0.0f, 140.0f}, {420.0f, 380.0f, 280.0f}, {0.58f, 0.56f, 0.52f});
        AppendCylinderZ(m, {200.0f, -150.0f, 0.0f}, 135.0f, 92.0f, 440.0f, 14, {0.72f, 0.72f, 0.70f});
        AppendCylinderZ(m, {200.0f,  150.0f, 0.0f}, 135.0f, 92.0f, 440.0f, 14, {0.72f, 0.72f, 0.70f});
    } else {
        AppendBox(m, {0.0f, 0.0f, 180.0f}, {740.0f, 520.0f, 360.0f}, {0.56f, 0.52f, 0.48f});
        AppendPitchedRoof(m, {0.0f, 0.0f, 360.0f}, 760.0f, 540.0f, 100.0f, {0.36f, 0.38f, 0.42f});
        AppendCylinderZ(m, {-220.0f, -200.0f, 360.0f}, 48.0f, 34.0f, 360.0f, 10, {0.38f, 0.34f, 0.32f});
        AppendCylinderZ(m, { 220.0f, -200.0f, 360.0f}, 48.0f, 34.0f, 360.0f, 10, {0.38f, 0.34f, 0.32f});
    }
    return m;
}

MeshData ProceduralModels::BuildTreeMesh() {
    MeshData m;
    // Tapered bark trunk and overlapping rounded evergreen crowns.
    AppendCylinderZ(m, {0.0f, 0.0f, 0.0f}, 34.0f, 20.0f, 185.0f, 8, {0.40f, 0.26f, 0.15f});
    AppendEllipsoid(m, {0.0f, 0.0f, 235.0f}, {142.0f, 128.0f, 186.0f}, 24, 12, {0.14f, 0.39f, 0.14f});
    AppendEllipsoid(m, {-54.0f, 34.0f, 288.0f}, {103.0f, 92.0f, 128.0f}, 20, 10, {0.18f, 0.46f, 0.16f});
    AppendEllipsoid(m, {48.0f, -32.0f, 326.0f}, {94.0f, 88.0f, 116.0f}, 20, 10, {0.22f, 0.50f, 0.18f});
    return m;
}

MeshData ProceduralModels::BuildBusMesh() {
    MeshData m;
    const Vec3f chassis_col{0.18f, 0.19f, 0.22f};
    const Vec3f tire_col{0.14f, 0.15f, 0.17f};
    const Vec3f hub_col{0.78f, 0.80f, 0.84f};
    const Vec3f body_col{0.94f, 0.70f, 0.16f};
    const Vec3f stripe_col{0.16f, 0.40f, 0.84f};
    const Vec3f win_col{0.14f, 0.24f, 0.36f};
    const Vec3f roof_col{0.94f, 0.94f, 0.90f};
    const Vec3f bumper_col{0.26f, 0.28f, 0.32f};

    // Undercarriage chassis + 4 cylindrical rubber tires with alloy hubs
    AppendBox(m, {0.0f, 0.0f, 36.0f}, {430.0f, 166.0f, 20.0f}, chassis_col);
    AppendWheelPair(m, -142.0f, 84.0f, 28.0f, 22.0f, tire_col, hub_col);
    AppendWheelPair(m,  142.0f, 84.0f, 28.0f, 22.0f, tire_col, hub_col);

    // Lower body & front/rear bumpers
    AppendBox(m, {-6.0f, 0.0f, 108.0f}, {430.0f, 180.0f, 124.0f}, body_col);
    AppendBox(m, {214.0f, 0.0f, 44.0f}, {16.0f, 184.0f, 24.0f}, bumper_col);
    AppendBox(m, {-224.0f, 0.0f, 44.0f}, {16.0f, 184.0f, 24.0f}, bumper_col);

    // Transit livery stripe & lower grille
    AppendBox(m, {-6.0f, 0.0f, 76.0f}, {434.0f, 184.0f, 22.0f}, stripe_col);
    AppendBox(m, {212.0f, 0.0f, 64.0f}, {8.0f, 96.0f, 20.0f}, chassis_col);

    // Recessed panoramic side windows with mullions & wrap-around front windshield
    for (int w = -2; w <= 2; ++w) {
        const float wx = static_cast<float>(w) * 72.0f - 12.0f;
        AppendBox(m, {wx, 0.0f, 134.0f}, {58.0f, 185.0f, 46.0f}, win_col);
    }
    AppendBox(m, {202.0f, 0.0f, 130.0f}, {20.0f, 162.0f, 52.0f}, win_col);
    // Glowing destination LED board above windshield
    AppendBox(m, {205.0f, 0.0f, 164.0f}, {14.0f, 120.0f, 14.0f}, {1.0f, 0.78f, 0.18f});

    // Side mirrors
    AppendBox(m, {196.0f, -98.0f, 128.0f}, {16.0f, 14.0f, 26.0f}, bumper_col);
    AppendBox(m, {196.0f,  98.0f, 128.0f}, {16.0f, 14.0f, 26.0f}, bumper_col);

    // Roof + HVAC air-conditioning pods
    AppendBox(m, {-6.0f, 0.0f, 174.0f}, {410.0f, 164.0f, 12.0f}, roof_col);
    AppendBox(m, {-75.0f, 0.0f, 186.0f}, {110.0f, 108.0f, 18.0f}, {0.82f, 0.84f, 0.86f});
    AppendBox(m, { 75.0f, 0.0f, 186.0f}, { 90.0f, 100.0f, 16.0f}, {0.82f, 0.84f, 0.86f});

    // Headlights (amber/white) & Taillights (red)
    AppendBox(m, {214.0f, -66.0f, 64.0f}, {8.0f, 28.0f, 16.0f}, {1.0f, 0.96f, 0.65f});
    AppendBox(m, {214.0f,  66.0f, 64.0f}, {8.0f, 28.0f, 16.0f}, {1.0f, 0.96f, 0.65f});
    AppendBox(m, {-222.0f, -66.0f, 70.0f}, {8.0f, 24.0f, 18.0f}, {0.95f, 0.14f, 0.14f});
    AppendBox(m, {-222.0f,  66.0f, 70.0f}, {8.0f, 24.0f, 18.0f}, {0.95f, 0.14f, 0.14f});
    return m;
}

MeshData ProceduralModels::BuildTruckMesh(uint8_t cargo_slot) {
    MeshData m;
    const Vec3f chassis_col{0.18f, 0.19f, 0.22f};
    const Vec3f tire_col{0.14f, 0.15f, 0.17f};
    const Vec3f hub_col{0.76f, 0.78f, 0.82f};
    const Vec3f cab_col{0.80f, 0.22f, 0.18f};
    const Vec3f win_col{0.14f, 0.24f, 0.36f};
    const Vec3f cargo_col = (cargo_slot == 1u)
        ? Vec3f{0.24f, 0.26f, 0.30f}
        : Vec3f{0.62f, 0.46f, 0.26f};

    // Chassis + fuel tanks + 6 cylindrical rubber tires with metallic rims
    AppendBox(m, {0.0f, 0.0f, 40.0f}, {440.0f, 162.0f, 22.0f}, chassis_col);
    AppendWheelPair(m,  148.0f, 82.0f, 28.0f, 22.0f, tire_col, hub_col);
    AppendWheelPair(m,  -75.0f, 82.0f, 28.0f, 24.0f, tire_col, hub_col);
    AppendWheelPair(m, -155.0f, 82.0f, 28.0f, 24.0f, tire_col, hub_col);
    AppendCylinderX(m, {40.0f, -84.0f, 44.0f}, 18.0f, 80.0f, 10, hub_col);
    AppendCylinderX(m, {40.0f,  84.0f, 44.0f}, 18.0f, 80.0f, 10, hub_col);

    // Detailed semi/lorry cab + chrome grille + headlights + windshield + side mirrors + exhaust stack
    AppendBox(m, {145.0f, 0.0f, 114.0f}, {132.0f, 174.0f, 130.0f}, cab_col);
    AppendBox(m, {212.0f, 0.0f, 76.0f}, {10.0f, 118.0f, 42.0f}, hub_col);
    AppendBox(m, {214.0f, 0.0f, 44.0f}, {14.0f, 180.0f, 20.0f}, hub_col);
    AppendBox(m, {196.0f, 0.0f, 136.0f}, {34.0f, 156.0f, 46.0f}, win_col);
    AppendBox(m, {145.0f, 0.0f, 136.0f}, {72.0f, 178.0f, 42.0f}, win_col);
    AppendBox(m, {212.0f, -68.0f, 64.0f}, {8.0f, 26.0f, 16.0f}, {1.0f, 0.96f, 0.65f});
    AppendBox(m, {212.0f,  68.0f, 64.0f}, {8.0f, 26.0f, 16.0f}, {1.0f, 0.96f, 0.65f});
    AppendCylinderZ(m, {72.0f, -80.0f, 95.0f}, 10.0f, 10.0f, 115.0f, 8, hub_col);

    // Ribbed cargo body + load
    AppendBox(m, {-85.0f, 0.0f, 108.0f}, {275.0f, 180.0f, 114.0f}, cargo_col);
    for (int r = -1; r <= 1; ++r) {
        AppendBox(m, {-85.0f + static_cast<float>(r) * 85.0f, 0.0f, 108.0f}, {14.0f, 186.0f, 114.0f}, chassis_col);
    }
    if (cargo_slot == 1u) {
        AppendBox(m, {-85.0f, 0.0f, 170.0f}, {245.0f, 152.0f, 24.0f}, {0.14f, 0.14f, 0.16f});
    }
    return m;
}

MeshData ProceduralModels::BuildShipMesh() {
    MeshData m;
    const Vec3f hull{0.08f, 0.16f, 0.24f};
    const Vec3f deck{0.78f, 0.72f, 0.56f};
    const Vec3f cabin{0.88f, 0.88f, 0.82f};
    const Vec3f glass{0.12f, 0.30f, 0.42f};
    const Vec3f trim{0.78f, 0.16f, 0.10f};

    // Long waterline hull, tapering bow, stern and upper deck.
    AppendBox(m, {-5.0f, 0.0f, 54.0f}, {500.0f, 150.0f, 48.0f}, hull);
    AppendTriUE5(m, {245.0f, -75.0f, 30.0f}, {245.0f, 75.0f, 30.0f},
        {345.0f, 0.0f, 43.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f}, {0.5f, 1.0f}, hull);
    AppendBox(m, {-8.0f, 0.0f, 82.0f}, {478.0f, 132.0f, 18.0f}, deck);
    AppendBox(m, {-18.0f, 0.0f, 118.0f}, {170.0f, 112.0f, 76.0f}, cabin);
    AppendBox(m, {8.0f, 0.0f, 136.0f}, {128.0f, 116.0f, 32.0f}, glass);
    AppendBox(m, {-18.0f, 0.0f, 160.0f}, {190.0f, 124.0f, 14.0f}, cabin);
    AppendBox(m, {-208.0f, 0.0f, 108.0f}, {112.0f, 122.0f, 48.0f}, trim);
    AppendCylinderZ(m, {-72.0f, 0.0f, 176.0f}, 12.0f, 12.0f, 58.0f, 8, {0.22f, 0.24f, 0.26f});
    AppendBox(m, {-65.0f, 0.0f, 211.0f}, {46.0f, 46.0f, 10.0f}, {0.92f, 0.72f, 0.18f});
    return m;
}

MeshData ProceduralModels::BuildAircraftMesh() {
    MeshData m;
    const Vec3f fuselage{0.82f, 0.84f, 0.86f};
    const Vec3f wing{0.72f, 0.75f, 0.78f};
    const Vec3f glass{0.08f, 0.18f, 0.30f};
    const Vec3f accent{0.78f, 0.12f, 0.10f};

    // Fuselage points along +X; swept main wing and tail provide clear silhouette from the 3D camera.
    AppendCylinderX(m, {0.0f, 0.0f, 124.0f}, 42.0f, 600.0f, 16, fuselage);
    AppendBox(m, {15.0f, 0.0f, 120.0f}, {225.0f, 980.0f, 28.0f}, wing);
    AppendBox(m, {-235.0f, 0.0f, 138.0f}, {122.0f, 338.0f, 22.0f}, wing);
    AppendBox(m, {-242.0f, 0.0f, 182.0f}, {82.0f, 28.0f, 112.0f}, accent);
    AppendBox(m, {235.0f, 0.0f, 146.0f}, {92.0f, 72.0f, 26.0f}, accent);
    AppendBox(m, {246.0f, 0.0f, 158.0f}, {66.0f, 56.0f, 18.0f}, glass);
    AppendBox(m, {18.0f, 0.0f, 166.0f}, {188.0f, 72.0f, 10.0f}, accent);
    // Twin engine nacelles below the wings.
    AppendCylinderX(m, {58.0f, -218.0f, 76.0f}, 25.0f, 144.0f, 12, {0.30f, 0.32f, 0.35f});
    AppendCylinderX(m, {58.0f, 218.0f, 76.0f}, 25.0f, 144.0f, 12, {0.30f, 0.32f, 0.35f});
    return m;
}

MeshData ProceduralModels::BuildRoadDepotMesh() {
    MeshData m;
    // Concrete pad + asphalt driveway apron extending along +X to meet the adjacent road curb
    AppendBox(m, {-20.0f, 0.0f, 8.0f}, {720.0f, 520.0f, 16.0f}, {0.66f, 0.67f, 0.64f});
    AppendBox(m, {545.0f, 0.0f, 10.0f}, {510.0f, 320.0f, 20.0f}, {0.30f, 0.32f, 0.35f});
    AppendBox(m, {0.0f, -190.0f, 130.0f}, {620.0f, 50.0f, 260.0f}, {0.36f, 0.48f, 0.64f});
    AppendBox(m, {0.0f,  190.0f, 130.0f}, {620.0f, 50.0f, 260.0f}, {0.36f, 0.48f, 0.64f});
    AppendBox(m, {-285.0f, 0.0f, 130.0f}, {50.0f, 340.0f, 260.0f}, {0.36f, 0.48f, 0.64f});
    AppendBox(m, {295.0f, 0.0f, 105.0f}, {20.0f, 280.0f, 210.0f}, {0.18f, 0.20f, 0.22f});
    AppendPitchedRoof(m, {0.0f, 0.0f, 260.0f}, 660.0f, 450.0f, 120.0f, {0.76f, 0.26f, 0.20f});
    return m;
}

MeshData ProceduralModels::BuildHQMesh() {
    MeshData m;
    AppendBox(m, {0.0f, 0.0f, 30.0f}, {1200.0f, 1200.0f, 60.0f}, {0.68f, 0.67f, 0.63f});
    AppendBox(m, {0.0f, 0.0f, 280.0f}, {720.0f, 720.0f, 480.0f}, {0.84f, 0.82f, 0.78f});
    for (int f = 1; f <= 3; ++f) {
        AppendBox(m, {0.0f, 0.0f, 110.0f + static_cast<float>(f) * 115.0f},
            {732.0f, 732.0f, 44.0f}, {0.20f, 0.40f, 0.66f});
    }
    AppendBox(m, {0.0f, 0.0f, 610.0f}, {460.0f, 460.0f, 180.0f}, {0.78f, 0.77f, 0.75f});
    AppendCylinderZ(m, {0.0f, 0.0f, 700.0f}, 18.0f, 8.0f, 240.0f, 8, {0.90f, 0.74f, 0.24f});
    return m;
}

MeshData ProceduralModels::BuildStadiumMesh() {
    MeshData m;
    const Vec3f pitch_a{0.18f, 0.56f, 0.16f};
    const Vec3f pitch_b{0.22f, 0.62f, 0.19f};
    const Vec3f line_col{0.96f, 0.96f, 0.96f};
    const Vec3f brick_col{0.68f, 0.30f, 0.22f};
    const Vec3f roof_col{0.26f, 0.38f, 0.28f};
    const Vec3f seat_col{0.80f, 0.76f, 0.70f};
    const Vec3f pylon_col{0.72f, 0.74f, 0.76f};

    // Mowed dual-tone green football pitch strips
    const int strips = 6;
    const float strip_w = 1260.0f / static_cast<float>(strips);
    for (int i = 0; i < strips; ++i) {
        const float sx = -630.0f + (static_cast<float>(i) + 0.5f) * strip_w;
        AppendBox(m, {sx, 0.0f, 14.0f}, {strip_w, 960.0f, 28.0f}, (i & 1) ? pitch_a : pitch_b);
    }

    // Crisp white touchlines, halfway line, penalty boxes, center circle & goalposts
    AppendBox(m, {0.0f, 0.0f, 30.0f}, {16.0f, 820.0f, 6.0f}, line_col);
    AppendBox(m, {0.0f, -410.0f, 30.0f}, {1100.0f, 16.0f, 6.0f}, line_col);
    AppendBox(m, {0.0f,  410.0f, 30.0f}, {1100.0f, 16.0f, 6.0f}, line_col);
    AppendBox(m, {-550.0f, 0.0f, 30.0f}, {16.0f, 820.0f, 6.0f}, line_col);
    AppendBox(m, { 550.0f, 0.0f, 30.0f}, {16.0f, 820.0f, 6.0f}, line_col);

    // Penalty boxes
    for (int side = -1; side <= 1; side += 2) {
        const float px = static_cast<float>(side) * 450.0f;
        AppendBox(m, {px, 0.0f, 30.0f}, {14.0f, 380.0f, 6.0f}, line_col);
        AppendBox(m, {static_cast<float>(side) * 500.0f, -190.0f, 30.0f}, {100.0f, 14.0f, 6.0f}, line_col);
        AppendBox(m, {static_cast<float>(side) * 500.0f,  190.0f, 30.0f}, {100.0f, 14.0f, 6.0f}, line_col);
        // Goalposts
        AppendBox(m, {static_cast<float>(side) * 565.0f, -55.0f, 65.0f}, {14.0f, 14.0f, 70.0f}, line_col);
        AppendBox(m, {static_cast<float>(side) * 565.0f,  55.0f, 65.0f}, {14.0f, 14.0f, 70.0f}, line_col);
        AppendBox(m, {static_cast<float>(side) * 565.0f,   0.0f, 96.0f}, {14.0f, 124.0f, 14.0f}, line_col);
    }

    // Center circle (12-segment ring)
    for (int k = 0; k < 12; ++k) {
        const float ang = (static_cast<float>(k) + 0.5f) * (2.0f * kPi / 12.0f);
        AppendBox(m, {std::cos(ang) * 115.0f, std::sin(ang) * 115.0f, 30.0f}, {32.0f, 32.0f, 6.0f}, line_col);
    }

    // 4 Grandstand walls + stepped seating tiers + canopy roofs
    AppendBox(m, {0.0f, -540.0f, 130.0f}, {1400.0f, 140.0f, 260.0f}, brick_col);
    AppendBox(m, {0.0f,  540.0f, 130.0f}, {1400.0f, 140.0f, 260.0f}, brick_col);
    AppendBox(m, {-650.0f, 0.0f, 110.0f}, {120.0f, 960.0f, 220.0f}, brick_col);
    AppendBox(m, { 650.0f, 0.0f, 110.0f}, {120.0f, 960.0f, 220.0f}, brick_col);

    AppendBox(m, {0.0f, -455.0f, 90.0f}, {1160.0f, 70.0f, 120.0f}, seat_col);
    AppendBox(m, {0.0f,  455.0f, 90.0f}, {1160.0f, 70.0f, 120.0f}, seat_col);
    AppendPitchedRoof(m, {0.0f, -540.0f, 260.0f}, 1420.0f, 200.0f, 65.0f, roof_col);
    AppendPitchedRoof(m, {0.0f,  540.0f, 260.0f}, 1420.0f, 200.0f, 65.0f, roof_col);

    // 4 corner floodlight pylons
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sy = -1; sy <= 1; sy += 2) {
            const float fx = static_cast<float>(sx) * 660.0f;
            const float fy = static_cast<float>(sy) * 530.0f;
            AppendCylinderZ(m, {fx, fy, 200.0f}, 18.0f, 12.0f, 260.0f, 8, pylon_col);
            AppendBox(m, {fx, fy, 465.0f}, {56.0f, 56.0f, 36.0f}, {1.0f, 0.96f, 0.80f});
        }
    }

    // Scoreboard on north stand
    AppendBox(m, {-220.0f, -520.0f, 340.0f}, {220.0f, 30.0f, 100.0f}, {0.18f, 0.20f, 0.24f});
    AppendBox(m, {-220.0f, -502.0f, 345.0f}, {170.0f, 10.0f, 55.0f}, {0.98f, 0.82f, 0.24f});
    return m;
}

MeshData ProceduralModels::BuildOfficeTowerMesh() {
    MeshData m;
    const Vec3f stone_col{0.84f, 0.83f, 0.80f};
    const Vec3f pilaster_col{0.90f, 0.89f, 0.86f};
    const Vec3f win_col{0.22f, 0.34f, 0.48f};
    const Vec3f roof_col{0.28f, 0.30f, 0.35f};

    // Classical 6-story Sonnville hotel/office block with corner pilasters & window mullions
    AppendBox(m, {0.0f, 0.0f, 45.0f}, {740.0f, 660.0f, 90.0f}, {0.68f, 0.68f, 0.70f});
    AppendBox(m, {0.0f, 0.0f, 455.0f}, {660.0f, 580.0f, 750.0f}, stone_col);

    // 4 Corner stone pilasters
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sy = -1; sy <= 1; sy += 2) {
            AppendBox(m, {static_cast<float>(sx) * 320.0f, static_cast<float>(sy) * 280.0f, 460.0f},
                {72.0f, 72.0f, 760.0f}, pilaster_col);
        }
    }

    // Vertical window columns & floor cornice ledges
    for (int f = 1; f <= 5; ++f) {
        const float fz = 115.0f + static_cast<float>(f) * 120.0f;
        AppendBox(m, {0.0f, 0.0f, fz}, {676.0f, 596.0f, 54.0f}, win_col);
        AppendBox(m, {0.0f, 0.0f, fz - 42.0f}, {692.0f, 612.0f, 18.0f}, pilaster_col);
    }
    // Top cornice + mansard pitched roof + penthouse
    AppendBox(m, {0.0f, 0.0f, 835.0f}, {710.0f, 630.0f, 28.0f}, pilaster_col);
    AppendPitchedRoof(m, {0.0f, 0.0f, 848.0f}, 690.0f, 610.0f, 175.0f, roof_col);
    AppendBox(m, {0.0f, 0.0f, 935.0f}, {210.0f, 190.0f, 90.0f}, stone_col);
    return m;
}

MeshData ProceduralModels::BuildChurchMesh() {
    MeshData m;
    const Vec3f stone_col{0.80f, 0.76f, 0.68f};
    const Vec3f roof_col{0.46f, 0.30f, 0.24f};
    const Vec3f glass_col{0.24f, 0.38f, 0.60f};

    // Nave + side buttresses + lancet windows
    AppendBox(m, {0.0f, 0.0f, 145.0f}, {540.0f, 340.0f, 290.0f}, stone_col);
    for (int i = -1; i <= 1; ++i) {
        const float bx = static_cast<float>(i) * 140.0f;
        AppendBox(m, {bx, 0.0f, 160.0f}, {56.0f, 352.0f, 110.0f}, glass_col);
    }
    AppendPitchedRoof(m, {0.0f, 0.0f, 290.0f}, 570.0f, 370.0f, 145.0f, roof_col);

    // Tall bell tower + clock + spire + gold cross
    AppendBox(m, {-210.0f, 0.0f, 300.0f}, {165.0f, 165.0f, 600.0f}, stone_col);
    AppendBox(m, {-210.0f, 0.0f, 510.0f}, {172.0f, 90.0f, 80.0f}, {0.20f, 0.20f, 0.22f});
    AppendBox(m, {-210.0f, 0.0f, 415.0f}, {174.0f, 70.0f, 70.0f}, {0.94f, 0.92f, 0.85f});
    AppendCylinderZ(m, {-210.0f, 0.0f, 600.0f}, 100.0f, 6.0f, 250.0f, 4, roof_col);
    AppendBox(m, {-210.0f, 0.0f, 875.0f}, {14.0f, 14.0f, 62.0f}, {0.96f, 0.82f, 0.24f});
    AppendBox(m, {-210.0f, 0.0f, 888.0f}, {42.0f, 14.0f, 14.0f}, {0.96f, 0.82f, 0.24f});
    return m;
}

MeshData ProceduralModels::BuildShedPlotMesh() {
    MeshData m;
    const Vec3f fence_col{0.92f, 0.92f, 0.90f};
    // Brown plowed parcel + white perimeter fence + red-brick shed with bright blue roof
    AppendBox(m, {0.0f, 0.0f, 10.0f}, {620.0f, 560.0f, 20.0f}, {0.42f, 0.28f, 0.16f});
    AppendBox(m, {0.0f, -275.0f, 35.0f}, {620.0f, 14.0f, 36.0f}, fence_col);
    AppendBox(m, {0.0f,  275.0f, 35.0f}, {620.0f, 14.0f, 36.0f}, fence_col);
    AppendBox(m, {-305.0f, 0.0f, 35.0f}, {14.0f, 550.0f, 36.0f}, fence_col);
    AppendBox(m, {-60.0f, 40.0f, 110.0f}, {260.0f, 180.0f, 190.0f}, {0.66f, 0.32f, 0.24f});
    AppendBox(m, {72.0f, 40.0f, 75.0f}, {12.0f, 64.0f, 110.0f}, {0.30f, 0.20f, 0.14f});
    AppendPitchedRoof(m, {-60.0f, 40.0f, 205.0f}, 286.0f, 206.0f, 88.0f, {0.16f, 0.52f, 0.92f});
    return m;
}

MeshData ProceduralModels::BuildTownParkMesh() {
    MeshData m;
    const Vec3f lawn_col{0.24f, 0.54f, 0.20f};
    const Vec3f stone_col{0.76f, 0.75f, 0.72f};
    const Vec3f water_col{0.16f, 0.58f, 0.84f};
    const Vec3f hedge_col{0.15f, 0.38f, 0.14f};
    const Vec3f wood_col{0.48f, 0.30f, 0.18f};

    // Lawn + cross stone walkways + central tiered fountain
    AppendBox(m, {0.0f, 0.0f, 8.0f}, {760.0f, 760.0f, 16.0f}, lawn_col);
    AppendBox(m, {0.0f, 0.0f, 18.0f}, {740.0f, 120.0f, 8.0f}, stone_col);
    AppendBox(m, {0.0f, 0.0f, 18.0f}, {120.0f, 740.0f, 8.0f}, stone_col);
    AppendCylinderZ(m, {0.0f, 0.0f, 20.0f}, 145.0f, 150.0f, 38.0f, 14, stone_col);
    AppendCylinderZ(m, {0.0f, 0.0f, 50.0f}, 122.0f, 122.0f, 12.0f, 14, water_col);
    AppendCylinderZ(m, {0.0f, 0.0f, 55.0f},  36.0f,  26.0f, 95.0f, 10, stone_col);
    AppendCylinderZ(m, {0.0f, 0.0f, 145.0f}, 70.0f,  72.0f, 18.0f, 12, stone_col);

    // Corner ornamental shrubs & park benches
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sy = -1; sy <= 1; sy += 2) {
            const float cx = static_cast<float>(sx) * 235.0f;
            const float cy = static_cast<float>(sy) * 235.0f;
            AppendCylinderZ(m, {cx, cy, 16.0f}, 24.0f, 16.0f, 95.0f, 6, wood_col);
            AppendCylinderZ(m, {cx, cy, 95.0f}, 96.0f, 65.0f, 105.0f, 8, hedge_col);
        }
    }
    return m;
}

MeshData ProceduralModels::BuildTallFlatsMesh() {
    MeshData m;
    const Vec3f concrete_col{0.82f, 0.79f, 0.72f};
    const Vec3f accent_col{0.68f, 0.65f, 0.60f};
    const Vec3f win_col{0.18f, 0.30f, 0.44f};
    const Vec3f roof_col{0.34f, 0.36f, 0.40f};

    // Plaza base + 8-story residential apartment tower + recessed window bands + balconies
    AppendBox(m, {0.0f, 0.0f, 20.0f}, {720.0f, 720.0f, 40.0f}, accent_col);
    AppendBox(m, {0.0f, 0.0f, 520.0f}, {560.0f, 520.0f, 960.0f}, concrete_col);
    for (int f = 0; f < 7; ++f) {
        const float fz = 135.0f + static_cast<float>(f) * 122.0f;
        AppendBox(m, {0.0f, 0.0f, fz}, {574.0f, 534.0f, 52.0f}, win_col);
        AppendBox(m, {0.0f, 0.0f, fz - 42.0f}, {598.0f, 558.0f, 16.0f}, accent_col);
    }
    AppendBox(m, {0.0f, 0.0f, 1012.0f}, {590.0f, 550.0f, 24.0f}, roof_col);
    AppendBox(m, {0.0f, 0.0f, 1068.0f}, {220.0f, 200.0f, 90.0f}, concrete_col);
    return m;
}

MeshData ProceduralModels::BuildBroadleafTreeMesh() {
    MeshData m;
    // Tapered oak trunk and overlapping organic canopy volumes.
    AppendCylinderZ(m, {0.0f, 0.0f, 0.0f}, 38.0f, 22.0f, 195.0f, 8, {0.38f, 0.25f, 0.14f});
    AppendEllipsoid(m, {0.0f, 0.0f, 270.0f}, {154.0f, 145.0f, 126.0f}, 24, 12, {0.18f, 0.45f, 0.15f});
    AppendEllipsoid(m, {-72.0f, 48.0f, 312.0f}, {104.0f, 91.0f, 92.0f}, 20, 10, {0.22f, 0.52f, 0.17f});
    AppendEllipsoid(m, {76.0f, -50.0f, 300.0f}, {102.0f, 90.0f, 88.0f}, 20, 10, {0.16f, 0.42f, 0.14f});
    AppendEllipsoid(m, {0.0f, 12.0f, 360.0f}, {96.0f, 90.0f, 78.0f}, 20, 10, {0.25f, 0.56f, 0.19f});
    return m;
}

MeshData ProceduralModels::BuildConiferTreeMesh() {
    MeshData m;
    const Vec3f bark{0.31f, 0.22f, 0.15f};
    AppendCylinderZ(m, {0.0f, 0.0f, 0.0f}, 23.0f, 11.0f, 520.0f, 12, bark);
    // Layered, irregular boughs provide a distinct tapered silhouette at map zoom.
    AppendCylinderZ(m, {0.0f, 0.0f, 112.0f}, 155.0f, 5.0f, 204.0f, 12, {0.10f, 0.29f, 0.12f});
    AppendCylinderZ(m, {0.0f, 0.0f, 222.0f}, 133.0f, 4.0f, 196.0f, 12, {0.12f, 0.34f, 0.14f});
    AppendCylinderZ(m, {0.0f, 0.0f, 324.0f}, 108.0f, 3.0f, 176.0f, 12, {0.14f, 0.38f, 0.16f});
    AppendCylinderZ(m, {0.0f, 0.0f, 414.0f}, 78.0f, 1.0f, 138.0f, 12, {0.17f, 0.42f, 0.18f});
    return m;
}

MeshData ProceduralModels::BuildPalmTreeMesh() {
    MeshData m;
    const Vec3f trunk{0.43f, 0.31f, 0.19f};
    AppendCylinderZ(m, {0.0f, 0.0f, 0.0f}, 39.0f, 25.0f, 590.0f, 12, trunk);
    for (int i = 0; i < 8; ++i) {
        const float angle = static_cast<float>(i) * (kPi / 4.0f);
        const size_t first = m.positions.size();
        AppendEllipsoid(m, {125.0f, 0.0f, 555.0f}, {178.0f, 34.0f, 24.0f}, 20, 8,
            (i & 1) == 0 ? Vec3f{0.18f, 0.43f, 0.13f} : Vec3f{0.22f, 0.48f, 0.16f});
        const float c = std::cos(angle), s = std::sin(angle);
        for (size_t v = first; v < m.positions.size(); ++v) {
            Vec3f& p = m.positions[v];
            const float x = p.x - 0.0f, y = p.y - 0.0f;
            p.x = c * x - s * y;
            p.y = s * x + c * y;
            Vec3f& n = m.normals[v];
            const float nx = n.x, ny = n.y;
            n.x = c * nx - s * ny;
            n.y = s * nx + c * ny;
        }
    }
    AppendEllipsoid(m, {0.0f, 0.0f, 595.0f}, {62.0f, 62.0f, 54.0f}, 16, 8, {0.34f, 0.48f, 0.16f});
    return m;
}

MeshData ProceduralModels::BuildCactusTreeMesh() {
    MeshData m;
    const Vec3f cactus{0.18f, 0.38f, 0.19f};
    AppendCylinderZ(m, {0.0f, 0.0f, 0.0f}, 46.0f, 38.0f, 480.0f, 14, cactus);
    // Horizontal arms join the upright branches to the main stem.
    AppendCylinderX(m, {-72.0f, 0.0f, 252.0f}, 23.0f, 110.0f, 12, cactus);
    AppendCylinderZ(m, {-120.0f, 0.0f, 252.0f}, 23.0f, 20.0f, 180.0f, 12, cactus);
    AppendCylinderX(m, {68.0f, 0.0f, 336.0f}, 21.0f, 104.0f, 12, cactus);
    AppendCylinderZ(m, {112.0f, 0.0f, 336.0f}, 21.0f, 18.0f, 144.0f, 12, cactus);
    return m;
}

MeshData ProceduralModels::BuildBusStopMesh() {
    MeshData m;
    const Vec3f pad_col{0.72f, 0.73f, 0.70f};
    const Vec3f frame_col{0.22f, 0.26f, 0.30f};
    const Vec3f glass_col{0.42f, 0.66f, 0.84f};
    const Vec3f roof_col{0.18f, 0.44f, 0.78f};

    AppendBox(m, {0.0f, 0.0f, 12.0f}, {420.0f, 220.0f, 24.0f}, pad_col);
    AppendBox(m, {0.0f, -72.0f, 115.0f}, {260.0f, 14.0f, 180.0f}, glass_col);
    AppendBox(m, {-130.0f, -15.0f, 115.0f}, {14.0f, 120.0f, 180.0f}, frame_col);
    AppendBox(m, { 130.0f, -15.0f, 115.0f}, {14.0f, 120.0f, 180.0f}, frame_col);
    AppendBox(m, {0.0f, -10.0f, 212.0f}, {300.0f, 150.0f, 18.0f}, roof_col);
    AppendBox(m, {0.0f, -40.0f, 52.0f}, {180.0f, 38.0f, 16.0f}, {0.65f, 0.42f, 0.22f});
    AppendCylinderZ(m, {180.0f, 65.0f, 24.0f}, 10.0f, 10.0f, 240.0f, 8, frame_col);
    AppendBox(m, {180.0f, 65.0f, 245.0f}, {18.0f, 52.0f, 52.0f}, roof_col);
    return m;
}

MeshData ProceduralModels::BuildTruckStopMesh() {
    MeshData m;
    const Vec3f pad_col{0.68f, 0.68f, 0.65f};
    const Vec3f dock_col{0.52f, 0.50f, 0.46f};
    const Vec3f wall_col{0.78f, 0.62f, 0.34f};
    const Vec3f roof_col{0.26f, 0.32f, 0.38f};
    const Vec3f crate_col{0.64f, 0.46f, 0.24f};

    // Concrete loading apron + raised freight dock + corrugated canopy + stacked cargo crates
    AppendBox(m, {0.0f, 0.0f, 14.0f}, {560.0f, 440.0f, 28.0f}, pad_col);
    AppendBox(m, {0.0f, -120.0f, 74.0f}, {500.0f, 180.0f, 96.0f}, dock_col);
    AppendBox(m, {0.0f, -155.0f, 200.0f}, {480.0f, 100.0f, 156.0f}, wall_col);
    AppendBox(m, {0.0f, -80.0f, 290.0f}, {530.0f, 270.0f, 24.0f}, roof_col);
    AppendBox(m, {-220.0f, 35.0f, 158.0f}, {20.0f, 20.0f, 240.0f}, roof_col);
    AppendBox(m, { 220.0f, 35.0f, 158.0f}, {20.0f, 20.0f, 240.0f}, roof_col);
    AppendBox(m, {-130.0f, -60.0f, 154.0f}, {86.0f, 72.0f, 64.0f}, crate_col);
    AppendBox(m, { 120.0f, -65.0f, 148.0f}, {74.0f, 68.0f, 52.0f}, {0.32f, 0.52f, 0.68f});
    return m;
}

}  // namespace ttd3d::presentation
