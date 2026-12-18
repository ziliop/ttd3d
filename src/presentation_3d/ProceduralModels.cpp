#include "presentation_3d/ProceduralModels.hpp"
#include "presentation_3d/FacilityModels.hpp"

#include <algorithm>
#include <array>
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

// Add low-amplitude, deterministic color breakup to foliage surfaces. The
// pattern is evaluated in model space so duplicate triangle vertices agree
// exactly and instanced trees keep stable shading as they rotate.
void ApplyFoliageVariation(
    MeshData& mesh,
    size_t first_vertex,
    const Vec3f& center,
    const Vec3f& radii,
    float amount) {
    for (size_t vertex = first_vertex; vertex < mesh.positions.size(); ++vertex) {
        const Vec3f& p = mesh.positions[vertex];
        const float x = (p.x - center.x) / std::max(radii.x, 1.0f);
        const float y = (p.y - center.y) / std::max(radii.y, 1.0f);
        const float z = (p.z - center.z) / std::max(radii.z, 1.0f);
        const float broad = std::sin(5.7f * x + 2.3f * z) * std::sin(4.9f * y - 1.7f * z);
        const float fine = std::sin(15.0f * x + 8.0f * y + 4.0f * z);
        const float underside = std::clamp(-z, 0.0f, 1.0f) * 0.16f;
        const float shade = std::clamp(1.0f + amount * (0.68f * broad + 0.32f * fine) - underside,
            0.70f, 1.12f);
        mesh.colors[vertex] = mesh.colors[vertex] * shade;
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

void AppendSmoothTriUE5(
    MeshData& mesh,
    const Vec3f& a,
    Vec3f b,
    Vec3f c,
    const Vec3f& na,
    Vec3f nb,
    Vec3f nc,
    const Vec2f& uv0,
    Vec2f uv1,
    Vec2f uv2,
    const Vec3f& color) {
    if (Vec3f::Cross(c - a, b - a).LengthSquared() <= 1e-8f) {
        return;
    }

    const Vec3f una = na.Normalized();
    Vec3f unb = nb.Normalized();
    Vec3f unc = nc.Normalized();
    Vec3f avg_n = una + unb + unc;
    if (avg_n.LengthSquared() <= 1e-6f) {
        avg_n = una;
    } else {
        avg_n = avg_n.Normalized();
    }

    if (Dot(Vec3f::Cross(c - a, b - a), avg_n) < 0.0f) {
        std::swap(b, c);
        std::swap(unb, unc);
        std::swap(uv1, uv2);
    }

    const uint32_t base = static_cast<uint32_t>(mesh.positions.size());
    mesh.positions.push_back(a);
    mesh.positions.push_back(b);
    mesh.positions.push_back(c);

    mesh.normals.push_back(una);
    mesh.normals.push_back(unb);
    mesh.normals.push_back(unc);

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

void AppendSmoothQuadUE5(
    MeshData& mesh,
    const Vec3f& a,
    const Vec3f& b,
    const Vec3f& c,
    const Vec3f& d,
    const Vec3f& na,
    const Vec3f& nb,
    const Vec3f& nc,
    const Vec3f& nd,
    const Vec2f& uva,
    const Vec2f& uvb,
    const Vec2f& uvc,
    const Vec2f& uvd,
    const Vec3f& color) {
    AppendSmoothTriUE5(mesh, a, b, c, na, nb, nc, uva, uvb, uvc, color);
    AppendSmoothTriUE5(mesh, a, c, d, na, nc, nd, uva, uvc, uvd, color);
}

struct LoftRingX {
    float x = 0.0f;
    float center_y = 0.0f;
    float center_z = 0.0f;
    float radius_y = 0.0f;
    float radius_z_top = 0.0f;
    float radius_z_bot = 0.0f;
};

[[nodiscard]] bool IsDegenerateRing(const LoftRingX& r) noexcept {
    return r.radius_y <= 1e-4f && r.radius_z_top <= 1e-4f && r.radius_z_bot <= 1e-4f;
}

[[nodiscard]] Vec3f EvalLoftRingPoint(const LoftRingX& r, float angle) noexcept {
    const float ca = std::cos(angle);
    const float sa = std::sin(angle);
    const float rz = (sa >= 0.0f) ? r.radius_z_top : r.radius_z_bot;
    return {
        r.x,
        r.center_y + ca * r.radius_y,
        r.center_z + sa * rz,
    };
}

[[nodiscard]] Vec3f EvalLoftRingTangentA(const LoftRingX& r, float angle) noexcept {
    const float ca = std::cos(angle);
    const float sa = std::sin(angle);
    const float rz = (std::abs(sa) < 1e-4f)
        ? 0.5f * (r.radius_z_top + r.radius_z_bot)
        : ((sa > 0.0f) ? r.radius_z_top : r.radius_z_bot);
    return {
        0.0f,
        -sa * r.radius_y,
        ca * rz,
    };
}

template <typename ColorFn>
void AppendEllipticalLoftX(
    MeshData& mesh,
    const std::vector<LoftRingX>& rings,
    int segments,
    ColorFn&& color_fn) {
    if (rings.size() < 2u || segments < 3) {
        return;
    }

    const size_t ring_count = rings.size();
    const size_t seg_count = ring_count - 1u;
    const float step = (2.0f * kPi) / static_cast<float>(segments);

    std::vector<std::vector<Vec3f>> pts(ring_count, std::vector<Vec3f>(static_cast<size_t>(segments)));
    for (size_t s = 0; s < ring_count; ++s) {
        for (int i = 0; i < segments; ++i) {
            pts[s][static_cast<size_t>(i)] = EvalLoftRingPoint(rings[s], static_cast<float>(i) * step);
        }
    }

    // Outward segment normals computed from Cross(dP/da, dP/ds) so exterior
    // walls, intake lips, inner ducts, and nose/tail cones all orient outward.
    std::vector<std::vector<Vec3f>> seg_n(seg_count, std::vector<Vec3f>(static_cast<size_t>(segments)));
    for (size_t s = 0; s < seg_count; ++s) {
        const bool z0 = IsDegenerateRing(rings[s]);
        const bool z1 = IsDegenerateRing(rings[s + 1u]);
        for (int i = 0; i < segments; ++i) {
            const float angle = static_cast<float>(i) * step;
            const Vec3f d_axial = pts[s + 1u][static_cast<size_t>(i)] - pts[s][static_cast<size_t>(i)];
            Vec3f t_ang{};
            if (!z0 && !z1) {
                t_ang = EvalLoftRingTangentA(rings[s], angle) + EvalLoftRingTangentA(rings[s + 1u], angle);
            } else if (!z0) {
                t_ang = EvalLoftRingTangentA(rings[s], angle);
            } else if (!z1) {
                t_ang = EvalLoftRingTangentA(rings[s + 1u], angle);
            }
            const Vec3f cross = Vec3f::Cross(t_ang, d_axial);
            if (cross.LengthSquared() > 1e-8f) {
                seg_n[s][static_cast<size_t>(i)] = cross.Normalized();
            } else {
                seg_n[s][static_cast<size_t>(i)] = {0.0f, std::cos(angle), std::sin(angle)};
            }
        }
    }

    auto vertex_normal = [&](size_t s, size_t ring_idx, int i) -> Vec3f {
        const size_t ui = static_cast<size_t>(i);
        const Vec3f cur = seg_n[s][ui];
        if (ring_idx == s && s > 0u) {
            const Vec3f prev = seg_n[s - 1u][ui];
            if (Dot(prev, cur) > 0.55f) {
                return (prev + cur).Normalized();
            }
        } else if (ring_idx == s + 1u && s + 1u < seg_count) {
            const Vec3f next = seg_n[s + 1u][ui];
            if (Dot(cur, next) > 0.55f) {
                return (cur + next).Normalized();
            }
        }
        return cur;
    };

    auto apex_normal = [&](size_t s) -> Vec3f {
        Vec3f sum{0.0f, 0.0f, 0.0f};
        for (int i = 0; i < segments; ++i) {
            sum = sum + seg_n[s][static_cast<size_t>(i)];
        }
        if (sum.LengthSquared() > 1e-6f) {
            return sum.Normalized();
        }
        return (rings[s + 1u].x >= rings[s].x) ? Vec3f{1.0f, 0.0f, 0.0f} : Vec3f{-1.0f, 0.0f, 0.0f};
    };

    for (size_t s = 0; s < seg_count; ++s) {
        const bool z0 = IsDegenerateRing(rings[s]);
        const bool z1 = IsDegenerateRing(rings[s + 1u]);
        if (z0 && z1) {
            continue;
        }
        const float u0 = rings[s].x / 200.0f;
        const float u1 = rings[s + 1u].x / 200.0f;

        if (z0) {
            const Vec3f apex = pts[s][0];
            const Vec3f n_apex = apex_normal(s);
            for (int i = 0; i < segments; ++i) {
                const int i1 = (i + 1) % segments;
                const float mid_angle = (static_cast<float>(i) + 0.5f) * step;
                const Vec3f p1 = pts[s + 1u][static_cast<size_t>(i)];
                const Vec3f p2 = pts[s + 1u][static_cast<size_t>(i1)];
                const Vec3f mid = (apex + p1 + p2) * (1.0f / 3.0f);
                const Vec3f col = color_fn(s, mid_angle, mid);
                const float v0 = static_cast<float>(i) / static_cast<float>(segments);
                const float v1 = static_cast<float>(i + 1) / static_cast<float>(segments);
                AppendSmoothTriUE5(mesh, apex, p1, p2,
                    n_apex, vertex_normal(s, s + 1u, i), vertex_normal(s, s + 1u, i1),
                    {u0, 0.5f * (v0 + v1)}, {u1, v0}, {u1, v1}, col);
            }
        } else if (z1) {
            const Vec3f apex = pts[s + 1u][0];
            const Vec3f n_apex = apex_normal(s);
            for (int i = 0; i < segments; ++i) {
                const int i1 = (i + 1) % segments;
                const float mid_angle = (static_cast<float>(i) + 0.5f) * step;
                const Vec3f p0 = pts[s][static_cast<size_t>(i)];
                const Vec3f p3 = pts[s][static_cast<size_t>(i1)];
                const Vec3f mid = (p0 + apex + p3) * (1.0f / 3.0f);
                const Vec3f col = color_fn(s, mid_angle, mid);
                const float v0 = static_cast<float>(i) / static_cast<float>(segments);
                const float v1 = static_cast<float>(i + 1) / static_cast<float>(segments);
                AppendSmoothTriUE5(mesh, p0, apex, p3,
                    vertex_normal(s, s, i), n_apex, vertex_normal(s, s, i1),
                    {u0, v0}, {u1, 0.5f * (v0 + v1)}, {u0, v1}, col);
            }
        } else {
            for (int i = 0; i < segments; ++i) {
                const int i1 = (i + 1) % segments;
                const float mid_angle = (static_cast<float>(i) + 0.5f) * step;
                const Vec3f p00 = pts[s][static_cast<size_t>(i)];
                const Vec3f p10 = pts[s + 1u][static_cast<size_t>(i)];
                const Vec3f p11 = pts[s + 1u][static_cast<size_t>(i1)];
                const Vec3f p01 = pts[s][static_cast<size_t>(i1)];
                const Vec3f mid = (p00 + p10 + p11 + p01) * 0.25f;
                const Vec3f col = color_fn(s, mid_angle, mid);
                const float v0 = static_cast<float>(i) / static_cast<float>(segments);
                const float v1 = static_cast<float>(i + 1) / static_cast<float>(segments);
                AppendSmoothQuadUE5(mesh, p00, p10, p11, p01,
                    vertex_normal(s, s, i),
                    vertex_normal(s, s + 1u, i),
                    vertex_normal(s, s + 1u, i1),
                    vertex_normal(s, s, i1),
                    {u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}, col);
            }
        }
    }
}

struct AirfoilSection {
    Vec3f leading_edge{};
    float chord = 100.0f;
    float thickness = 16.0f;
    Vec3f normal_dir{0.0f, 0.0f, 1.0f};
    bool cambered = true;
};

[[nodiscard]] std::array<Vec3f, 6> BuildAirfoilProfile(const AirfoilSection& sec) noexcept {
    const Vec3f u = sec.normal_dir.Normalized();
    const float t_up = sec.thickness * (sec.cambered ? 0.62f : 0.50f);
    const float t_lo = sec.thickness * (sec.cambered ? 0.38f : 0.50f);
    const Vec3f le = sec.leading_edge;
    const float c = sec.chord;
    return {
        le,
        le + Vec3f{-0.26f * c, 0.0f, 0.0f} + u * t_up,
        le + Vec3f{-0.68f * c, 0.0f, 0.0f} + u * (0.58f * t_up),
        le + Vec3f{-1.00f * c, 0.0f, 0.0f},
        le + Vec3f{-0.68f * c, 0.0f, 0.0f} - u * (0.58f * t_lo),
        le + Vec3f{-0.26f * c, 0.0f, 0.0f} - u * t_lo,
    };
}

void AppendSweptAirfoil(
    MeshData& mesh,
    const AirfoilSection& a,
    const AirfoilSection& b,
    const Vec3f& color,
    bool cap_a,
    bool cap_b) {
    const auto pa = BuildAirfoilProfile(a);
    const auto pb = BuildAirfoilProfile(b);

    Vec3f ca{0.0f, 0.0f, 0.0f};
    Vec3f cb{0.0f, 0.0f, 0.0f};
    for (size_t k = 0; k < 6u; ++k) {
        ca = ca + pa[k];
        cb = cb + pb[k];
    }
    ca = ca * (1.0f / 6.0f);
    cb = cb * (1.0f / 6.0f);
    const Vec3f spine_mid = (ca + cb) * 0.5f;

    const float span_u = (cb - ca).Length() / 200.0f;
    for (size_t k = 0; k < 6u; ++k) {
        const size_t k1 = (k + 1u) % 6u;
        const Vec3f mid = (pa[k] + pa[k1] + pb[k1] + pb[k]) * 0.25f;
        Vec3f n = Vec3f::Cross(pa[k1] - pa[k], pb[k] - pa[k]);
        if (n.LengthSquared() <= 1e-8f) {
            n = Vec3f::Cross(pb[k1] - pa[k1], pb[k] - pa[k1]);
        }
        if (n.LengthSquared() <= 1e-8f) {
            continue;
        }
        n = n.Normalized();
        if (Dot(n, mid - spine_mid) < 0.0f) {
            n = n * -1.0f;
        }
        const float v0 = static_cast<float>(k) / 6.0f;
        const float v1 = static_cast<float>(k + 1u) / 6.0f;
        AppendQuadUE5(mesh, pa[k], pa[k1], pb[k1], pb[k], n,
            {0.0f, v0}, {0.0f, v1}, {span_u, v1}, {span_u, v0}, color);
    }

    auto append_cap = [&](const std::array<Vec3f, 6>& p, const AirfoilSection& sec, const Vec3f& outward_hint) {
        Vec3f n = Vec3f::Cross(Vec3f{-1.0f, 0.0f, 0.0f}, sec.normal_dir.Normalized());
        if (n.LengthSquared() <= 1e-8f) {
            n = outward_hint.Normalized();
        } else {
            n = n.Normalized();
            if (Dot(n, outward_hint) < 0.0f) {
                n = n * -1.0f;
            }
        }
        for (size_t k = 1u; k < 5u; ++k) {
            AppendTriUE5(mesh, p[0], p[k], p[k + 1u], n,
                {0.0f, 0.5f},
                {static_cast<float>(k) / 5.0f, 1.0f},
                {static_cast<float>(k + 1u) / 5.0f, 0.0f},
                color);
        }
    };

    if (cap_a) {
        append_cap(pa, a, ca - cb);
    }
    if (cap_b) {
        append_cap(pb, b, cb - ca);
    }
}

void AppendOrientedHullQuad(
    MeshData& mesh,
    const Vec3f& a,
    const Vec3f& b,
    const Vec3f& c,
    const Vec3f& d,
    const Vec3f& outward_hint,
    const Vec3f& color) {
    Vec3f n = Vec3f::Cross(b - a, d - a);
    if (n.LengthSquared() <= 1e-8f) {
        n = Vec3f::Cross(c - b, d - b);
    }
    if (n.LengthSquared() <= 1e-8f) {
        return;
    }
    n = n.Normalized();
    if (Dot(n, outward_hint) < 0.0f) {
        n = n * -1.0f;
    }
    const float u = (b - a).Length() / 200.0f;
    const float v = (d - a).Length() / 200.0f;
    AppendQuadUE5(mesh, a, b, c, d, n, {0.0f, 0.0f}, {u, 0.0f}, {u, v}, {0.0f, v}, color);
}

void AppendOrientedHullTri(
    MeshData& mesh,
    const Vec3f& a,
    const Vec3f& b,
    const Vec3f& c,
    const Vec3f& outward_hint,
    const Vec3f& color) {
    Vec3f n = Vec3f::Cross(b - a, c - a);
    if (n.LengthSquared() <= 1e-8f) {
        return;
    }
    n = n.Normalized();
    if (Dot(n, outward_hint) < 0.0f) {
        n = n * -1.0f;
    }
    AppendTriUE5(mesh, a, b, c, n, {0.0f, 0.0f}, {1.0f, 0.0f}, {0.5f, 1.0f}, color);
}

void AppendCleanEllipsoid(
    MeshData& mesh,
    const Vec3f& center,
    const Vec3f& radii,
    int longitude_segments,
    int latitude_segments,
    const Vec3f& color) {
    const auto point = [&](int lat, int lon) -> Vec3f {
        const float v = static_cast<float>(lat) / static_cast<float>(latitude_segments);
        const float u = static_cast<float>(lon) / static_cast<float>(longitude_segments);
        const float phi = -0.5f * kPi + v * kPi;
        const float theta = u * 2.0f * kPi;
        const float cp = std::cos(phi);
        return {
            center.x + radii.x * cp * std::cos(theta),
            center.y + radii.y * cp * std::sin(theta),
            center.z + radii.z * std::sin(phi),
        };
    };
    const auto normal_at = [&](const Vec3f& p) -> Vec3f {
        return Vec3f{
            (p.x - center.x) / (radii.x * radii.x),
            (p.y - center.y) / (radii.y * radii.y),
            (p.z - center.z) / (radii.z * radii.z),
        }.Normalized();
    };

    for (int lat = 0; lat < latitude_segments; ++lat) {
        const float v0 = static_cast<float>(lat) / static_cast<float>(latitude_segments);
        const float v1 = static_cast<float>(lat + 1) / static_cast<float>(latitude_segments);
        for (int lon = 0; lon < longitude_segments; ++lon) {
            const float u0 = static_cast<float>(lon) / static_cast<float>(longitude_segments);
            const float u1 = static_cast<float>(lon + 1) / static_cast<float>(longitude_segments);
            const Vec3f a = point(lat, lon);
            const Vec3f b = point(lat, lon + 1);
            const Vec3f c = point(lat + 1, lon + 1);
            const Vec3f d = point(lat + 1, lon);
            if (lat == 0) {
                AppendSmoothTriUE5(mesh, a, c, d,
                    {0.0f, 0.0f, -1.0f}, normal_at(c), normal_at(d),
                    {0.5f * (u0 + u1), v0}, {u1, v1}, {u0, v1}, color);
            } else if (lat + 1 == latitude_segments) {
                AppendSmoothTriUE5(mesh, a, b, c,
                    normal_at(a), normal_at(b), {0.0f, 0.0f, 1.0f},
                    {u0, v0}, {u1, v0}, {0.5f * (u0 + u1), v1}, color);
            } else {
                AppendSmoothQuadUE5(mesh, a, b, c, d,
                    normal_at(a), normal_at(b), normal_at(c), normal_at(d),
                    {u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}, color);
            }
        }
    }
}

[[nodiscard]] Vec3f ClampColor(const Vec3f& c) noexcept {
    return {
        std::clamp(c.x, 0.0f, 1.0f),
        std::clamp(c.y, 0.0f, 1.0f),
        std::clamp(c.z, 0.0f, 1.0f),
    };
}

[[nodiscard]] Vec3f LerpVec3(const Vec3f& a, const Vec3f& b, float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    return a * (1.0f - u) + b * u;
}

void AppendSmoothColoredTriUE5(
    MeshData& mesh,
    const Vec3f& a,
    Vec3f b,
    Vec3f c,
    const Vec3f& na,
    Vec3f nb,
    Vec3f nc,
    const Vec2f& uv0,
    Vec2f uv1,
    Vec2f uv2,
    const Vec3f& ca,
    Vec3f cb,
    Vec3f cc) {
    const Vec3f face_cross = Vec3f::Cross(c - a, b - a);
    const float cross_len_sq = face_cross.LengthSquared();
    if (cross_len_sq <= 1e-5f) {
        return;
    }

    Vec3f una = na.Normalized();
    Vec3f unb = nb.Normalized();
    Vec3f unc = nc.Normalized();
    Vec3f avg_n = una + unb + unc;
    if (avg_n.LengthSquared() <= 1e-6f) {
        avg_n = una;
    } else {
        avg_n = avg_n.Normalized();
    }

    const float cross_len = std::sqrt(cross_len_sq);
    float align = Dot(face_cross, avg_n);
    if (std::abs(align) <= 1e-3f * cross_len) {
        const Vec3f geom_n = face_cross * (1.0f / cross_len);
        const Vec3f fallback_n = (align < 0.0f) ? (geom_n * -1.0f) : geom_n;
        una = fallback_n;
        unb = fallback_n;
        unc = fallback_n;
        avg_n = fallback_n;
        align = Dot(face_cross, avg_n);
    }

    if (align < 0.0f) {
        std::swap(b, c);
        std::swap(unb, unc);
        std::swap(uv1, uv2);
        std::swap(cb, cc);
    }

    const uint32_t base = static_cast<uint32_t>(mesh.positions.size());
    mesh.positions.push_back(a);
    mesh.positions.push_back(b);
    mesh.positions.push_back(c);

    mesh.normals.push_back(una);
    mesh.normals.push_back(unb);
    mesh.normals.push_back(unc);

    mesh.uvs.push_back(uv0);
    mesh.uvs.push_back(uv1);
    mesh.uvs.push_back(uv2);

    mesh.colors.push_back(ClampColor(ca));
    mesh.colors.push_back(ClampColor(cb));
    mesh.colors.push_back(ClampColor(cc));

    mesh.indices.push_back(base + 0u);
    mesh.indices.push_back(base + 1u);
    mesh.indices.push_back(base + 2u);
}

void AppendSmoothColoredQuadUE5(
    MeshData& mesh,
    const Vec3f& a,
    const Vec3f& b,
    const Vec3f& c,
    const Vec3f& d,
    const Vec3f& na,
    const Vec3f& nb,
    const Vec3f& nc,
    const Vec3f& nd,
    const Vec2f& uva,
    const Vec2f& uvb,
    const Vec2f& uvc,
    const Vec2f& uvd,
    const Vec3f& ca,
    const Vec3f& cb,
    const Vec3f& cc,
    const Vec3f& cd) {
    AppendSmoothColoredTriUE5(mesh, a, b, c, na, nb, nc, uva, uvb, uvc, ca, cb, cc);
    AppendSmoothColoredTriUE5(mesh, a, c, d, na, nc, nd, uva, uvc, uvd, ca, cc, cd);
}

struct WoodRing {
    Vec3f center{};
    float radius = 10.0f;
    float flute_amp = 0.0f;
    int flute_lobes = 5;
    float flute_phase = 0.0f;
    float shade = 1.0f;
};

void AppendWoodTube(
    MeshData& mesh,
    const std::vector<WoodRing>& rings,
    int segments,
    const Vec3f& bark_base,
    const Vec3f& bark_crevice,
    bool cap_top,
    bool flat_base = false) {
    if (rings.size() < 2u || segments < 3) {
        return;
    }

    const size_t ring_count = rings.size();
    const size_t usegs = static_cast<size_t>(segments);
    const float step = (2.0f * kPi) / static_cast<float>(segments);

    // Parallel-transported orthonormal frames along the branch/trunk spine
    // so Cross(U, V) == +T and Cross(dP/dtheta, dP/ds) points outward.
    std::vector<Vec3f> tangents(ring_count);
    std::vector<Vec3f> axis_u(ring_count);
    std::vector<Vec3f> axis_v(ring_count);
    std::vector<float> v_coord(ring_count, 0.0f);

    for (size_t s = 0; s < ring_count; ++s) {
        if (s == 0u) {
            tangents[s] = flat_base ? Vec3f{0.0f, 0.0f, 1.0f} : (rings[1].center - rings[0].center).Normalized();
        } else if (s + 1u == ring_count) {
            tangents[s] = (rings[s].center - rings[s - 1u].center).Normalized();
        } else {
            tangents[s] = (rings[s + 1u].center - rings[s - 1u].center).Normalized();
        }
        if (s > 0u) {
            v_coord[s] = v_coord[s - 1u] + (rings[s].center - rings[s - 1u].center).Length() / 200.0f;
        }
    }

    if (flat_base) {
        axis_u[0] = {1.0f, 0.0f, 0.0f};
        axis_v[0] = {0.0f, 1.0f, 0.0f};
    } else {
        const Vec3f ref = (std::abs(tangents[0].z) < 0.9f) ? Vec3f{0.0f, 0.0f, 1.0f} : Vec3f{1.0f, 0.0f, 0.0f};
        axis_u[0] = Vec3f::Cross(tangents[0], ref).Normalized();
        axis_v[0] = Vec3f::Cross(tangents[0], axis_u[0]).Normalized();
    }
    for (size_t s = 1u; s < ring_count; ++s) {
        Vec3f u_proj = axis_u[s - 1u] - tangents[s] * Dot(axis_u[s - 1u], tangents[s]);
        if (u_proj.LengthSquared() <= 1e-6f) {
            const Vec3f ref = (std::abs(tangents[s].z) < 0.9f) ? Vec3f{0.0f, 0.0f, 1.0f} : Vec3f{1.0f, 0.0f, 0.0f};
            axis_u[s] = Vec3f::Cross(tangents[s], ref).Normalized();
        } else {
            axis_u[s] = u_proj.Normalized();
        }
        axis_v[s] = Vec3f::Cross(tangents[s], axis_u[s]).Normalized();
    }

    std::vector<std::vector<Vec3f>> pts(ring_count, std::vector<Vec3f>(usegs));
    std::vector<std::vector<Vec3f>> cols(ring_count, std::vector<Vec3f>(usegs));
    std::vector<std::vector<Vec3f>> nrm_acc(ring_count, std::vector<Vec3f>(usegs, Vec3f{0.0f, 0.0f, 0.0f}));

    for (size_t s = 0; s < ring_count; ++s) {
        const WoodRing& r = rings[s];
        for (size_t i = 0; i < usegs; ++i) {
            const float theta = static_cast<float>(i) * step;
            const float flute = (r.flute_amp > 0.0f)
                ? std::cos(static_cast<float>(r.flute_lobes) * theta + r.flute_phase)
                : 0.0f;
            const float rad = std::max(0.5f, r.radius * (1.0f + r.flute_amp * flute));
            const Vec3f radial = axis_u[s] * std::cos(theta) + axis_v[s] * std::sin(theta);
            const Vec3f p = r.center + radial * rad;
            pts[s][i] = p;

            // Deterministic vertical bark furrows plus root-flute valley darkening.
            const float ridge = 0.5f + 0.5f * (
                0.65f * std::sin(7.0f * theta + 0.014f * p.z + r.flute_phase) +
                0.35f * std::cos(13.0f * theta - 0.020f * p.z));
            const float furrow_mix = std::clamp(0.32f + 0.58f * ridge + 0.22f * r.flute_amp * flute, 0.0f, 1.0f);
            cols[s][i] = ClampColor(LerpVec3(bark_crevice, bark_base, furrow_mix) * r.shade);
        }
    }

    for (size_t s = 0; s + 1u < ring_count; ++s) {
        for (size_t i = 0; i < usegs; ++i) {
            const size_t i1 = (i + 1u) % usegs;
            const Vec3f& p00 = pts[s][i];
            const Vec3f& p01 = pts[s][i1];
            const Vec3f& p11 = pts[s + 1u][i1];
            const Vec3f& p10 = pts[s + 1u][i];
            const Vec3f fn0 = Vec3f::Cross(p01 - p00, p11 - p00);
            const Vec3f fn1 = Vec3f::Cross(p11 - p00, p10 - p00);
            const Vec3f fn = fn0 + fn1;
            nrm_acc[s][i] = nrm_acc[s][i] + fn;
            nrm_acc[s][i1] = nrm_acc[s][i1] + fn;
            nrm_acc[s + 1u][i1] = nrm_acc[s + 1u][i1] + fn;
            nrm_acc[s + 1u][i] = nrm_acc[s + 1u][i] + fn;
        }
    }

    for (size_t s = 0; s < ring_count; ++s) {
        for (size_t i = 0; i < usegs; ++i) {
            if (nrm_acc[s][i].LengthSquared() > 1e-8f) {
                nrm_acc[s][i] = nrm_acc[s][i].Normalized();
            } else {
                const float theta = static_cast<float>(i) * step;
                nrm_acc[s][i] = (axis_u[s] * std::cos(theta) + axis_v[s] * std::sin(theta)).Normalized();
            }
        }
    }

    for (size_t s = 0; s + 1u < ring_count; ++s) {
        const float v0 = v_coord[s];
        const float v1 = v_coord[s + 1u];
        for (size_t i = 0; i < usegs; ++i) {
            const size_t i1 = (i + 1u) % usegs;
            const float u0 = static_cast<float>(i) / static_cast<float>(segments);
            const float u1 = static_cast<float>(i + 1u) / static_cast<float>(segments);
            AppendSmoothColoredQuadUE5(
                mesh,
                pts[s][i], pts[s][i1], pts[s + 1u][i1], pts[s + 1u][i],
                nrm_acc[s][i], nrm_acc[s][i1], nrm_acc[s + 1u][i1], nrm_acc[s + 1u][i],
                {u0, v0}, {u1, v0}, {u1, v1}, {u0, v1},
                cols[s][i], cols[s][i1], cols[s + 1u][i1], cols[s + 1u][i]);
        }
    }

    if (cap_top && rings.back().radius > 1.0f) {
        const size_t last = ring_count - 1u;
        const Vec3f cap_n = tangents[last];
        const Vec3f cap_center = rings[last].center;
        const Vec3f cap_col = ClampColor(bark_crevice * rings[last].shade);
        for (size_t i = 0; i < usegs; ++i) {
            const size_t i1 = (i + 1u) % usegs;
            const float u0 = static_cast<float>(i) / static_cast<float>(segments);
            const float u1 = static_cast<float>(i + 1u) / static_cast<float>(segments);
            AppendSmoothColoredTriUE5(
                mesh,
                cap_center, pts[last][i], pts[last][i1],
                cap_n, cap_n, cap_n,
                {0.5f, 0.5f}, {u0, 1.0f}, {u1, 1.0f},
                cap_col, cols[last][i], cols[last][i1]);
        }
    }
}

struct ConiferWhorlSpec {
    Vec3f center{};
    float inner_radius = 12.0f;
    float outer_radius = 140.0f;
    float skirt_drop = 20.0f;
    float rise_height = 100.0f;
    float top_radius = 24.0f;
    int radial_segments = 18;
    int bough_count = 6;
    float bough_phase = 0.0f;
    float scallop_depth = 0.22f;
    float droop_variation = 14.0f;
    Vec3f base_color{};
    Vec3f tip_color{};
    Vec3f underside_color{};
    bool pointed_apex = false;
};

void AppendConiferWhorl(MeshData& mesh, const ConiferWhorlSpec& spec) {
    const int segs = std::max(6, spec.radial_segments);
    const size_t usegs = static_cast<size_t>(segs);
    const float step = (2.0f * kPi) / static_cast<float>(segs);

    std::vector<Vec3f> ring0(usegs);
    std::vector<Vec3f> ring1(usegs);
    std::vector<Vec3f> ring2(usegs);
    std::vector<Vec3f> ring3(usegs);

    std::vector<Vec3f> col_under0(usegs);
    std::vector<Vec3f> col_under1(usegs);
    std::vector<Vec3f> col_up1(usegs);
    std::vector<Vec3f> col_up2(usegs);
    std::vector<Vec3f> col_up3(usegs);

    auto eval_needle_mottle = [](const Vec3f& p) -> float {
        return 0.65f * std::sin(0.055f * p.x + 0.042f * p.z) * std::cos(0.052f * p.y - 0.036f * p.z) +
               0.35f * std::sin(0.115f * p.x + 0.095f * p.y + 0.070f * p.z);
    };

    for (size_t i = 0; i < usegs; ++i) {
        const float theta = static_cast<float>(i) * step;
        const float ca = std::cos(theta);
        const float sa = std::sin(theta);

        const float primary = std::cos(static_cast<float>(spec.bough_count) * (theta - spec.bough_phase));
        const float asym = 0.20f * std::sin(2.0f * theta + spec.bough_phase * 1.7f) +
                           0.12f * std::cos(3.0f * theta - spec.bough_phase * 2.3f);
        const float lobe = std::clamp(primary + asym, -1.15f, 1.15f);
        const float lobe01 = std::clamp(0.5f + 0.5f * lobe, 0.0f, 1.0f);

        const float r1 = spec.outer_radius * (1.0f + spec.scallop_depth * lobe);
        const float r2 = spec.outer_radius * 0.57f * (1.0f + 0.62f * spec.scallop_depth * lobe);
        const float r3 = spec.top_radius * (1.0f + 0.18f * spec.scallop_depth * lobe);

        ring0[i] = {
            spec.center.x + ca * spec.inner_radius,
            spec.center.y + sa * spec.inner_radius,
            spec.center.z + 6.0f,
        };
        ring1[i] = {
            spec.center.x + ca * r1,
            spec.center.y + sa * r1,
            spec.center.z - spec.skirt_drop - spec.droop_variation * lobe01,
        };
        ring2[i] = {
            spec.center.x + ca * r2,
            spec.center.y + sa * r2,
            spec.center.z + spec.rise_height * 0.54f - spec.droop_variation * 0.24f * lobe01,
        };
        ring3[i] = {
            spec.center.x + ca * r3,
            spec.center.y + sa * r3,
            spec.center.z + spec.rise_height,
        };

        const float m1 = eval_needle_mottle(ring1[i]);
        const float m2 = eval_needle_mottle(ring2[i]);
        const float m3 = eval_needle_mottle(ring3[i]);

        // Underside soffit darkens deeply toward the trunk junction.
        col_under0[i] = ClampColor(spec.underside_color * 0.68f);
        col_under1[i] = ClampColor(LerpVec3(spec.underside_color, spec.base_color * 0.78f, 0.25f + 0.35f * lobe01) * (1.0f + 0.05f * m1));

        // Upper boughs highlight sunlit tips and keep inner crevices cooler/darker.
        col_up1[i] = ClampColor(LerpVec3(spec.base_color * 0.84f, spec.tip_color, 0.35f + 0.65f * lobe01) * (1.0f + 0.08f * m1));
        col_up2[i] = ClampColor(LerpVec3(spec.base_color * 0.92f, spec.tip_color, 0.22f + 0.45f * lobe01) * (1.0f + 0.08f * m2));
        col_up3[i] = ClampColor(spec.base_color * (0.74f + 0.06f * lobe01 + 0.05f * m3));
    }

    const Vec3f apex{spec.center.x, spec.center.y, spec.center.z + spec.rise_height};
    const Vec3f col_apex = ClampColor(spec.tip_color * 1.06f);

    // Smooth underside normals (Ring 0 -> Ring 1).
    std::vector<Vec3f> n_under0(usegs, Vec3f{0.0f, 0.0f, 0.0f});
    std::vector<Vec3f> n_under1(usegs, Vec3f{0.0f, 0.0f, 0.0f});
    for (size_t i = 0; i < usegs; ++i) {
        const size_t i1 = (i + 1u) % usegs;
        const Vec3f fn = Vec3f::Cross(ring0[i1] - ring0[i], ring1[i1] - ring0[i]) +
                         Vec3f::Cross(ring1[i1] - ring0[i], ring1[i] - ring0[i]);
        n_under0[i] = n_under0[i] + fn;
        n_under0[i1] = n_under0[i1] + fn;
        n_under1[i] = n_under1[i] + fn;
        n_under1[i1] = n_under1[i1] + fn;
    }
    for (size_t i = 0; i < usegs; ++i) {
        n_under0[i] = (n_under0[i].LengthSquared() > 1e-8f) ? n_under0[i].Normalized() : Vec3f{0.0f, 0.0f, -1.0f};
        n_under1[i] = (n_under1[i].LengthSquared() > 1e-8f) ? n_under1[i].Normalized() : Vec3f{0.0f, 0.0f, -1.0f};
    }

    // Smooth upper needle normals (Ring 1 -> Ring 2 -> Ring 3 or Apex).
    std::vector<Vec3f> n_up1(usegs, Vec3f{0.0f, 0.0f, 0.0f});
    std::vector<Vec3f> n_up2(usegs, Vec3f{0.0f, 0.0f, 0.0f});
    std::vector<Vec3f> n_up3(usegs, Vec3f{0.0f, 0.0f, 0.0f});
    for (size_t i = 0; i < usegs; ++i) {
        const size_t i1 = (i + 1u) % usegs;
        const Vec3f fn12 = Vec3f::Cross(ring1[i1] - ring1[i], ring2[i1] - ring1[i]) +
                           Vec3f::Cross(ring2[i1] - ring1[i], ring2[i] - ring1[i]);
        n_up1[i] = n_up1[i] + fn12;
        n_up1[i1] = n_up1[i1] + fn12;
        n_up2[i] = n_up2[i] + fn12;
        n_up2[i1] = n_up2[i1] + fn12;

        if (spec.pointed_apex) {
            const Vec3f fn2a = Vec3f::Cross(ring2[i1] - ring2[i], apex - ring2[i]);
            n_up2[i] = n_up2[i] + fn2a;
            n_up2[i1] = n_up2[i1] + fn2a;
        } else {
            const Vec3f fn23 = Vec3f::Cross(ring2[i1] - ring2[i], ring3[i1] - ring2[i]) +
                               Vec3f::Cross(ring3[i1] - ring2[i], ring3[i] - ring2[i]);
            n_up2[i] = n_up2[i] + fn23;
            n_up2[i1] = n_up2[i1] + fn23;
            n_up3[i] = n_up3[i] + fn23;
            n_up3[i1] = n_up3[i1] + fn23;
        }
    }
    for (size_t i = 0; i < usegs; ++i) {
        const float theta = static_cast<float>(i) * step;
        const Vec3f fallback = Vec3f{std::cos(theta), std::sin(theta), 0.6f}.Normalized();
        n_up1[i] = (n_up1[i].LengthSquared() > 1e-8f) ? n_up1[i].Normalized() : fallback;
        n_up2[i] = (n_up2[i].LengthSquared() > 1e-8f) ? n_up2[i].Normalized() : fallback;
        n_up3[i] = (n_up3[i].LengthSquared() > 1e-8f) ? n_up3[i].Normalized() : fallback;
    }

    for (size_t i = 0; i < usegs; ++i) {
        const size_t i1 = (i + 1u) % usegs;
        const float u0 = static_cast<float>(i) / static_cast<float>(segs);
        const float u1 = static_cast<float>(i + 1u) / static_cast<float>(segs);

        // Closed shadowed underside skirt (Ring 0 -> Ring 1).
        AppendSmoothColoredQuadUE5(
            mesh,
            ring0[i], ring0[i1], ring1[i1], ring1[i],
            n_under0[i], n_under0[i1], n_under1[i1], n_under1[i],
            {u0, 0.0f}, {u1, 0.0f}, {u1, 0.35f}, {u0, 0.35f},
            col_under0[i], col_under0[i1], col_under1[i1], col_under1[i]);

        // Lower-to-mid upper needle bough slope (Ring 1 -> Ring 2).
        AppendSmoothColoredQuadUE5(
            mesh,
            ring1[i], ring1[i1], ring2[i1], ring2[i],
            n_up1[i], n_up1[i1], n_up2[i1], n_up2[i],
            {u0, 0.35f}, {u1, 0.35f}, {u1, 0.72f}, {u0, 0.72f},
            col_up1[i], col_up1[i1], col_up2[i1], col_up2[i]);

        if (spec.pointed_apex) {
            AppendSmoothColoredTriUE5(
                mesh,
                ring2[i], ring2[i1], apex,
                n_up2[i], n_up2[i1], Vec3f{0.0f, 0.0f, 1.0f},
                {u0, 0.72f}, {u1, 0.72f}, {0.5f * (u0 + u1), 1.0f},
                col_up2[i], col_up2[i1], col_apex);
        } else {
            AppendSmoothColoredQuadUE5(
                mesh,
                ring2[i], ring2[i1], ring3[i1], ring3[i],
                n_up2[i], n_up2[i1], n_up3[i1], n_up3[i],
                {u0, 0.72f}, {u1, 0.72f}, {u1, 1.0f}, {u0, 1.0f},
                col_up2[i], col_up2[i1], col_up3[i1], col_up3[i]);
        }
    }
}

struct FoliageClusterSpec {
    Vec3f center{};
    Vec3f radii{};
    int lon_segments = 10;
    int lat_segments = 6;
    float bump_amp = 0.14f;
    float flat_bottom = 0.20f;
    float phase = 0.0f;
    Vec3f base_color{};
};

void AppendFoliageCluster(
    MeshData& mesh,
    const FoliageClusterSpec& spec,
    const Vec3f& crown_center,
    const Vec3f& crown_radii) {
    const int lon_segs = std::max(6, spec.lon_segments);
    const int lat_segs = std::max(4, spec.lat_segments);
    const size_t ulon = static_cast<size_t>(lon_segs);
    const size_t ulat = static_cast<size_t>(lat_segs);

    auto eval_cluster_pos = [&](const Vec3f& dir) -> Vec3f {
        const float b1 = std::sin(3.0f * dir.x + 2.3f * dir.y + spec.phase) *
                         std::cos(2.7f * dir.y - 2.1f * dir.z + spec.phase * 0.7f);
        const float b2 = std::sin(5.2f * dir.x - 4.1f * dir.z + spec.phase * 1.3f) *
                         std::cos(4.6f * dir.y + 3.4f * dir.x - spec.phase * 0.9f);
        const float disp = 1.0f + spec.bump_amp * (0.68f * b1 + 0.32f * b2);
        float z_factor = dir.z;
        if (z_factor < 0.0f) {
            z_factor *= (1.0f - spec.flat_bottom * (-z_factor));
        }
        return {
            spec.center.x + spec.radii.x * dir.x * disp,
            spec.center.y + spec.radii.y * dir.y * disp,
            spec.center.z + spec.radii.z * z_factor * disp,
        };
    };

    // Unique vertex grid: south pole, (lat_segs - 1) interior latitude rings, north pole.
    const Vec3f south_pos = eval_cluster_pos({0.0f, 0.0f, -1.0f});
    const Vec3f north_pos = eval_cluster_pos({0.0f, 0.0f, 1.0f});
    const size_t interior_rings = ulat - 1u;

    std::vector<std::vector<Vec3f>> ring_pos(interior_rings, std::vector<Vec3f>(ulon));
    std::vector<std::vector<Vec3f>> ring_dir(interior_rings, std::vector<Vec3f>(ulon));
    std::vector<std::vector<Vec3f>> ring_nrm(interior_rings, std::vector<Vec3f>(ulon, Vec3f{0.0f, 0.0f, 0.0f}));

    for (size_t r = 0; r < interior_rings; ++r) {
        const float v = static_cast<float>(r + 1u) / static_cast<float>(lat_segs);
        const float phi = -0.5f * kPi + v * kPi;
        const float cp = std::cos(phi);
        const float sp = std::sin(phi);
        for (size_t lon = 0; lon < ulon; ++lon) {
            const float theta = (static_cast<float>(lon) / static_cast<float>(lon_segs)) * 2.0f * kPi;
            const Vec3f dir{cp * std::cos(theta), cp * std::sin(theta), sp};
            ring_dir[r][lon] = dir;
            ring_pos[r][lon] = eval_cluster_pos(dir);
        }
    }

    Vec3f south_nrm{0.0f, 0.0f, 0.0f};
    Vec3f north_nrm{0.0f, 0.0f, 0.0f};

    // Accumulate outward face normals across south cap, interior quads, and north cap.
    for (size_t lon = 0; lon < ulon; ++lon) {
        const size_t lon1 = (lon + 1u) % ulon;
        const Vec3f fn_s = Vec3f::Cross(ring_pos[0][lon1] - south_pos, ring_pos[0][lon] - south_pos);
        south_nrm = south_nrm + fn_s;
        ring_nrm[0][lon] = ring_nrm[0][lon] + fn_s;
        ring_nrm[0][lon1] = ring_nrm[0][lon1] + fn_s;

        const size_t top_r = interior_rings - 1u;
        const Vec3f fn_n = Vec3f::Cross(ring_pos[top_r][lon1] - ring_pos[top_r][lon], north_pos - ring_pos[top_r][lon]);
        north_nrm = north_nrm + fn_n;
        ring_nrm[top_r][lon] = ring_nrm[top_r][lon] + fn_n;
        ring_nrm[top_r][lon1] = ring_nrm[top_r][lon1] + fn_n;
    }

    for (size_t r = 0; r + 1u < interior_rings; ++r) {
        for (size_t lon = 0; lon < ulon; ++lon) {
            const size_t lon1 = (lon + 1u) % ulon;
            const Vec3f& a = ring_pos[r][lon];
            const Vec3f& b = ring_pos[r][lon1];
            const Vec3f& c = ring_pos[r + 1u][lon1];
            const Vec3f& d = ring_pos[r + 1u][lon];
            const Vec3f fn = Vec3f::Cross(b - a, c - a) + Vec3f::Cross(c - a, d - a);
            ring_nrm[r][lon] = ring_nrm[r][lon] + fn;
            ring_nrm[r][lon1] = ring_nrm[r][lon1] + fn;
            ring_nrm[r + 1u][lon1] = ring_nrm[r + 1u][lon1] + fn;
            ring_nrm[r + 1u][lon] = ring_nrm[r + 1u][lon] + fn;
        }
    }

    auto blend_canopy_normal = [&](const Vec3f& pos, const Vec3f& geom_acc, const Vec3f& fallback) -> Vec3f {
        const Vec3f n_geom = (geom_acc.LengthSquared() > 1e-8f) ? geom_acc.Normalized() : fallback;
        const Vec3f n_crown = Vec3f{
            (pos.x - crown_center.x) / std::max(crown_radii.x, 1.0f),
            (pos.y - crown_center.y) / std::max(crown_radii.y, 1.0f),
            (pos.z - crown_center.z) / std::max(crown_radii.z, 1.0f) + 0.22f,
        }.Normalized();
        // 72/28 blend preserves per-tuft micro-relief while unifying crown shading across overlapping lobes.
        return (n_geom * 0.72f + n_crown * 0.28f).Normalized();
    };

    auto eval_foliage_color = [&](const Vec3f& pos, const Vec3f& n, const Vec3f& local_dir) -> Vec3f {
        const float h = std::clamp((pos.z - 165.0f) / 275.0f, 0.0f, 1.0f);
        const float rx = (pos.x - crown_center.x) / std::max(crown_radii.x, 1.0f);
        const float ry = (pos.y - crown_center.y) / std::max(crown_radii.y, 1.0f);
        const float rz = (pos.z - crown_center.z) / std::max(crown_radii.z, 1.0f);
        const float radial = std::clamp(std::sqrt(rx * rx + ry * ry + rz * rz), 0.0f, 1.25f);
        const float local_under = std::clamp(-local_dir.z, 0.0f, 1.0f);

        const float ao = std::clamp(0.62f + 0.24f * radial + 0.20f * h - 0.16f * local_under, 0.50f, 1.08f);
        const float sun = std::clamp(0.45f * h + 0.35f * std::max(0.0f, n.z) + 0.20f * std::min(radial, 1.0f), 0.0f, 1.0f);
        const float mottle =
            0.65f * std::sin(0.038f * pos.x + 0.029f * pos.z) * std::cos(0.041f * pos.y - 0.023f * pos.z) +
            0.35f * std::sin(0.085f * pos.x + 0.072f * pos.y + 0.055f * pos.z);

        Vec3f col = spec.base_color * (ao + 0.10f * mottle);
        col.x += 0.055f * sun - 0.025f * local_under;
        col.y += 0.050f * sun - 0.015f * local_under;
        col.z += -0.012f * sun + 0.018f * local_under;
        return ClampColor(col);
    };

    south_nrm = blend_canopy_normal(south_pos, south_nrm, {0.0f, 0.0f, -1.0f});
    north_nrm = blend_canopy_normal(north_pos, north_nrm, {0.0f, 0.0f, 1.0f});
    const Vec3f south_col = eval_foliage_color(south_pos, south_nrm, {0.0f, 0.0f, -1.0f});
    const Vec3f north_col = eval_foliage_color(north_pos, north_nrm, {0.0f, 0.0f, 1.0f});

    std::vector<std::vector<Vec3f>> ring_col(interior_rings, std::vector<Vec3f>(ulon));
    for (size_t r = 0; r < interior_rings; ++r) {
        for (size_t lon = 0; lon < ulon; ++lon) {
            ring_nrm[r][lon] = blend_canopy_normal(ring_pos[r][lon], ring_nrm[r][lon], ring_dir[r][lon]);
            ring_col[r][lon] = eval_foliage_color(ring_pos[r][lon], ring_nrm[r][lon], ring_dir[r][lon]);
        }
    }

    const float v_south_ring = 1.0f / static_cast<float>(lat_segs);
    const float v_north_ring = static_cast<float>(lat_segs - 1) / static_cast<float>(lat_segs);
    const size_t top_r = interior_rings - 1u;

    for (size_t lon = 0; lon < ulon; ++lon) {
        const size_t lon1 = (lon + 1u) % ulon;
        const float u0 = static_cast<float>(lon) / static_cast<float>(lon_segs);
        const float u1 = static_cast<float>(lon + 1u) / static_cast<float>(lon_segs);

        AppendSmoothColoredTriUE5(
            mesh,
            south_pos, ring_pos[0][lon1], ring_pos[0][lon],
            south_nrm, ring_nrm[0][lon1], ring_nrm[0][lon],
            {0.5f * (u0 + u1), 0.0f}, {u1, v_south_ring}, {u0, v_south_ring},
            south_col, ring_col[0][lon1], ring_col[0][lon]);

        AppendSmoothColoredTriUE5(
            mesh,
            ring_pos[top_r][lon], ring_pos[top_r][lon1], north_pos,
            ring_nrm[top_r][lon], ring_nrm[top_r][lon1], north_nrm,
            {u0, v_north_ring}, {u1, v_north_ring}, {0.5f * (u0 + u1), 1.0f},
            ring_col[top_r][lon], ring_col[top_r][lon1], north_col);
    }

    for (size_t r = 0; r + 1u < interior_rings; ++r) {
        const float v0 = static_cast<float>(r + 1u) / static_cast<float>(lat_segs);
        const float v1 = static_cast<float>(r + 2u) / static_cast<float>(lat_segs);
        for (size_t lon = 0; lon < ulon; ++lon) {
            const size_t lon1 = (lon + 1u) % ulon;
            const float u0 = static_cast<float>(lon) / static_cast<float>(lon_segs);
            const float u1 = static_cast<float>(lon + 1u) / static_cast<float>(lon_segs);
            AppendSmoothColoredQuadUE5(
                mesh,
                ring_pos[r][lon], ring_pos[r][lon1], ring_pos[r + 1u][lon1], ring_pos[r + 1u][lon],
                ring_nrm[r][lon], ring_nrm[r][lon1], ring_nrm[r + 1u][lon1], ring_nrm[r + 1u][lon],
                {u0, v0}, {u1, v0}, {u1, v1}, {u0, v1},
                ring_col[r][lon], ring_col[r][lon1], ring_col[r + 1u][lon1], ring_col[r + 1u][lon]);
        }
    }
}

struct PalmFrondSpec {
    Vec3f origin{};
    float azimuth = 0.0f;
    float length = 220.0f;
    float max_width = 46.0f;
    float lift_height = 55.0f;
    float arch_drop = 95.0f;
    float droop_v = 16.0f;
    float roll = 0.0f;
    float phase = 0.0f;
    int steps = 7;
    Vec3f rachis_color{};
    Vec3f blade_base_color{};
    Vec3f blade_tip_color{};
    Vec3f underside_color{};
};

void AppendPalmFrond(MeshData& mesh, const PalmFrondSpec& spec) {
    const int steps = std::max(4, spec.steps);
    const size_t n_stations = static_cast<size_t>(steps);

    const Vec3f fwd{std::cos(spec.azimuth), std::sin(spec.azimuth), 0.0f};
    const Vec3f side{-std::sin(spec.azimuth), std::cos(spec.azimuth), 0.0f};
    const Vec3f up{0.0f, 0.0f, 1.0f};

    const float cr = std::cos(spec.roll);
    const float sr = std::sin(spec.roll);
    const Vec3f rolled_side = (side * cr + up * sr).Normalized();
    const Vec3f rolled_up = (up * cr - side * sr).Normalized();

    auto eval_spine = [&](float t) -> Vec3f {
        const float r = spec.length * t;
        const float z = spec.lift_height * std::sin(t * kPi * 0.72f) - spec.arch_drop * t * t;
        return spec.origin + fwd * r + up * z;
    };

    std::vector<Vec3f> top_pts(n_stations);
    std::vector<Vec3f> left_pts(n_stations);
    std::vector<Vec3f> right_pts(n_stations);
    std::vector<Vec3f> bot_pts(n_stations);
    std::vector<Vec3f> col_top(n_stations);
    std::vector<Vec3f> col_side(n_stations);
    std::vector<Vec3f> col_bot(n_stations);

    for (size_t s = 0; s < n_stations; ++s) {
        const float t = static_cast<float>(s) / static_cast<float>(steps);
        const Vec3f center = eval_spine(t);

        // Tapered pinnate silhouette: narrow petiole base, broad mid-blade, subtle leaflet serration.
        const float env = (s == 0u)
            ? 0.16f
            : std::clamp(0.18f + 0.88f * std::pow(std::sin(t * kPi), 0.72f), 0.14f, 1.0f);
        const float serrate = (s == 0u) ? 1.0f : (0.90f + 0.10f * std::sin(t * 20.0f + spec.phase));
        const float half_w = spec.max_width * env * serrate;
        const float ridge_h = std::max(2.2f, 5.5f * (1.0f - 0.65f * t));
        const float leaflet_droop = spec.droop_v * (0.25f + 0.75f * env);

        top_pts[s] = center + rolled_up * ridge_h;
        left_pts[s] = center - rolled_side * half_w - rolled_up * leaflet_droop;
        right_pts[s] = center + rolled_side * half_w - rolled_up * leaflet_droop;
        bot_pts[s] = center - rolled_up * (ridge_h * 0.85f + leaflet_droop * 0.45f);

        const float mottle = 0.06f * std::sin(9.0f * t + spec.phase);
        col_top[s] = ClampColor(LerpVec3(spec.rachis_color, spec.blade_tip_color, 0.35f + 0.55f * t) * (1.0f + mottle));
        col_side[s] = ClampColor(LerpVec3(spec.blade_base_color, spec.blade_tip_color, t) * (1.0f + mottle));
        col_bot[s] = ClampColor(LerpVec3(spec.underside_color, spec.blade_base_color * 0.72f, 0.45f * t));
    }

    const Vec3f tip_pt = eval_spine(1.0f);
    const Vec3f tip_col = ClampColor(spec.blade_tip_color * 1.04f);

    auto oriented_quad = [&](const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& d,
                             const Vec3f& outward_hint,
                             const Vec2f& uva, const Vec2f& uvb, const Vec2f& uvc, const Vec2f& uvd,
                             const Vec3f& ca, const Vec3f& cb, const Vec3f& cc, const Vec3f& cd) {
        Vec3f n = Vec3f::Cross(b - a, c - a) + Vec3f::Cross(c - a, d - a);
        if (n.LengthSquared() <= 1e-8f) {
            n = outward_hint.Normalized();
        } else {
            n = n.Normalized();
            if (Dot(n, outward_hint) < 0.0f) {
                n = n * -1.0f;
            }
        }
        AppendSmoothColoredQuadUE5(mesh, a, b, c, d, n, n, n, n, uva, uvb, uvc, uvd, ca, cb, cc, cd);
    };

    auto oriented_tri = [&](const Vec3f& a, const Vec3f& b, const Vec3f& c,
                            const Vec3f& outward_hint,
                            const Vec2f& uva, const Vec2f& uvb, const Vec2f& uvc,
                            const Vec3f& ca, const Vec3f& cb, const Vec3f& cc) {
        Vec3f n = Vec3f::Cross(b - a, c - a);
        if (n.LengthSquared() <= 1e-8f) {
            n = outward_hint.Normalized();
        } else {
            n = n.Normalized();
            if (Dot(n, outward_hint) < 0.0f) {
                n = n * -1.0f;
            }
        }
        AppendSmoothColoredTriUE5(mesh, a, b, c, n, n, n, uva, uvb, uvc, ca, cb, cc);
    };

    for (size_t s = 0; s + 1u < n_stations; ++s) {
        const float v0 = static_cast<float>(s) / static_cast<float>(steps);
        const float v1 = static_cast<float>(s + 1u) / static_cast<float>(steps);
        // Upper-left & upper-right sunlit leaflet slopes
        oriented_quad(top_pts[s], left_pts[s], left_pts[s + 1u], top_pts[s + 1u],
            (rolled_up - rolled_side * 0.45f).Normalized(),
            {0.5f, v0}, {0.0f, v0}, {0.0f, v1}, {0.5f, v1},
            col_top[s], col_side[s], col_side[s + 1u], col_top[s + 1u]);
        oriented_quad(top_pts[s], top_pts[s + 1u], right_pts[s + 1u], right_pts[s],
            (rolled_up + rolled_side * 0.45f).Normalized(),
            {0.5f, v0}, {0.5f, v1}, {1.0f, v1}, {1.0f, v0},
            col_top[s], col_top[s + 1u], col_side[s + 1u], col_side[s]);
        // Lower-left & lower-right shadowed undersides
        oriented_quad(bot_pts[s], bot_pts[s + 1u], left_pts[s + 1u], left_pts[s],
            (rolled_up * -1.0f - rolled_side * 0.35f).Normalized(),
            {0.5f, v0}, {0.5f, v1}, {0.0f, v1}, {0.0f, v0},
            col_bot[s], col_bot[s + 1u], col_side[s + 1u], col_side[s]);
        oriented_quad(bot_pts[s], right_pts[s], right_pts[s + 1u], bot_pts[s + 1u],
            (rolled_up * -1.0f + rolled_side * 0.35f).Normalized(),
            {0.5f, v0}, {1.0f, v0}, {1.0f, v1}, {0.5f, v1},
            col_bot[s], col_side[s], col_side[s + 1u], col_bot[s + 1u]);
    }

    const size_t last = n_stations - 1u;
    const float vl = static_cast<float>(last) / static_cast<float>(steps);
    oriented_tri(top_pts[last], left_pts[last], tip_pt,
        (rolled_up - rolled_side * 0.4f).Normalized(),
        {0.5f, vl}, {0.0f, vl}, {0.5f, 1.0f},
        col_top[last], col_side[last], tip_col);
    oriented_tri(top_pts[last], tip_pt, right_pts[last],
        (rolled_up + rolled_side * 0.4f).Normalized(),
        {0.5f, vl}, {0.5f, 1.0f}, {1.0f, vl},
        col_top[last], tip_col, col_side[last]);
    oriented_tri(bot_pts[last], tip_pt, left_pts[last],
        (rolled_up * -1.0f - rolled_side * 0.3f).Normalized(),
        {0.5f, vl}, {0.5f, 1.0f}, {0.0f, vl},
        col_bot[last], tip_col, col_side[last]);
    oriented_tri(bot_pts[last], right_pts[last], tip_pt,
        (rolled_up * -1.0f + rolled_side * 0.3f).Normalized(),
        {0.5f, vl}, {1.0f, vl}, {0.5f, 1.0f},
        col_bot[last], col_side[last], tip_col);
}

void AppendDomedTube(
    MeshData& mesh,
    const std::vector<WoodRing>& rings,
    int segments,
    const Vec3f& ridge_color,
    const Vec3f& valley_color,
    float dome_height,
    bool flat_base = false) {
    if (rings.size() < 2u) {
        return;
    }
    std::vector<WoodRing> domed = rings;
    const WoodRing& last = rings.back();
    const Vec3f tip_dir = (last.center - rings[rings.size() - 2u].center).Normalized();
    const float h = std::max(dome_height, last.radius * 0.65f);
    for (int k = 1; k <= 3; ++k) {
        const float phi = static_cast<float>(k) * (kPi * 0.5f) / 3.4f;
        const float cp = std::cos(phi);
        const float sp = std::sin(phi);
        WoodRing r = last;
        r.center = last.center + tip_dir * (h * sp);
        r.radius = std::max(3.5f, last.radius * cp);
        r.flute_amp = last.flute_amp * cp;
        r.shade = std::min(1.12f, last.shade + 0.08f * sp);
        domed.push_back(r);
    }
    AppendWoodTube(mesh, domed, segments, ridge_color, valley_color, true, flat_base);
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
        AppendBox(m, {25.0f, -95.0f, 82.0f}, {320.0f, 8.0f, 12.0f}, hub_col);
        AppendBox(m, {25.0f,  95.0f, 82.0f}, {320.0f, 8.0f, 12.0f}, hub_col);
        // Boiler + smokebox + brass bands
        AppendCylinderX(m, {40.0f, 0.0f, 145.0f}, 76.0f, 340.0f, 16, body_col);
        AppendCylinderX(m, {230.0f, 0.0f, 145.0f}, 78.0f, 100.0f, 16, chassis_col);
        for (int b = -1; b <= 1; ++b) {
            AppendCylinderX(m, {40.0f + static_cast<float>(b) * 100.0f, 0.0f, 145.0f}, 78.5f, 12.0f, 16, brass_col);
        }
        AppendBox(m, {55.0f, -98.0f, 86.0f}, {400.0f, 24.0f, 12.0f}, chassis_col);
        AppendBox(m, {55.0f,  98.0f, 86.0f}, {400.0f, 24.0f, 12.0f}, chassis_col);
        // Cab
        AppendBox(m, {-190.0f, 0.0f, 162.0f}, {165.0f, 206.0f, 195.0f}, body_col);
        for (float side : {-1.0f, 1.0f}) {
            const float y = side * 106.0f;
            for (float x : {-232.0f, -150.0f}) {
                AppendBox(m, {x, y, 210.0f}, {52.0f, 8.0f, 68.0f}, glass_col);
                AppendBox(m, {x, side * 111.0f, 210.0f}, {58.0f, 3.0f, 74.0f}, brass_col);
                AppendBox(m, {x, side * 113.0f, 210.0f}, {5.0f, 3.5f, 70.0f}, body_col);
            }
        }
        AppendPitchedRoof(m, {-190.0f, 0.0f, 258.0f}, 205.0f, 224.0f, 38.0f, chassis_col);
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
    const Vec3f plinth_col{0.44f, 0.43f, 0.40f};
    const Vec3f brick_col{0.64f, 0.28f, 0.21f};
    const Vec3f brick_dark_col{0.52f, 0.22f, 0.17f};
    const Vec3f trim_col{0.78f, 0.75f, 0.69f};
    const Vec3f steel_col{0.20f, 0.23f, 0.27f};
    const Vec3f shutter_col{0.34f, 0.37f, 0.41f};
    const Vec3f roof_col{0.30f, 0.34f, 0.39f};
    const Vec3f roof_trim_col{0.23f, 0.26f, 0.30f};
    const Vec3f glass_col{0.44f, 0.64f, 0.80f};
    const Vec3f warning_col{0.86f, 0.70f, 0.16f};
    const Vec3f lamp_col{0.96f, 0.91f, 0.72f};
    const Vec3f tank_col{0.48f, 0.50f, 0.52f};
    const Vec3f coal_col{0.15f, 0.16f, 0.18f};

    // Keep the central track corridor and interior bay completely unobstructed
    // (clear Y in [-165, +165], Z in [0, 393], X in [-360, +800]) so underlying
    // terrain/rail ballast remains visible and all scaled locomotives (including
    // electric pantographs up to ~374 cm) and wagons pass cleanly through +X.

    // Lower stone masonry plinth along side and rear walls (inner |Y| >= 201 cm).
    AppendBox(m, {0.0f, -235.0f, 37.0f}, {876.0f, 68.0f, 74.0f}, plinth_col);
    AppendBox(m, {0.0f,  235.0f, 37.0f}, {876.0f, 68.0f, 74.0f}, plinth_col);
    AppendBox(m, {-405.0f, 0.0f, 37.0f}, {68.0f, 410.0f, 74.0f}, plinth_col);
    // High-contrast +X entrance roof fascia & ground threshold stripes so entrance direction reads from rear/high angles.
    AppendBox(m, {442.0f, 0.0f, 424.0f}, {22.0f, 460.0f, 26.0f}, warning_col);
    AppendBox(m, {460.0f, -210.0f, 12.0f}, {90.0f, 44.0f, 24.0f}, warning_col);
    AppendBox(m, {460.0f,  210.0f, 12.0f}, {90.0f, 44.0f, 24.0f}, warning_col);

    // Main brick workshop side walls and closed -X rear wall above plinth.
    AppendBox(m, {0.0f, -235.0f, 247.0f}, {870.0f, 60.0f, 346.0f}, brick_col);
    AppendBox(m, {0.0f,  235.0f, 247.0f}, {870.0f, 60.0f, 346.0f}, brick_col);
    AppendBox(m, {-405.0f, 0.0f, 247.0f}, {60.0f, 416.0f, 346.0f}, brick_col);

    // Exterior structural brick pilasters along side and rear walls.
    for (float px : {-420.0f, -140.0f, 140.0f, 420.0f}) {
        AppendBox(m, {px, -270.0f, 210.0f}, {34.0f, 14.0f, 420.0f}, brick_dark_col);
        AppendBox(m, {px,  270.0f, 210.0f}, {34.0f, 14.0f, 420.0f}, brick_dark_col);
    }
    for (float py : {-125.0f, 125.0f}) {
        AppendBox(m, {-440.0f, py, 210.0f}, {14.0f, 34.0f, 420.0f}, brick_dark_col);
    }

    // Stone eave belt courses along both side walls.
    AppendBox(m, {0.0f, -270.0f, 414.0f}, {884.0f, 16.0f, 14.0f}, trim_col);
    AppendBox(m, {0.0f,  270.0f, 414.0f}, {884.0f, 16.0f, 14.0f}, trim_col);

    // Framed multi-pane industrial workshop windows: 3 bays on -Y, 2 bays on +Y
    // (front +Y bay holds the personnel service door so frames never overlap).
    for (float sy : {-1.0f, 1.0f}) {
        for (float wx : {-280.0f, 0.0f, 280.0f}) {
            if (sy > 0.0f && wx > 200.0f) {
                continue;
            }
            const float wy_outer = sy * 267.0f;
            AppendBox(m, {wx, wy_outer, 235.0f}, {176.0f, 10.0f, 148.0f}, steel_col);
            AppendBox(m, {wx, wy_outer + sy * 2.0f, 235.0f}, {160.0f, 8.0f, 132.0f}, glass_col);
            AppendBox(m, {wx, wy_outer + sy * 4.0f, 235.0f}, {8.0f, 6.0f, 134.0f}, steel_col);
            AppendBox(m, {wx, wy_outer + sy * 4.0f, 158.0f}, {188.0f, 16.0f, 12.0f}, trim_col);
        }
    }

    // High clerestory window on the closed -X rear wall.
    AppendBox(m, {-437.0f, 0.0f, 275.0f}, {10.0f, 176.0f, 110.0f}, steel_col);
    AppendBox(m, {-439.0f, 0.0f, 275.0f}, {8.0f, 160.0f, 94.0f}, glass_col);
    AppendBox(m, {-441.0f, 0.0f, 275.0f}, {6.0f, 8.0f, 96.0f}, steel_col);
    AppendBox(m, {-441.0f, 0.0f, 217.0f}, {16.0f, 188.0f, 12.0f}, trim_col);

    // Interior rear rail buffer beam flush against the -X rear wall (X <= -362 cm).
    AppendBox(m, {-370.0f, 0.0f, 72.0f}, {10.0f, 210.0f, 26.0f}, steel_col);
    AppendBox(m, {-364.0f, 0.0f, 72.0f}, {3.0f, 190.0f, 10.0f}, warning_col);

    // Front +X portal facade with REAL OPEN FRAMED APERTURE (clear Y in [-165, +165], Z in [0, 393]).
    // Flanking brick portal piers and stone base plinths.
    AppendBox(m, {416.0f, -206.0f, 210.0f}, {42.0f, 62.0f, 420.0f}, brick_col);
    AppendBox(m, {416.0f,  206.0f, 210.0f}, {42.0f, 62.0f, 420.0f}, brick_col);
    AppendBox(m, {416.0f, -206.0f, 37.0f}, {48.0f, 66.0f, 74.0f}, plinth_col);
    AppendBox(m, {416.0f,  206.0f, 37.0f}, {48.0f, 66.0f, 74.0f}, plinth_col);

    // Heavy structural steel portal jambs framing the open locomotive passage.
    AppendBox(m, {420.0f, -171.0f, 200.0f}, {52.0f, 12.0f, 400.0f}, steel_col);
    AppendBox(m, {420.0f,  171.0f, 200.0f}, {52.0f, 12.0f, 400.0f}, steel_col);

    // Heavy structural steel header lintel, stone fascia cap, and clearance stripe above Z=398 cm.
    AppendBox(m, {422.0f, 0.0f, 414.0f}, {56.0f, 400.0f, 32.0f}, steel_col);
    AppendBox(m, {426.0f, 0.0f, 434.0f}, {58.0f, 430.0f, 12.0f}, trim_col);
    AppendBox(m, {451.0f, 0.0f, 404.0f}, {4.0f, 336.0f, 10.0f}, warning_col);

    // Partially raised steel roller shutter tucked cleanly above vehicle envelope (Z >= 393 cm).
    AppendBox(m, {404.0f, 0.0f, 404.0f}, {14.0f, 328.0f, 20.0f}, shutter_col);
    AppendBox(m, {404.0f, 0.0f, 395.0f}, {16.0f, 328.0f, 4.0f}, steel_col);

    // Overhead entrance rain hood and warm portal work lamp projecting forward of the +X gable.
    AppendBox(m, {472.0f, 0.0f, 439.0f}, {44.0f, 380.0f, 10.0f}, steel_col);
    AppendBox(m, {470.0f, 0.0f, 430.0f}, {18.0f, 90.0f, 8.0f}, lamp_col);

    // Trackside clearance bollards flanking the +X entrance (outside |Y| <= 165 cm).
    AppendCylinderZ(m, {456.0f, -192.0f, 0.0f}, 11.0f, 11.0f, 84.0f, 8, warning_col);
    AppendCylinderZ(m, {456.0f,  192.0f, 0.0f}, 11.0f, 11.0f, 84.0f, 8, warning_col);
    AppendCylinderZ(m, {456.0f, -192.0f, 84.0f}, 12.0f, 9.0f, 10.0f, 8, steel_col);
    AppendCylinderZ(m, {456.0f,  192.0f, 84.0f}, 12.0f, 9.0f, 10.0f, 8, steel_col);

    // Pitched industrial workshop roof, ridge cap, and eaves gutters.
    AppendPitchedRoof(m, {0.0f, 0.0f, 420.0f}, 900.0f, 600.0f, 135.0f, roof_col);
    AppendBox(m, {0.0f, 0.0f, 557.0f}, {906.0f, 26.0f, 12.0f}, roof_trim_col);
    AppendBox(m, {0.0f, -300.0f, 418.0f}, {902.0f, 14.0f, 12.0f}, steel_col);
    AppendBox(m, {0.0f,  300.0f, 418.0f}, {902.0f, 14.0f, 12.0f}, steel_col);

    // Clerestory roof ventilation monitor straddling the ridge.
    AppendBox(m, {-10.0f, 0.0f, 550.0f}, {480.0f, 146.0f, 48.0f}, steel_col);
    AppendBox(m, {-10.0f, -74.0f, 554.0f}, {448.0f, 4.0f, 24.0f}, glass_col);
    AppendBox(m, {-10.0f,  74.0f, 554.0f}, {448.0f, 4.0f, 24.0f}, glass_col);
    AppendPitchedRoof(m, {-10.0f, 0.0f, 574.0f}, 500.0f, 168.0f, 34.0f, roof_trim_col);

    // Twin engine-shed roof smoke/exhaust ventilators with rain caps.
    for (float sx : {-295.0f, 285.0f}) {
        AppendCylinderZ(m, {sx, 0.0f, 540.0f}, 20.0f, 17.0f, 64.0f, 10, steel_col);
        AppendCylinderZ(m, {sx, 0.0f, 604.0f}, 28.0f, 8.0f, 14.0f, 10, roof_trim_col);
    }

    // Restrained exterior rail-yard service details along -Y side wall (outside clear bay).
    // Elevated sand/water tank on steel cradles, low coal/sand bunker, and air-compressor cabinet.
    AppendBox(m, {-305.0f, -302.0f, 46.0f}, {14.0f, 48.0f, 92.0f}, steel_col);
    AppendBox(m, {-225.0f, -302.0f, 46.0f}, {14.0f, 48.0f, 92.0f}, steel_col);
    AppendCylinderX(m, {-265.0f, -302.0f, 114.0f}, 28.0f, 128.0f, 10, tank_col);
    AppendBox(m, {60.0f, -298.0f, 34.0f}, {110.0f, 52.0f, 68.0f}, plinth_col);
    AppendBox(m, {60.0f, -298.0f, 66.0f}, {96.0f, 40.0f, 12.0f}, coal_col);
    AppendBox(m, {260.0f, -292.0f, 56.0f}, {58.0f, 38.0f, 112.0f}, steel_col);

    // Workshop personnel side door centered in the front +Y wall bay.
    AppendBox(m, {280.0f, 268.0f, 106.0f}, {66.0f, 10.0f, 184.0f}, steel_col);
    AppendBox(m, {280.0f, 270.0f, 106.0f}, {54.0f, 8.0f, 172.0f}, shutter_col);
    AppendBox(m, {280.0f, 272.0f, 152.0f}, {32.0f, 6.0f, 36.0f}, glass_col);
    AppendBox(m, {280.0f, 282.0f, 204.0f}, {78.0f, 28.0f, 8.0f}, steel_col);

    return m;
}

MeshData ProceduralModels::BuildStationMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;

    // Open-track twin side platforms authored with the rail centerline along
    // local X at y = 0. The central corridor (|y| <= 150 cm ballast, 109 cm
    // train width, 373.7 cm train height, 560 cm overhead catenary) stays
    // completely unobstructed while platforms remain strictly within +-800 cm.
    const Vec3f stone_col{0.68f, 0.66f, 0.62f};
    const Vec3f plinth_col{0.44f, 0.43f, 0.40f};
    const Vec3f coping_col{0.80f, 0.78f, 0.73f};
    const Vec3f kerb_col{0.58f, 0.56f, 0.52f};
    const Vec3f joint_col{0.56f, 0.54f, 0.50f};
    const Vec3f stripe_col{0.92f, 0.77f, 0.18f};
    const Vec3f canopy_col{0.24f, 0.42f, 0.62f};
    const Vec3f fascia_col{0.84f, 0.82f, 0.76f};
    const Vec3f glass_col{0.68f, 0.78f, 0.84f};
    const Vec3f post_col{0.26f, 0.30f, 0.35f};
    const Vec3f iron_col{0.20f, 0.22f, 0.25f};
    const Vec3f brick_col{0.62f, 0.31f, 0.22f};
    const Vec3f timber_col{0.48f, 0.31f, 0.18f};
    const Vec3f lamp_col{0.96f, 0.90f, 0.68f};
    const Vec3f sign_col{0.14f, 0.22f, 0.34f};

    for (const float side : {-1.0f, 1.0f}) {
        // Ground platform deck, trackside retaining plinth, coping, safety line,
        // and paving joints — all seated solidly at z = 0 and clear of |y| <= 150 cm.
        AppendBox(surface, {0.0f, side * 466.0f, 44.0f}, {1584.0f, 588.0f, 88.0f}, stone_col);
        AppendBox(surface, {0.0f, side * 183.0f, 37.0f}, {1584.0f, 26.0f, 74.0f}, plinth_col);
        AppendBox(surface, {0.0f, side * 197.0f, 84.0f}, {1584.0f, 54.0f, 20.0f}, coping_col);
        AppendBox(surface, {0.0f, side * 240.0f, 91.5f}, {1584.0f, 24.0f, 7.0f}, stripe_col);
        AppendBox(surface, {0.0f, side * 744.0f, 90.0f}, {1584.0f, 32.0f, 8.0f}, kerb_col);
        for (const float jx : {-594.0f, -198.0f, 198.0f, 594.0f}) {
            AppendBox(surface, {jx, side * 490.0f, 88.5f}, {10.0f, 468.0f, 5.0f}, joint_col);
        }

        // Above-ground canopy columns, transverse trusses, fascia beams, pitched
        // roof, and glazed clerestory — seated on the platform deck and staying
        // below the 560 cm overhead catenary contact wire.
        const float col_y = side * 470.0f;
        for (const float px : {-480.0f, 0.0f, 480.0f}) {
            AppendBox(m, {px, col_y, 99.0f}, {46.0f, 46.0f, 26.0f}, iron_col);
            AppendCylinderZ(m, {px, col_y, 110.0f}, 16.0f, 13.0f, 228.0f, 10, post_col);
            AppendBox(m, {px, col_y, 342.0f}, {42.0f, 42.0f, 16.0f}, iron_col);
            AppendBox(m, {px, col_y, 345.0f}, {24.0f, 440.0f, 18.0f}, post_col);
        }
        AppendBox(m, {0.0f, side * 246.0f, 350.0f}, {1280.0f, 14.0f, 24.0f}, fascia_col);
        AppendBox(m, {0.0f, side * 694.0f, 350.0f}, {1280.0f, 14.0f, 24.0f}, fascia_col);
        AppendPitchedRoof(m, {0.0f, col_y, 354.0f}, 1296.0f, 468.0f, 76.0f, canopy_col);
        AppendBox(m, {0.0f, col_y, 434.0f}, {1120.0f, 72.0f, 20.0f}, glass_col);
        AppendBox(m, {0.0f, col_y, 448.0f}, {1136.0f, 22.0f, 8.0f}, iron_col);

        // Platform-end lamp posts.
        for (const float lx : {-710.0f, 710.0f}) {
            const float ly = side * 520.0f;
            AppendBox(m, {lx, ly, 97.0f}, {28.0f, 28.0f, 22.0f}, iron_col);
            AppendCylinderZ(m, {lx, ly, 106.0f}, 9.0f, 6.5f, 198.0f, 8, iron_col);
            AppendBox(m, {lx, ly, 314.0f}, {26.0f, 26.0f, 24.0f}, lamp_col);
            AppendBox(m, {lx, ly, 330.0f}, {34.0f, 34.0f, 8.0f}, iron_col);
        }
    }

    // Compact brick-and-glass waiting shelter on the +Y platform.
    AppendBox(m, {0.0f, 720.0f, 128.0f}, {440.0f, 24.0f, 84.0f}, brick_col);
    AppendBox(m, {0.0f, 720.0f, 218.0f}, {420.0f, 16.0f, 96.0f}, glass_col);
    AppendBox(m, {0.0f, 716.0f, 274.0f}, {456.0f, 36.0f, 16.0f}, iron_col);
    for (const float px : {-212.0f, 0.0f, 212.0f}) {
        AppendBox(m, {px, 720.0f, 177.0f}, {22.0f, 26.0f, 182.0f}, iron_col);
    }
    for (const float sx : {-212.0f, 212.0f}) {
        AppendBox(m, {sx, 662.0f, 128.0f}, {20.0f, 116.0f, 84.0f}, brick_col);
        AppendBox(m, {sx, 662.0f, 218.0f}, {14.0f, 108.0f, 96.0f}, glass_col);
    }
    AppendBox(m, {0.0f, 664.0f, 286.0f}, {468.0f, 144.0f, 14.0f}, canopy_col);

    // Hanging enamel station nameboard under the +Y center canopy truss.
    for (const float hx : {-110.0f, 110.0f}) {
        AppendBox(m, {hx, 330.0f, 340.0f}, {8.0f, 8.0f, 28.0f}, iron_col);
    }
    AppendBox(m, {0.0f, 330.0f, 308.0f}, {268.0f, 16.0f, 40.0f}, sign_col);
    AppendBox(m, {0.0f, 321.0f, 308.0f}, {248.0f, 4.0f, 10.0f}, fascia_col);

    // Back-edge safety balustrade along the -Y platform.
    for (const float rx : {-680.0f, -454.0f, -227.0f, 0.0f, 227.0f, 454.0f, 680.0f}) {
        AppendBox(m, {rx, -732.0f, 137.0f}, {14.0f, 14.0f, 102.0f}, iron_col);
    }
    AppendBox(m, {0.0f, -732.0f, 184.0f}, {1374.0f, 12.0f, 10.0f}, iron_col);
    AppendBox(m, {0.0f, -732.0f, 138.0f}, {1374.0f, 10.0f, 8.0f}, iron_col);

    // Passenger benches on both platforms.
    auto append_bench = [&](float bx, float by, float side) {
        for (const float dx : {-58.0f, 58.0f}) {
            AppendBox(m, {bx + dx, by, 102.0f}, {12.0f, 34.0f, 32.0f}, iron_col);
        }
        AppendBox(m, {bx, by, 122.0f}, {148.0f, 38.0f, 10.0f}, timber_col);
        AppendBox(m, {bx, by + side * 16.0f, 146.0f}, {148.0f, 10.0f, 34.0f}, timber_col);
    };
    append_bench(-340.0f, 540.0f, 1.0f);
    append_bench( 340.0f, 540.0f, 1.0f);
    append_bench(-240.0f, -560.0f, -1.0f);
    append_bench( 240.0f, -560.0f, -1.0f);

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
    return FacilityModels::BuildDockMesh();
}

MeshData ProceduralModels::BuildAirportMesh() {
    return FacilityModels::BuildAirportMesh(AirportArchetype::SmallAirfield);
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

MeshData ProceduralModels::BuildPathSignalPostMesh(bool green_aspect) {
    MeshData m;
    const Vec3f post_col{0.34f, 0.38f, 0.44f};
    const Vec3f collar_col{0.94f, 0.86f, 0.24f}; // High-contrast yellow PBS collar
    const Vec3f hood_col{0.12f, 0.14f, 0.18f};
    const Vec3f lamp_col = green_aspect ? Vec3f{0.12f, 0.98f, 0.36f} : Vec3f{0.98f, 0.14f, 0.14f};

    // Taller mast with bright yellow path-signal identification band
    AppendCylinderZ(m, {0.0f, 0.0f, 0.0f}, 17.0f, 13.0f, 320.0f, 8, post_col);
    AppendBox(m, {0.0f, 0.0f, 170.0f}, {36.0f, 36.0f, 44.0f}, collar_col);
    // Wider twin-aspect hooded path-signal head + white border plate
    AppendBox(m, {-4.0f, 0.0f, 308.0f}, {16.0f, 84.0f, 124.0f}, {0.90f, 0.92f, 0.95f});
    AppendBox(m, {6.0f, 0.0f, 308.0f}, {44.0f, 68.0f, 108.0f}, hood_col);
    // Active aspect lamp (top for green/clear, bottom for red/stop)
    const float lamp_z = green_aspect ? 330.0f : 284.0f;
    AppendBox(m, {28.0f, 0.0f, lamp_z}, {18.0f, 40.0f, 40.0f}, lamp_col);
    // Visor hood above the active lamp
    AppendBox(m, {34.0f, 0.0f, lamp_z + 24.0f}, {32.0f, 46.0f, 10.0f}, hood_col);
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

MeshData ProceduralModels::BuildBuoyMesh() {
    MeshData m;
    const Vec3f hull_red{0.86f, 0.16f, 0.14f};
    const Vec3f stripe_white{0.95f, 0.96f, 0.97f};
    const Vec3f beacon_amber{0.98f, 0.82f, 0.16f};
    // Floating cylindrical maritime float + red/white striped tower + top beacon lamp
    AppendCylinderZ(m, {0.0f, 0.0f, 0.0f}, 115.0f, 95.0f, 70.0f, 12, hull_red);
    AppendCylinderZ(m, {0.0f, 0.0f, 70.0f}, 72.0f, 56.0f, 65.0f, 10, stripe_white);
    AppendCylinderZ(m, {0.0f, 0.0f, 135.0f}, 48.0f, 34.0f, 65.0f, 10, hull_red);
    AppendBox(m, {0.0f, 0.0f, 220.0f}, {52.0f, 52.0f, 44.0f}, beacon_amber);
    return m;
}

MeshData ProceduralModels::BuildLevelCrossingMesh() {
    MeshData m;
    const Vec3f post_dark{0.20f, 0.22f, 0.25f};
    const Vec3f stripe_red{0.92f, 0.16f, 0.14f};
    const Vec3f stripe_white{0.95f, 0.95f, 0.95f};
    const Vec3f lamp_red{0.98f, 0.18f, 0.12f};
    // Two opposite corner crossing posts with red/white striped barrier arms and twin warning lights
    const float offsets[2][2] = {{-380.0f, -380.0f}, {380.0f, 380.0f}};
    for (int i = 0; i < 2; ++i) {
        const float ox = offsets[i][0];
        const float oy = offsets[i][1];
        const float dir = (i == 0) ? 1.0f : -1.0f;
        AppendCylinderZ(m, {ox, oy, 0.0f}, 24.0f, 18.0f, 260.0f, 8, post_dark);
        // Warning light housing & twin red lamps
        AppendBox(m, {ox, oy, 240.0f}, {36.0f, 92.0f, 46.0f}, post_dark);
        AppendBox(m, {ox + dir * 20.0f, oy - 24.0f, 240.0f}, {16.0f, 26.0f, 26.0f}, lamp_red);
        AppendBox(m, {ox + dir * 20.0f, oy + 24.0f, 240.0f}, {16.0f, 26.0f, 26.0f}, lamp_red);
        // Striped barrier arm extending across half the road
        AppendBox(m, {ox + dir * 95.0f, oy, 115.0f}, {150.0f, 22.0f, 22.0f}, stripe_red);
        AppendBox(m, {ox + dir * 245.0f, oy, 115.0f}, {150.0f, 22.0f, 22.0f}, stripe_white);
    }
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

namespace {

/// Appends a closed rectangular structural strut/pipe/beam connecting `a` to `b`.
void AppendIndustryStrut(
    MeshData& mesh,
    const Vec3f& a,
    const Vec3f& b,
    float half_width,
    const Vec3f& color) {
    const Vec3f delta = b - a;
    const float len = delta.Length();
    if (len <= 1e-3f || half_width <= 1e-3f) {
        return;
    }
    const Vec3f dir = delta * (1.0f / len);
    const Vec3f ref = (std::abs(dir.z) < 0.92f) ? Vec3f{0.0f, 0.0f, 1.0f} : Vec3f{1.0f, 0.0f, 0.0f};
    const Vec3f u = Vec3f::Cross(ref, dir).Normalized() * half_width;
    const Vec3f v = Vec3f::Cross(dir, u).Normalized() * half_width;

    const Vec3f a0 = a - u - v;
    const Vec3f a1 = a + u - v;
    const Vec3f a2 = a + u + v;
    const Vec3f a3 = a - u + v;
    const Vec3f b0 = b - u - v;
    const Vec3f b1 = b + u - v;
    const Vec3f b2 = b + u + v;
    const Vec3f b3 = b - u + v;

    const float u_len = len / 200.0f;
    const float w_uv = (half_width * 2.0f) / 200.0f;
    const Vec3f nu = u.Normalized();
    const Vec3f nv = v.Normalized();

    AppendQuadUE5(mesh, a0, b0, b1, a1, nv * -1.0f, {0.0f, 0.0f}, {u_len, 0.0f}, {u_len, w_uv}, {0.0f, w_uv}, color);
    AppendQuadUE5(mesh, a1, b1, b2, a2, nu,         {0.0f, 0.0f}, {u_len, 0.0f}, {u_len, w_uv}, {0.0f, w_uv}, color);
    AppendQuadUE5(mesh, a2, b2, b3, a3, nv,         {0.0f, 0.0f}, {u_len, 0.0f}, {u_len, w_uv}, {0.0f, w_uv}, color);
    AppendQuadUE5(mesh, a3, b3, b0, a0, nu * -1.0f, {0.0f, 0.0f}, {u_len, 0.0f}, {u_len, w_uv}, {0.0f, w_uv}, color);
    AppendQuadUE5(mesh, a0, a1, a2, a3, dir * -1.0f, {0.0f, 0.0f}, {w_uv, 0.0f}, {w_uv, w_uv}, {0.0f, w_uv}, color);
    AppendQuadUE5(mesh, b0, b3, b2, b1, dir,         {0.0f, 0.0f}, {w_uv, 0.0f}, {w_uv, w_uv}, {0.0f, w_uv}, color);
}

/// Appends a revolved surface of revolution around +Z from `(radius, z_offset)` profile points.
void AppendIndustryLatheZ(
    MeshData& mesh,
    const Vec3f& base_center,
    const Vec2f* profile,
    size_t profile_count,
    int segments,
    bool cap_bottom,
    bool cap_top,
    const Vec3f& color) {
    if (profile == nullptr || profile_count < 2u || segments < 3) {
        return;
    }
    const float step = (2.0f * kPi) / static_cast<float>(segments);
    float max_r = 1.0f;
    for (size_t k = 0; k < profile_count; ++k) {
        max_r = std::max(max_r, profile[k].x);
    }
    const float circ = (2.0f * kPi * max_r) / 200.0f;

    for (size_t k = 0; k + 1u < profile_count; ++k) {
        const float r0 = profile[k].x;
        const float z0 = profile[k].y;
        const float r1 = profile[k + 1u].x;
        const float z1 = profile[k + 1u].y;
        const float dr = r1 - r0;
        const float dz = z1 - z0;
        if (std::abs(dr) <= 1e-4f && std::abs(dz) <= 1e-4f) {
            continue;
        }
        const float v0 = z0 / 200.0f;
        const float v1 = z1 / 200.0f;

        for (int i = 0; i < segments; ++i) {
            const float a0 = static_cast<float>(i) * step;
            const float a1 = static_cast<float>(i + 1) * step;
            const float c0 = std::cos(a0);
            const float s0 = std::sin(a0);
            const float c1 = std::cos(a1);
            const float s1 = std::sin(a1);
            const float mx = (c0 + c1) * 0.5f;
            const float my = (s0 + s1) * 0.5f;
            const Vec3f n = Vec3f{mx * dz, my * dz, -dr}.Normalized();
            const float u0 = (static_cast<float>(i) / static_cast<float>(segments)) * circ;
            const float u1 = (static_cast<float>(i + 1) / static_cast<float>(segments)) * circ;

            const Vec3f p00{base_center.x + c0 * r0, base_center.y + s0 * r0, base_center.z + z0};
            const Vec3f p10{base_center.x + c1 * r0, base_center.y + s1 * r0, base_center.z + z0};
            const Vec3f p11{base_center.x + c1 * r1, base_center.y + s1 * r1, base_center.z + z1};
            const Vec3f p01{base_center.x + c0 * r1, base_center.y + s0 * r1, base_center.z + z1};

            if (r0 <= 1e-3f && r1 > 1e-3f) {
                AppendTriUE5(mesh, p00, p11, p01, n, {u0, v0}, {u1, v1}, {u0, v1}, color);
            } else if (r1 <= 1e-3f && r0 > 1e-3f) {
                AppendTriUE5(mesh, p00, p10, p11, n, {u0, v0}, {u1, v0}, {u1, v1}, color);
            } else if (r0 > 1e-3f && r1 > 1e-3f) {
                AppendQuadUE5(mesh, p00, p10, p11, p01, n, {u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}, color);
            }
        }
    }

    if (cap_bottom && profile[0].x > 1.0f) {
        const float r = profile[0].x;
        const float z = base_center.z + profile[0].y;
        const Vec3f center{base_center.x, base_center.y, z};
        for (int i = 0; i < segments; ++i) {
            const float a0 = static_cast<float>(i) * step;
            const float a1 = static_cast<float>(i + 1) * step;
            const Vec3f p0{base_center.x + std::cos(a0) * r, base_center.y + std::sin(a0) * r, z};
            const Vec3f p1{base_center.x + std::cos(a1) * r, base_center.y + std::sin(a1) * r, z};
            AppendTriUE5(mesh, center, p0, p1, {0.0f, 0.0f, -1.0f}, {0.5f, 0.5f}, {0.0f, 0.0f}, {1.0f, 0.0f}, color);
        }
    }
    if (cap_top && profile[profile_count - 1u].x > 1.0f) {
        const float r = profile[profile_count - 1u].x;
        const float z = base_center.z + profile[profile_count - 1u].y;
        const Vec3f center{base_center.x, base_center.y, z};
        for (int i = 0; i < segments; ++i) {
            const float a0 = static_cast<float>(i) * step;
            const float a1 = static_cast<float>(i + 1) * step;
            const Vec3f p0{base_center.x + std::cos(a0) * r, base_center.y + std::sin(a0) * r, z};
            const Vec3f p1{base_center.x + std::cos(a1) * r, base_center.y + std::sin(a1) * r, z};
            AppendTriUE5(mesh, center, p1, p0, {0.0f, 0.0f, 1.0f}, {0.5f, 0.5f}, {1.0f, 0.0f}, {0.0f, 0.0f}, color);
        }
    }
}

/// Appends an open spoked winding/sheave wheel oriented in the XZ plane (axle along Y).
void AppendIndustryWheelY(
    MeshData& mesh,
    const Vec3f& center,
    float outer_r,
    float inner_r,
    float width_y,
    int segments,
    int spokes,
    const Vec3f& rim_col,
    const Vec3f& spoke_col) {
    const float hy = width_y * 0.5f;
    const float step = (2.0f * kPi) / static_cast<float>(segments);
    const float w_uv = width_y / 200.0f;
    const float circ = (2.0f * kPi * outer_r) / 200.0f;

    for (int i = 0; i < segments; ++i) {
        const float a0 = static_cast<float>(i) * step;
        const float a1 = static_cast<float>(i + 1) * step;
        const float c0 = std::cos(a0);
        const float s0 = std::sin(a0);
        const float c1 = std::cos(a1);
        const float s1 = std::sin(a1);
        const float u0 = (static_cast<float>(i) / static_cast<float>(segments)) * circ;
        const float u1 = (static_cast<float>(i + 1) / static_cast<float>(segments)) * circ;
        const Vec3f n_out = Vec3f{(c0 + c1) * 0.5f, 0.0f, (s0 + s1) * 0.5f}.Normalized();

        const Vec3f o0n{center.x + c0 * outer_r, center.y - hy, center.z + s0 * outer_r};
        const Vec3f o0p{center.x + c0 * outer_r, center.y + hy, center.z + s0 * outer_r};
        const Vec3f o1p{center.x + c1 * outer_r, center.y + hy, center.z + s1 * outer_r};
        const Vec3f o1n{center.x + c1 * outer_r, center.y - hy, center.z + s1 * outer_r};

        const Vec3f i0n{center.x + c0 * inner_r, center.y - hy, center.z + s0 * inner_r};
        const Vec3f i0p{center.x + c0 * inner_r, center.y + hy, center.z + s0 * inner_r};
        const Vec3f i1p{center.x + c1 * inner_r, center.y + hy, center.z + s1 * inner_r};
        const Vec3f i1n{center.x + c1 * inner_r, center.y - hy, center.z + s1 * inner_r};

        AppendQuadUE5(mesh, o0n, o0p, o1p, o1n, n_out,           {0.0f, u0}, {w_uv, u0}, {w_uv, u1}, {0.0f, u1}, rim_col);
        AppendQuadUE5(mesh, i0p, i0n, i1n, i1p, n_out * -1.0f,   {0.0f, u0}, {w_uv, u0}, {w_uv, u1}, {0.0f, u1}, rim_col);
        AppendQuadUE5(mesh, i0n, o0n, o1n, i1n, {0.0f, -1.0f, 0.0f}, {0.0f, u0}, {w_uv, u0}, {w_uv, u1}, {0.0f, u1}, rim_col);
        AppendQuadUE5(mesh, o0p, i0p, i1p, o1p, {0.0f,  1.0f, 0.0f}, {0.0f, u0}, {w_uv, u0}, {w_uv, u1}, {0.0f, u1}, rim_col);
    }

    AppendCylinderY(mesh, center, inner_r * 0.34f, width_y + 8.0f, 10, spoke_col);
    const float spoke_step = (2.0f * kPi) / static_cast<float>(spokes);
    for (int s = 0; s < spokes; ++s) {
        const float a = static_cast<float>(s) * spoke_step;
        const Vec3f tip{center.x + std::cos(a) * (inner_r + 2.0f), center.y, center.z + std::sin(a) * (inner_r + 2.0f)};
        AppendIndustryStrut(mesh, center, tip, 4.5f, spoke_col);
    }
}

/// Appends a traditional two-slope gambrel barn roof along X with closed gable ends.
void AppendIndustryGambrelRoof(
    MeshData& mesh,
    const Vec3f& base_center,
    float length_x,
    float width_y,
    float lower_h,
    float upper_h,
    float mid_y_ratio,
    const Vec3f& roof_col,
    const Vec3f& gable_col) {
    const float hx = length_x * 0.5f;
    const float hy = width_y * 0.5f;
    const float my = hy * mid_y_ratio;
    const float z0 = base_center.z;
    const float z1 = z0 + lower_h;
    const float z2 = z1 + upper_h;
    const float x0 = base_center.x - hx;
    const float x1 = base_center.x + hx;
    const float cy = base_center.y;

    const float ux = length_x / 200.0f;
    const float s_low = std::sqrt((hy - my) * (hy - my) + lower_h * lower_h) / 200.0f;
    const float s_up = std::sqrt(my * my + upper_h * upper_h) / 200.0f;

    const Vec3f e0n{x0, cy - hy, z0}, e1n{x1, cy - hy, z0};
    const Vec3f m0n{x0, cy - my, z1}, m1n{x1, cy - my, z1};
    const Vec3f p0{x0, cy, z2},       p1{x1, cy, z2};
    const Vec3f m0p{x0, cy + my, z1}, m1p{x1, cy + my, z1};
    const Vec3f e0p{x0, cy + hy, z0}, e1p{x1, cy + hy, z0};

    const Vec3f n_low_n = Vec3f{0.0f, -lower_h, hy - my}.Normalized();
    const Vec3f n_up_n  = Vec3f{0.0f, -upper_h, my}.Normalized();
    const Vec3f n_up_p  = Vec3f{0.0f,  upper_h, my}.Normalized();
    const Vec3f n_low_p = Vec3f{0.0f,  lower_h, hy - my}.Normalized();

    AppendQuadUE5(mesh, e0n, e1n, m1n, m0n, n_low_n, {0.0f, 0.0f}, {ux, 0.0f}, {ux, s_low}, {0.0f, s_low}, roof_col);
    AppendQuadUE5(mesh, m0n, m1n, p1,  p0,  n_up_n,  {0.0f, 0.0f}, {ux, 0.0f}, {ux, s_up},  {0.0f, s_up},  roof_col);
    AppendQuadUE5(mesh, p0,  p1,  m1p, m0p, n_up_p,  {0.0f, 0.0f}, {ux, 0.0f}, {ux, s_up},  {0.0f, s_up},  roof_col);
    AppendQuadUE5(mesh, m0p, m1p, e1p, e0p, n_low_p, {0.0f, 0.0f}, {ux, 0.0f}, {ux, s_low}, {0.0f, s_low}, roof_col);

    // Closed gable walls (-X and +X)
    AppendQuadUE5(mesh, e0p, e0n, m0n, m0p, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f}, {0.8f, 0.6f}, {0.2f, 0.6f}, gable_col);
    AppendTriUE5(mesh, m0p, m0n, p0, {-1.0f, 0.0f, 0.0f}, {0.2f, 0.6f}, {0.8f, 0.6f}, {0.5f, 1.0f}, gable_col);
    AppendQuadUE5(mesh, e1n, e1p, m1p, m1n, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f}, {0.8f, 0.6f}, {0.2f, 0.6f}, gable_col);
    AppendTriUE5(mesh, m1n, m1p, p1, {1.0f, 0.0f, 0.0f}, {0.2f, 0.6f}, {0.8f, 0.6f}, {0.5f, 1.0f}, gable_col);
}

}  // namespace

MeshData ProceduralModels::BuildIndustryMesh(uint8_t cargo_slot) {
    MeshData m;
    if (cargo_slot == 1u || cargo_slot == 8u) {
        // Coal / Iron Ore Mine: winding house, open braced steel pithead headframe,
        // spoked sheave wheel, inclined backstays, grounded conveyor gallery & ore stockpile.
        const Vec3f pile_col = (cargo_slot == 1u) ? Vec3f{0.15f, 0.16f, 0.18f} : Vec3f{0.52f, 0.25f, 0.19f};
        const Vec3f wall_col{0.48f, 0.45f, 0.41f};
        const Vec3f plinth_col{0.34f, 0.34f, 0.33f};
        const Vec3f roof_col{0.28f, 0.31f, 0.35f};
        const Vec3f frame_col{0.22f, 0.24f, 0.27f};
        const Vec3f wheel_col{0.30f, 0.32f, 0.35f};
        const Vec3f glass_col{0.16f, 0.22f, 0.27f};

        // Winding / hoist house with concrete plinth, bay pilasters, clerestory windows and ridge vent
        AppendBox(m, {-220.0f, 0.0f, 12.0f}, {476.0f, 396.0f, 24.0f}, plinth_col);
        AppendBox(m, {-220.0f, 0.0f, 186.0f}, {460.0f, 380.0f, 324.0f}, wall_col);
        for (float px : {-420.0f, -286.0f, -154.0f, -20.0f}) {
            AppendBox(m, {px, -193.0f, 186.0f}, {22.0f, 12.0f, 324.0f}, plinth_col);
            AppendBox(m, {px,  193.0f, 186.0f}, {22.0f, 12.0f, 324.0f}, plinth_col);
        }
        for (float wx : {-353.0f, -220.0f, -87.0f}) {
            AppendBox(m, {wx, -192.0f, 236.0f}, {84.0f, 6.0f, 74.0f}, glass_col);
            AppendBox(m, {wx,  192.0f, 236.0f}, {84.0f, 6.0f, 74.0f}, glass_col);
        }
        AppendPitchedRoof(m, {-220.0f, 0.0f, 348.0f}, 484.0f, 404.0f, 92.0f, roof_col);
        AppendBox(m, {-220.0f, 0.0f, 444.0f}, {290.0f, 74.0f, 34.0f}, plinth_col);
        AppendPitchedRoof(m, {-220.0f, 0.0f, 461.0f}, 306.0f, 88.0f, 26.0f, roof_col);

        // Grounded shaft collar & lower cage enclosure (leaves upper headframe open lattice)
        AppendBox(m, {180.0f, -150.0f, 14.0f}, {196.0f, 196.0f, 28.0f}, plinth_col);
        AppendBox(m, {180.0f, -150.0f, 104.0f}, {156.0f, 156.0f, 152.0f}, {0.37f, 0.38f, 0.40f});
        AppendBox(m, {180.0f, -229.0f, 82.0f}, {72.0f, 6.0f, 118.0f}, {0.14f, 0.15f, 0.17f});

        // Open steel pithead headframe: grounded lower legs + upper corner columns
        // (upper leg at {116,-214,470} size {16,16,330} keeps anchor corner {108,-222,305})
        for (float x : {116.0f, 244.0f}) {
            for (float y : {-214.0f, -86.0f}) {
                AppendBox(m, {x, y, 152.5f}, {18.0f, 18.0f, 305.0f}, frame_col);
                AppendBox(m, {x, y, 470.0f}, {16.0f, 16.0f, 330.0f}, frame_col);
                AppendBox(m, {x, y, 660.0f}, {16.0f, 16.0f, 52.0f}, frame_col);
            }
        }
        // Horizontal steel girts and crown platform
        for (float z : {180.0f, 305.0f, 445.0f, 580.0f, 680.0f}) {
            AppendBox(m, {180.0f, -214.0f, z}, {144.0f, 14.0f, 14.0f}, frame_col);
            AppendBox(m, {180.0f,  -86.0f, z}, {144.0f, 14.0f, 14.0f}, frame_col);
            AppendBox(m, {116.0f, -150.0f, z}, {14.0f, 144.0f, 14.0f}, frame_col);
            AppendBox(m, {244.0f, -150.0f, z}, {14.0f, 144.0f, 14.0f}, frame_col);
        }
        // Diagonal X-bracing across the open bays on all four tower faces
        const std::array<std::pair<float, float>, 3> brace_bays = {{{180.0f, 305.0f}, {305.0f, 445.0f}, {445.0f, 580.0f}}};
        for (const auto& bay : brace_bays) {
            const float z0 = bay.first;
            const float z1 = bay.second;
            for (float y : {-214.0f, -86.0f}) {
                AppendIndustryStrut(m, {116.0f, y, z0}, {244.0f, y, z1}, 4.5f, frame_col);
                AppendIndustryStrut(m, {244.0f, y, z0}, {116.0f, y, z1}, 4.5f, frame_col);
            }
            for (float x : {116.0f, 244.0f}) {
                AppendIndustryStrut(m, {x, -214.0f, z0}, {x, -86.0f, z1}, 4.5f, frame_col);
                AppendIndustryStrut(m, {x, -86.0f, z0}, {x, -214.0f, z1}, 4.5f, frame_col);
            }
        }
        // Inclined A-frame steel backstays bracing the headframe into grounded concrete footings
        for (float y : {-206.0f, -94.0f}) {
            AppendBox(m, {16.0f, y, 12.0f}, {32.0f, 28.0f, 24.0f}, plinth_col);
            AppendIndustryStrut(m, {118.0f, y, 668.0f}, {16.0f, y, 12.0f}, 8.5f, frame_col);
            AppendIndustryStrut(m, {72.0f,  y, 360.0f}, {116.0f, y, 360.0f}, 5.5f, frame_col);
        }
        AppendIndustryStrut(m, {67.0f, -206.0f, 334.0f}, {67.0f, -94.0f, 334.0f}, 6.0f, frame_col);
        // Hoist ropes running from hoist house roof gable up to the sheave wheel
        AppendIndustryStrut(m, {10.0f, -134.0f, 278.0f}, {162.0f, -150.0f, 738.0f}, 3.0f, {0.16f, 0.17f, 0.19f});
        AppendIndustryStrut(m, {10.0f, -166.0f, 248.0f}, {162.0f, -150.0f, 642.0f}, 3.0f, {0.16f, 0.17f, 0.19f});

        // Open spoked winding wheel + axle (axle end hits anchor {90,-150,690})
        AppendIndustryWheelY(m, {180.0f, -150.0f, 690.0f}, 62.0f, 48.0f, 26.0f, 16, 6, wheel_col, frame_col);
        AppendCylinderX(m, {180.0f, -150.0f, 690.0f}, 12.0f, 180.0f, 10, {0.34f, 0.36f, 0.38f});

        // Inclined conveyor gallery from shaft house to grounded loading bunker
        const Vec3f conv_start{220.0f, -10.0f, 118.0f};
        const Vec3f conv_end{472.0f, -10.0f, 224.0f};
        AppendIndustryStrut(m, conv_start, conv_end, 16.0f, {0.20f, 0.21f, 0.23f});
        AppendIndustryStrut(m, conv_start + Vec3f{0.0f, -26.0f, 14.0f}, conv_end + Vec3f{0.0f, -26.0f, 14.0f}, 5.0f, frame_col);
        AppendIndustryStrut(m, conv_start + Vec3f{0.0f,  26.0f, 14.0f}, conv_end + Vec3f{0.0f,  26.0f, 14.0f}, 5.0f, frame_col);
        for (int bent = 0; bent < 3; ++bent) {
            const float t = 0.22f + static_cast<float>(bent) * 0.28f;
            const float bx = conv_start.x + (conv_end.x - conv_start.x) * t;
            const float bz = conv_start.z + (conv_end.z - conv_start.z) * t;
            AppendBox(m, {bx, -32.0f, bz * 0.5f}, {14.0f, 14.0f, bz}, frame_col);
            AppendBox(m, {bx,  12.0f, bz * 0.5f}, {14.0f, 14.0f, bz}, frame_col);
            AppendBox(m, {bx, -10.0f, bz - 10.0f}, {14.0f, 58.0f, 12.0f}, frame_col);
        }
        // Grounded ore/coal loading hopper at conveyor discharge
        AppendBox(m, {472.0f, -10.0f, 164.0f}, {92.0f, 88.0f, 92.0f}, {0.34f, 0.36f, 0.38f});
        for (float lx : {434.0f, 510.0f}) {
            for (float ly : {-46.0f, 26.0f}) {
                AppendBox(m, {lx, ly, 60.0f}, {14.0f, 14.0f, 120.0f}, frame_col);
            }
        }

        // Mounded coal / iron ore stockpile with concrete retaining curb
        const std::array<Vec2f, 6> pile_profile = {{
            {242.0f,   0.0f},
            {226.0f,  36.0f},
            {178.0f, 108.0f},
            {112.0f, 178.0f},
            { 46.0f, 224.0f},
            {  0.0f, 236.0f},
        }};
        AppendIndustryLatheZ(m, {220.0f, 220.0f, 0.0f}, pile_profile.data(), pile_profile.size(), 12, false, false, pile_col);
        AppendBox(m, {220.0f, 444.0f, 18.0f}, {260.0f, 20.0f, 36.0f}, plinth_col);
    } else if (cargo_slot == 7u) {
        // Sawmill: timber work shed with open saw-intake bay & ridge cupola,
        // drying canopy with grounded lumber packs, skidded log yard & sawdust burner/cyclone.
        const Vec3f timber_wall{0.58f, 0.37f, 0.21f};
        const Vec3f post_col{0.36f, 0.23f, 0.14f};
        const Vec3f roof_col{0.38f, 0.27f, 0.20f};
        const Vec3f plinth_col{0.42f, 0.41f, 0.39f};
        const Vec3f plank_col{0.72f, 0.54f, 0.33f};
        const Vec3f metal_col{0.36f, 0.34f, 0.31f};

        // Main mill shed on concrete foundation with structural timber posts & intake portal
        AppendBox(m, {-120.0f, 0.0f, 9.0f}, {574.0f, 344.0f, 18.0f}, plinth_col);
        AppendBox(m, {-120.0f, 0.0f, 138.0f}, {560.0f, 330.0f, 240.0f}, timber_wall);
        for (float px : {-392.0f, -210.0f, -28.0f, 152.0f}) {
            AppendBox(m, {px, -168.0f, 138.0f}, {18.0f, 12.0f, 240.0f}, post_col);
            AppendBox(m, {px,  168.0f, 138.0f}, {18.0f, 12.0f, 240.0f}, post_col);
        }
        // Dark log-intake portal opening on +X gable + side clerestory windows
        AppendBox(m, {162.0f, 52.0f, 92.0f}, {8.0f, 136.0f, 148.0f}, {0.14f, 0.11f, 0.09f});
        AppendBox(m, {164.0f, 52.0f, 172.0f}, {16.0f, 156.0f, 16.0f}, post_col);
        for (float wx : {-300.0f, -120.0f, 60.0f}) {
            AppendBox(m, {wx, -167.0f, 194.0f}, {92.0f, 6.0f, 44.0f}, {0.20f, 0.25f, 0.28f});
        }
        AppendPitchedRoof(m, {-120.0f, 0.0f, 258.0f}, 590.0f, 376.0f, 112.0f, roof_col);
        AppendBox(m, {-120.0f, 0.0f, 368.0f}, {220.0f, 66.0f, 32.0f}, timber_wall);
        AppendPitchedRoof(m, {-120.0f, 0.0f, 384.0f}, 236.0f, 80.0f, 24.0f, roof_col);

        // Open lean-to lumber drying canopy along +Y with grounded timber packs
        for (float px : {-332.0f, -206.0f, -80.0f, 46.0f}) {
            AppendBox(m, {px, 242.0f, 74.0f}, {14.0f, 14.0f, 148.0f}, post_col);
        }
        AppendBox(m, {-143.0f, 206.0f, 152.0f}, {410.0f, 94.0f, 12.0f}, roof_col);
        for (int bay = 0; bay < 3; ++bay) {
            const float bx = -270.0f + static_cast<float>(bay) * 126.0f;
            // Grounded sleeper skids
            AppendBox(m, {bx - 26.0f, 204.0f, 6.0f}, {12.0f, 78.0f, 12.0f}, post_col);
            AppendBox(m, {bx + 26.0f, 204.0f, 6.0f}, {12.0f, 78.0f, 12.0f}, post_col);
            // Tiered cut-lumber packs separated by drying stickers
            AppendBox(m, {bx, 204.0f, 36.0f}, {86.0f, 72.0f, 48.0f}, plank_col);
            AppendBox(m, {bx, 204.0f, 64.0f}, {86.0f, 68.0f, 8.0f}, post_col);
            AppendBox(m, {bx, 204.0f, 90.0f}, {82.0f, 70.0f, 44.0f}, {0.66f, 0.47f, 0.28f});
        }

        // Grounded log-feed carriage deck + raw trunk entering the saw bay
        for (float lx : {180.0f, 290.0f, 400.0f}) {
            AppendBox(m, {lx, 120.0f, 20.0f}, {16.0f, 96.0f, 40.0f}, post_col);
        }
        AppendBox(m, {285.0f, 120.0f, 44.0f}, {260.0f, 88.0f, 10.0f}, metal_col);
        AppendCylinderX(m, {290.0f, 120.0f, 86.0f}, 40.0f, 290.0f, 12, {0.54f, 0.35f, 0.19f});

        // Skidded log yard stack on -Y side (row=0, tier=0 hits anchor {175,-206,26})
        for (float sx : {198.0f, 302.0f}) {
            AppendBox(m, {sx, -162.0f, 5.0f}, {14.0f, 134.0f, 10.0f}, post_col);
        }
        for (float sy : {-228.0f, -96.0f}) {
            AppendBox(m, {205.0f, sy, 52.0f}, {12.0f, 12.0f, 104.0f}, metal_col);
            AppendBox(m, {295.0f, sy, 52.0f}, {12.0f, 12.0f, 104.0f}, metal_col);
        }
        for (int row = 0; row < 3; ++row) {
            const float y = -206.0f + static_cast<float>(row) * 44.0f;
            for (int tier = 0; tier < 3; ++tier) {
                const float z = 26.0f + static_cast<float>(tier) * 34.0f;
                const float x = 250.0f + static_cast<float>((row + tier) % 2) * 12.0f;
                AppendCylinderX(m, {x, y, z}, 17.0f, 150.0f, 10,
                    ((row + tier) & 1) == 0 ? Vec3f{0.53f, 0.34f, 0.19f} : Vec3f{0.64f, 0.43f, 0.25f});
            }
        }

        // Tapered sawdust burner / cyclone tower + overhead extraction duct from mill roof
        const std::array<Vec2f, 5> burner_profile = {{
            {34.0f,   0.0f},
            {28.0f, 120.0f},
            {22.0f, 310.0f},
            {26.0f, 326.0f},
            {18.0f, 355.0f},
        }};
        AppendIndustryLatheZ(m, {146.0f, -172.0f, 0.0f}, burner_profile.data(), burner_profile.size(), 10, false, true, metal_col);
        AppendIndustryStrut(m, {55.0f, -110.0f, 286.0f}, {146.0f, -172.0f, 245.0f}, 11.0f, {0.52f, 0.53f, 0.54f});
    } else if (cargo_slot == 6u) {
        // Farm: classic red gambrel-roof barn with cupola & X-braced doors,
        // hooped domed grain silo with unloading chute/auger, and open-front implement shed.
        const Vec3f barn_red{0.74f, 0.21f, 0.17f};
        const Vec3f trim_col{0.91f, 0.90f, 0.86f};
        const Vec3f stone_col{0.48f, 0.47f, 0.44f};
        const Vec3f roof_col{0.36f, 0.33f, 0.31f};
        const Vec3f silo_col{0.84f, 0.84f, 0.80f};
        const Vec3f hoop_col{0.64f, 0.66f, 0.64f};
        const Vec3f dome_col{0.72f, 0.74f, 0.76f};
        const Vec3f shed_col{0.62f, 0.42f, 0.24f};

        // Main red barn on stone foundation with gambrel roof and ventilator cupola
        AppendBox(m, {-160.0f, 0.0f, 14.0f}, {492.0f, 372.0f, 28.0f}, stone_col);
        AppendBox(m, {-160.0f, 0.0f, 154.0f}, {480.0f, 356.0f, 252.0f}, barn_red);
        for (float cx : {-396.0f, 76.0f}) {
            for (float cy : {-176.0f, 176.0f}) {
                AppendBox(m, {cx, cy, 154.0f}, {14.0f, 14.0f, 252.0f}, trim_col);
            }
        }
        // Double sliding barn door + white X-trim on -Y yard side
        AppendBox(m, {-160.0f, -181.0f, 94.0f}, {132.0f, 8.0f, 156.0f}, {0.58f, 0.15f, 0.12f});
        AppendBox(m, {-160.0f, -184.0f, 172.0f}, {148.0f, 8.0f, 12.0f}, trim_col);
        AppendBox(m, {-160.0f, -184.0f, 94.0f}, {8.0f, 8.0f, 156.0f}, trim_col);
        AppendIndustryStrut(m, {-222.0f, -184.0f, 22.0f}, {-164.0f, -184.0f, 166.0f}, 3.5f, trim_col);
        AppendIndustryStrut(m, {-156.0f, -184.0f, 22.0f}, { -98.0f, -184.0f, 166.0f}, 3.5f, trim_col);
        // Hayloft door & projecting hay-track hood on +X gable
        AppendBox(m, {83.0f, 0.0f, 314.0f}, {8.0f, 76.0f, 74.0f}, trim_col);
        AppendBox(m, {85.0f, 0.0f, 314.0f}, {6.0f, 60.0f, 58.0f}, {0.32f, 0.12f, 0.10f});
        AppendBox(m, {98.0f, 0.0f, 398.0f}, {36.0f, 44.0f, 14.0f}, roof_col);

        AppendIndustryGambrelRoof(m, {-160.0f, 0.0f, 280.0f}, 504.0f, 384.0f, 94.0f, 52.0f, 0.56f, roof_col, barn_red);
        // Ridge ventilator cupola
        AppendBox(m, {-160.0f, 0.0f, 438.0f}, {74.0f, 68.0f, 42.0f}, trim_col);
        AppendPitchedRoof(m, {-160.0f, 0.0f, 459.0f}, 88.0f, 82.0f, 32.0f, roof_col);

        // Hooped cylindrical grain silo with domed roof, unloading chute & inclined auger
        AppendCylinderZ(m, {250.0f, 120.0f, 0.0f}, 120.0f, 118.0f, 22.0f, 12, stone_col);
        AppendCylinderZ(m, {250.0f, 120.0f, 22.0f}, 114.0f, 114.0f, 446.0f, 14, silo_col);
        // Tension hoops (z=110, h=10 preserves anchor {250,120,120})
        for (float z : {110.0f, 240.0f, 370.0f}) {
            AppendCylinderZ(m, {250.0f, 120.0f, z}, 118.0f, 118.0f, 10.0f, 12, hoop_col);
        }
        const std::array<Vec2f, 6> dome_profile = {{
            {119.0f,   0.0f},
            {114.0f,  18.0f},
            { 96.0f,  46.0f},
            { 64.0f,  68.0f},
            { 26.0f,  80.0f},
            {  0.0f,  84.0f},
        }};
        AppendIndustryLatheZ(m, {250.0f, 120.0f, 466.0f}, dome_profile.data(), dome_profile.size(), 14, false, false, dome_col);
        // Vertical unloading chute & barn-to-silo feed connector + inclined fill auger
        AppendBox(m, {132.0f, 120.0f, 228.0f}, {36.0f, 42.0f, 456.0f}, hoop_col);
        AppendBox(m, {104.0f, 120.0f, 112.0f}, {64.0f, 52.0f, 224.0f}, barn_red);
        AppendIndustryStrut(m, {108.0f, 120.0f, 36.0f}, {250.0f, 120.0f, 544.0f}, 9.5f, dome_col);

        // Open-front implement / machinery shed on grounded pad
        AppendBox(m, {210.0f, -190.0f, 6.0f}, {236.0f, 148.0f, 12.0f}, stone_col);
        AppendBox(m, {210.0f, -248.0f, 98.0f}, {222.0f, 14.0f, 172.0f}, shed_col);
        AppendBox(m, {104.0f, -190.0f, 98.0f}, {14.0f, 130.0f, 172.0f}, shed_col);
        AppendBox(m, {316.0f, -190.0f, 98.0f}, {14.0f, 130.0f, 172.0f}, shed_col);
        // Dark shaded interior backing & front support posts
        AppendBox(m, {210.0f, -234.0f, 94.0f}, {202.0f, 16.0f, 160.0f}, {0.16f, 0.13f, 0.11f});
        for (float px : {106.0f, 210.0f, 314.0f}) {
            AppendBox(m, {px, -130.0f, 98.0f}, {14.0f, 14.0f, 172.0f}, {0.42f, 0.28f, 0.17f});
        }
        AppendPitchedRoof(m, {210.0f, -190.0f, 184.0f}, 244.0f, 156.0f, 62.0f, {0.32f, 0.26f, 0.20f});
    } else if (cargo_slot == 9u) {
        // Steel Mill: blast furnace with bosh/bustle/skip-hoist/downcomer,
        // domed Cowper hot-blast stoves, smelter stacks, and heavy monitor-roofed rolling hall.
        const Vec3f hall_col{0.40f, 0.35f, 0.33f};
        const Vec3f roof_col{0.25f, 0.27f, 0.31f};
        const Vec3f steel_col{0.31f, 0.33f, 0.37f};
        const Vec3f dark_steel{0.21f, 0.22f, 0.25f};
        const Vec3f stove_col{0.50f, 0.47f, 0.43f};
        const Vec3f brick_col{0.62f, 0.29f, 0.21f};
        const Vec3f glow_col{0.78f, 0.34f, 0.14f};

        // Rolling mill hall shifted slightly +Y so Cowper stoves stand cleanly outside -Y wall
        AppendBox(m, {-150.0f, 44.0f, 10.0f}, {536.0f, 356.0f, 20.0f}, dark_steel);
        AppendBox(m, {-150.0f, 44.0f, 176.0f}, {520.0f, 340.0f, 312.0f}, hall_col);
        for (float px : {-392.0f, -271.0f, -150.0f, -29.0f, 92.0f}) {
            AppendBox(m, {px, -130.0f, 176.0f}, {20.0f, 14.0f, 312.0f}, dark_steel);
            AppendBox(m, {px,  218.0f, 176.0f}, {20.0f, 14.0f, 312.0f}, dark_steel);
        }
        AppendBox(m, {-150.0f, 217.0f, 258.0f}, {468.0f, 6.0f, 46.0f}, {0.18f, 0.20f, 0.22f});
        AppendPitchedRoof(m, {-150.0f, 44.0f, 332.0f}, 544.0f, 364.0f, 88.0f, roof_col);
        // Longitudinal hot-mill roof monitor vent
        AppendBox(m, {-150.0f, 44.0f, 424.0f}, {440.0f, 92.0f, 42.0f}, steel_col);
        AppendPitchedRoof(m, {-150.0f, 44.0f, 445.0f}, 456.0f, 106.0f, 28.0f, roof_col);

        // Sculpted blast furnace stack (hearth -> bosh -> shaft -> throat -> bleeder crown)
        const std::array<Vec2f, 9> furnace_profile = {{
            {112.0f,   0.0f},
            {108.0f,  92.0f},
            {118.0f, 128.0f},
            {100.0f, 220.0f},
            { 78.0f, 415.0f},
            { 64.0f, 465.0f},
            { 74.0f, 480.0f},
            { 44.0f, 515.0f},
            { 28.0f, 548.0f},
        }};
        AppendIndustryLatheZ(m, {220.0f, -120.0f, 0.0f}, furnace_profile.data(), furnace_profile.size(), 14, false, true, steel_col);
        // Bustle pipe ring, external furnace support frame, and cast-house base shed
        AppendCylinderZ(m, {220.0f, -120.0f, 114.0f}, 126.0f, 126.0f, 22.0f, 14, dark_steel);
        for (float fx : {128.0f, 312.0f}) {
            for (float fy : {-212.0f, -28.0f}) {
                AppendBox(m, {fx, fy, 240.0f}, {16.0f, 16.0f, 480.0f}, dark_steel);
            }
        }
        AppendBox(m, {220.0f, -120.0f, 480.0f}, {204.0f, 204.0f, 16.0f}, dark_steel);
        AppendBox(m, {158.0f, -118.0f, 54.0f}, {154.0f, 124.0f, 108.0f}, {0.35f, 0.32f, 0.31f});
        // Inclined skip-hoist bridge feeding ore/coke to furnace top + overhead downcomer gas pipe
        AppendIndustryStrut(m, {76.0f, -120.0f, 120.0f}, {190.0f, -120.0f, 496.0f}, 15.0f, dark_steel);
        AppendIndustryStrut(m, {210.0f, -120.0f, 515.0f}, {240.0f, 100.0f, 340.0f}, 14.0f, steel_col);

        // Twin Cowper hot-blast stoves with domed tops & hot-blast main
        // (stove 0 cylinder height 365 preserves anchor {-220,-176,365})
        const std::array<Vec2f, 5> stove_dome = {{
            {70.0f,  0.0f},
            {66.0f, 18.0f},
            {50.0f, 40.0f},
            {24.0f, 54.0f},
            { 0.0f, 58.0f},
        }};
        for (int stove = 0; stove < 2; ++stove) {
            const float x = -220.0f + static_cast<float>(stove) * 116.0f;
            AppendCylinderZ(m, {x, -176.0f, 0.0f}, 62.0f, 68.0f, 365.0f, 12, stove_col);
            AppendIndustryLatheZ(m, {x, -176.0f, 365.0f}, stove_dome.data(), stove_dome.size(), 12, false, false, steel_col);
            AppendBox(m, {x, -176.0f, 235.0f}, {142.0f, 142.0f, 14.0f}, dark_steel);
        }
        // Overhead hot-blast main linking stoves to the blast furnace
        AppendIndustryStrut(m, {-220.0f, -176.0f, 322.0f}, {118.0f, -176.0f, 322.0f}, 16.0f, steel_col);
        AppendIndustryStrut(m, {118.0f, -176.0f, 322.0f}, {170.0f, -120.0f, 132.0f}, 14.0f, steel_col);

        // Smelter chimneys + grounded ingot/slag pouring bay
        AppendCylinderZ(m, {240.0f, 140.0f, 0.0f}, 68.0f, 50.0f, 470.0f, 12, brick_col);
        AppendCylinderZ(m, {104.0f, 160.0f, 0.0f}, 56.0f, 42.0f, 435.0f, 10, brick_col);
        AppendBox(m, {212.0f, 224.0f, 52.0f}, {244.0f, 76.0f, 104.0f}, {0.42f, 0.30f, 0.24f});
        AppendBox(m, {212.0f, 264.0f, 46.0f}, {176.0f, 6.0f, 52.0f}, glow_col);
    } else if (cargo_slot == 2u) {
        // Power Station: twin waisted hyperboloid cooling towers with base intake struts,
        // pilastered turbine hall, boiler house + flue stack, and grounded HV substation.
        const Vec3f hall_col{0.56f, 0.54f, 0.50f};
        const Vec3f trim_col{0.38f, 0.40f, 0.42f};
        const Vec3f glass_col{0.18f, 0.28f, 0.35f};
        const Vec3f tower_col{0.73f, 0.73f, 0.70f};
        const Vec3f throat_col{0.20f, 0.21f, 0.22f};
        const Vec3f insulator_col{0.78f, 0.79f, 0.70f};
        const Vec3f sub_col{0.39f, 0.43f, 0.44f};

        // Turbine hall with concrete plinth, bay pilasters, tall turbine windows & roof clerestory
        AppendBox(m, {-180.0f, -12.0f, 10.0f}, {436.0f, 356.0f, 20.0f}, trim_col);
        AppendBox(m, {-180.0f, -12.0f, 148.0f}, {420.0f, 340.0f, 256.0f}, hall_col);
        for (float px : {-376.0f, -278.0f, -180.0f, -82.0f, 16.0f}) {
            AppendBox(m, {px, -185.0f, 148.0f}, {18.0f, 12.0f, 256.0f}, trim_col);
            AppendBox(m, {px,  161.0f, 148.0f}, {18.0f, 12.0f, 256.0f}, trim_col);
        }
        for (float wx : {-327.0f, -229.0f, -131.0f, -33.0f}) {
            AppendBox(m, {wx, -184.0f, 162.0f}, {62.0f, 6.0f, 146.0f}, glass_col);
        }
        // Parapet coping + longitudinal roof clerestory
        AppendBox(m, {-180.0f, -12.0f, 281.0f}, {430.0f, 350.0f, 12.0f}, trim_col);
        AppendBox(m, {-180.0f, -12.0f, 308.0f}, {310.0f, 124.0f, 44.0f}, hall_col);
        AppendBox(m, {-180.0f, -12.0f, 333.0f}, {322.0f, 134.0f, 10.0f}, trim_col);

        // Boiler annex & tapered flue chimney rising behind the turbine hall
        AppendBox(m, {-310.0f, -110.0f, 308.0f}, {140.0f, 124.0f, 68.0f}, {0.48f, 0.46f, 0.44f});
        AppendCylinderZ(m, {-330.0f, -125.0f, 336.0f}, 34.0f, 22.0f, 144.0f, 10, {0.46f, 0.44f, 0.42f});

        // Twin waisted hyperboloid cooling towers (wide base -> pinched waist -> flared rim + dark throat)
        const std::array<Vec2f, 10> cooling_profile = {{
            {140.0f,   0.0f},
            {136.0f,  26.0f},
            {124.0f,  68.0f},
            {102.0f, 148.0f},
            { 82.0f, 232.0f},
            { 73.0f, 308.0f},
            { 78.0f, 368.0f},
            { 90.0f, 424.0f},
            { 96.0f, 446.0f},
            { 88.0f, 452.0f},
        }};
        const std::array<Vec2f, 3> throat_profile = {{
            { 88.0f, 452.0f},
            { 72.0f, 378.0f},
            {  0.0f, 372.0f},
        }};
        constexpr int kCoolingTowerSegments = 16;
        for (float ty : {-150.0f, 150.0f}) {
            AppendIndustryLatheZ(m, {200.0f, ty, 0.0f}, cooling_profile.data(), cooling_profile.size(), kCoolingTowerSegments, false, false, tower_col);
            AppendIndustryLatheZ(m, {200.0f, ty, 0.0f}, throat_profile.data(), throat_profile.size(), kCoolingTowerSegments, false, false, throat_col);
            // Base air-intake diagonal concrete struts anchored into the basin ring
            for (int k = 0; k < 8; ++k) {
                const float a0 = static_cast<float>(k) * (2.0f * kPi / 8.0f);
                const float a1 = a0 + (kPi / 8.0f);
                const Vec3f p_bot{200.0f + std::cos(a0) * 136.0f, ty + std::sin(a0) * 136.0f, 10.0f};
                const Vec3f p_top{200.0f + std::cos(a1) * 124.0f, ty + std::sin(a1) * 124.0f, 68.0f};
                AppendIndustryStrut(m, p_bot, p_top, 5.5f, trim_col);
            }
            // Cooling-water manifold pipe linking turbine hall to each tower
            AppendIndustryStrut(m, {28.0f, ty * 0.52f, 64.0f}, {92.0f, ty, 64.0f}, 14.0f, trim_col);
        }

        // Grounded HV substation pad, transformer banks with bushings (hits anchor {-290,190,208}),
        // and grounded steel transmission gantry portals
        AppendBox(m, {-190.0f, 200.0f, 48.0f}, {312.0f, 188.0f, 96.0f}, sub_col);
        for (int bank = 0; bank < 3; ++bank) {
            const float x = -290.0f + static_cast<float>(bank) * 96.0f;
            AppendBox(m, {x, 224.0f, 122.0f}, {56.0f, 76.0f, 52.0f}, {0.50f, 0.52f, 0.50f});
            for (float y : {190.0f, 258.0f}) {
                AppendCylinderZ(m, {x, y, 144.0f}, 12.0f, 9.0f, 64.0f, 8, insulator_col);
            }
            // Busbar conductor up to the gantry crossarm
            AppendIndustryStrut(m, {x, 258.0f, 204.0f}, {x, 300.0f, 344.0f}, 3.0f, {0.26f, 0.28f, 0.30f});
        }
        // Grounded steel gantry masts (Z=0..368) and continuous top crossbeam
        for (float x : {-300.0f, -210.0f, -120.0f}) {
            AppendBox(m, {x, 300.0f, 184.0f}, {12.0f, 12.0f, 368.0f}, sub_col);
        }
        AppendBox(m, {-210.0f, 300.0f, 356.0f}, {224.0f, 14.0f, 14.0f}, sub_col);
    } else {
        // Factory / Default: multi-bay production hall, loading dock & canopy,
        // grounded clerestory/sawtooth rooflights, twin brick smokestacks, and exterior service pipework.
        const Vec3f wall_col{0.56f, 0.51f, 0.46f};
        const Vec3f plinth_col{0.38f, 0.38f, 0.37f};
        const Vec3f roof_col{0.34f, 0.37f, 0.41f};
        const Vec3f glass_col{0.20f, 0.34f, 0.40f};
        const Vec3f stack_col{0.44f, 0.31f, 0.26f};
        const Vec3f pipe_col{0.42f, 0.44f, 0.45f};
        const Vec3f dark_bay{0.16f, 0.17f, 0.19f};

        // Main production hall on concrete foundation with structural pilasters & window bands
        AppendBox(m, {0.0f, 0.0f, 11.0f}, {756.0f, 520.0f, 22.0f}, plinth_col);
        AppendBox(m, {0.0f, 0.0f, 191.0f}, {740.0f, 500.0f, 338.0f}, wall_col);
        for (float px : {-358.0f, -215.0f, -72.0f, 72.0f, 215.0f, 358.0f}) {
            AppendBox(m, {px, -253.0f, 191.0f}, {20.0f, 12.0f, 338.0f}, plinth_col);
            AppendBox(m, {px,  253.0f, 191.0f}, {20.0f, 12.0f, 338.0f}, plinth_col);
        }
        for (float wx : {-286.0f, -143.0f, 0.0f, 143.0f, 286.0f}) {
            AppendBox(m, {wx, -252.0f, 276.0f}, {100.0f, 6.0f, 64.0f}, glass_col);
            AppendBox(m, {wx,  252.0f, 276.0f}, {100.0f, 6.0f, 64.0f}, glass_col);
        }

        // Loading dock apron, roll-up bay doors & cantilevered canopy on -Y face
        AppendBox(m, {0.0f, -268.0f, 22.0f}, {560.0f, 44.0f, 44.0f}, plinth_col);
        for (float dx : {-180.0f, 0.0f, 180.0f}) {
            AppendBox(m, {dx, -252.0f, 112.0f}, {92.0f, 8.0f, 136.0f}, dark_bay);
            AppendBox(m, {dx, -254.0f, 184.0f}, {104.0f, 12.0f, 12.0f}, plinth_col);
        }
        AppendBox(m, {0.0f, -272.0f, 200.0f}, {568.0f, 52.0f, 12.0f}, roof_col);
        for (float rx : {-260.0f, 0.0f, 260.0f}) {
            AppendIndustryStrut(m, {rx, -250.0f, 246.0f}, {rx, -294.0f, 204.0f}, 3.5f, plinth_col);
        }

        // Pitched main roof + 4 grounded clerestory/sawtooth rooflight monitors
        // (cap panel at {-240,0,548} size {76,302,18} preserves anchor {-278,-151,557} and rests on monitor curb)
        AppendPitchedRoof(m, {0.0f, 0.0f, 360.0f}, 764.0f, 528.0f, 96.0f, roof_col);
        for (float x : {-240.0f, -80.0f, 80.0f, 240.0f}) {
            // Grounded monitor superstructure rising from the roof deck up to the skylight glazing
            AppendBox(m, {x, 0.0f, 466.0f}, {72.0f, 296.0f, 146.0f}, {0.42f, 0.44f, 0.47f});
            AppendBox(m, {x + 37.0f, 0.0f, 496.0f}, {6.0f, 276.0f, 74.0f}, glass_col);
            AppendBox(m, {x, 0.0f, 548.0f}, {76.0f, 302.0f, 18.0f}, glass_col);
        }

        // Twin brick smokestacks with pedestals and upper flue collars
        for (float sx : {-220.0f, 220.0f}) {
            AppendBox(m, {sx, -200.0f, 386.0f}, {108.0f, 108.0f, 64.0f}, plinth_col);
            AppendCylinderZ(m, {sx, -200.0f, 412.0f}, 46.0f, 32.0f, 308.0f, 12, stack_col);
            AppendCylinderZ(m, {sx, -200.0f, 696.0f}, 37.0f, 36.0f, 18.0f, 12, dark_bay);
        }

        // Grounded exterior service pipework rack + scrubber stack & condenser tank on +Y side
        for (float px : {-240.0f, -120.0f, 120.0f, 240.0f}) {
            AppendBox(m, {px, 276.0f, 152.0f}, {14.0f, 14.0f, 304.0f}, plinth_col);
        }
        AppendBox(m, {0.0f, 276.0f, 292.0f}, {520.0f, 18.0f, 28.0f}, {0.34f, 0.35f, 0.36f});
        AppendCylinderX(m, {0.0f, 276.0f, 318.0f}, 11.0f, 520.0f, 10, pipe_col);
        AppendCylinderZ(m, {0.0f, 296.0f, 0.0f}, 42.0f, 32.0f, 520.0f, 12, pipe_col);
        AppendCylinderZ(m, {0.0f, 296.0f, 0.0f}, 50.0f, 46.0f, 26.0f, 12, plinth_col);
        AppendIndustryStrut(m, {0.0f, 246.0f, 318.0f}, {0.0f, 296.0f, 318.0f}, 11.0f, pipe_col);
        AppendCylinderZ(m, {170.0f, 296.0f, 0.0f}, 34.0f, 34.0f, 168.0f, 10, {0.48f, 0.50f, 0.52f});
        AppendIndustryStrut(m, {170.0f, 296.0f, 168.0f}, {170.0f, 276.0f, 318.0f}, 9.0f, pipe_col);
    }
    return m;
}

MeshData ProceduralModels::BuildTreeMesh(uint32_t variant) {
    MeshData m;
    // Temperate upright deciduous species (distinct from the wide spreading oak
    // in BuildBroadleafTreeMesh): root-flared curved bark trunk, ascending
    // structural limbs, and organically sculpted multi-tiered foliage clusters.
    const uint32_t species = variant % 3u;

    Vec3f bark_ridge{0.42f, 0.31f, 0.21f};
    Vec3f bark_furrow{0.25f, 0.18f, 0.12f};
    Vec3f leaf_base{0.15f, 0.42f, 0.14f};
    Vec3f leaf_mid{0.19f, 0.47f, 0.15f};
    Vec3f leaf_sun{0.24f, 0.52f, 0.17f};
    float h_scale = 1.0f;
    float r_scale = 1.0f;
    float lean_x = 1.0f;
    float phase_off = 0.0f;

    if (species == 1u) {
        // Silver birch: pale silvery bark with dark fissures, taller airy crown.
        bark_ridge = {0.74f, 0.72f, 0.68f};
        bark_furrow = {0.26f, 0.24f, 0.22f};
        leaf_base = {0.20f, 0.46f, 0.15f};
        leaf_mid = {0.26f, 0.53f, 0.17f};
        leaf_sun = {0.33f, 0.58f, 0.19f};
        h_scale = 1.06f;
        r_scale = 0.88f;
        lean_x = -1.2f;
        phase_off = 1.7f;
    } else if (species == 2u) {
        // Field maple/alder: warm reddish-brown bark, fuller mid-canopy.
        bark_ridge = {0.44f, 0.28f, 0.18f};
        bark_furrow = {0.27f, 0.16f, 0.10f};
        leaf_base = {0.18f, 0.40f, 0.12f};
        leaf_mid = {0.24f, 0.46f, 0.13f};
        leaf_sun = {0.31f, 0.51f, 0.15f};
        h_scale = 0.94f;
        r_scale = 1.06f;
        lean_x = 0.6f;
        phase_off = 3.1f;
    }

    const std::vector<WoodRing> trunk_rings = {
        {{ 0.0f,         0.0f,   0.0f},            38.0f * r_scale, 0.20f, 5, 0.55f + phase_off, 0.74f},
        {{ 2.5f * lean_x, 1.5f,  42.0f * h_scale}, 27.0f * r_scale, 0.09f, 5, 0.55f + phase_off, 0.90f},
        {{ 5.5f * lean_x, 2.5f, 112.0f * h_scale}, 22.0f * r_scale, 0.03f, 5, 0.55f + phase_off, 1.00f},
        {{ 3.0f * lean_x, -1.5f, 184.0f * h_scale}, 18.0f * r_scale, 0.01f, 5, 0.55f + phase_off, 0.92f},
        {{-1.5f * lean_x, -2.5f, 248.0f * h_scale}, 13.5f * r_scale, 0.00f, 5, 0.55f + phase_off, 0.78f},
        {{-2.0f * lean_x,  0.5f, 298.0f * h_scale},  8.5f * r_scale, 0.00f, 5, 0.55f + phase_off, 0.68f},
    };
    AppendWoodTube(m, trunk_rings, 10, bark_ridge, bark_furrow, true, true);

    const std::array<std::vector<WoodRing>, 4> limbs = {{
        {
            {{  2.0f * lean_x,  -1.0f, 178.0f * h_scale}, 12.5f * r_scale, 0.0f, 4, 0.2f, 0.84f},
            {{-36.0f * r_scale, 28.0f * r_scale, 234.0f * h_scale}, 8.5f * r_scale, 0.0f, 4, 0.2f, 0.74f},
            {{-66.0f * r_scale, 46.0f * r_scale, 288.0f * h_scale}, 5.0f * r_scale, 0.0f, 4, 0.2f, 0.64f},
        },
        {
            {{  2.5f * lean_x,  -1.5f, 188.0f * h_scale}, 12.0f * r_scale, 0.0f, 4, 1.1f, 0.84f},
            {{ 42.0f * r_scale, -26.0f * r_scale, 246.0f * h_scale}, 8.0f * r_scale, 0.0f, 4, 1.1f, 0.74f},
            {{ 70.0f * r_scale, -44.0f * r_scale, 298.0f * h_scale}, 4.8f * r_scale, 0.0f, 4, 1.1f, 0.64f},
        },
        {
            {{ -0.5f * lean_x,  -2.0f, 206.0f * h_scale}, 10.5f * r_scale, 0.0f, 4, 2.0f, 0.80f},
            {{-18.0f * r_scale, -44.0f * r_scale, 266.0f * h_scale}, 6.8f * r_scale, 0.0f, 4, 2.0f, 0.70f},
            {{-28.0f * r_scale, -68.0f * r_scale, 322.0f * h_scale}, 4.2f * r_scale, 0.0f, 4, 2.0f, 0.62f},
        },
        {
            {{ -1.0f * lean_x,   1.0f, 214.0f * h_scale}, 10.0f * r_scale, 0.0f, 4, 2.9f, 0.80f},
            {{ 28.0f * r_scale,  38.0f * r_scale, 276.0f * h_scale}, 6.5f * r_scale, 0.0f, 4, 2.9f, 0.70f},
            {{ 46.0f * r_scale,  62.0f * r_scale, 332.0f * h_scale}, 4.0f * r_scale, 0.0f, 4, 2.9f, 0.62f},
        },
    }};
    for (const auto& limb : limbs) {
        AppendWoodTube(m, limb, 6, bark_ridge, bark_furrow, true);
    }

    const Vec3f crown_center{0.0f, 0.0f, 336.0f * h_scale};
    const Vec3f crown_radii{136.0f * r_scale, 130.0f * r_scale, 162.0f * h_scale};
    const std::array<FoliageClusterSpec, 9> clusters = {{
        {{  0.0f,            0.0f,            288.0f * h_scale}, { 88.0f * r_scale, 84.0f * r_scale, 84.0f * h_scale}, 10, 6, 0.13f, 0.22f, 0.40f + phase_off, leaf_base},
        {{-64.0f * r_scale,  38.0f * r_scale, 286.0f * h_scale}, { 68.0f * r_scale, 64.0f * r_scale, 66.0f * h_scale}, 10, 6, 0.15f, 0.24f, 1.35f + phase_off, leaf_mid},
        {{ 66.0f * r_scale, -38.0f * r_scale, 294.0f * h_scale}, { 68.0f * r_scale, 62.0f * r_scale, 64.0f * h_scale}, 10, 6, 0.15f, 0.24f, 2.50f + phase_off, leaf_base},
        {{-24.0f * r_scale, -68.0f * r_scale, 318.0f * h_scale}, { 64.0f * r_scale, 60.0f * r_scale, 66.0f * h_scale}, 10, 6, 0.14f, 0.20f, 3.65f + phase_off, leaf_mid},
        {{ 48.0f * r_scale,  56.0f * r_scale, 330.0f * h_scale}, { 64.0f * r_scale, 60.0f * r_scale, 68.0f * h_scale}, 10, 6, 0.14f, 0.20f, 4.80f + phase_off, leaf_mid},
        {{-54.0f * r_scale, -14.0f * r_scale, 358.0f * h_scale}, { 62.0f * r_scale, 58.0f * r_scale, 64.0f * h_scale}, 10, 5, 0.14f, 0.16f, 5.55f + phase_off, leaf_mid},
        {{ 44.0f * r_scale,  12.0f * r_scale, 372.0f * h_scale}, { 60.0f * r_scale, 56.0f * r_scale, 62.0f * h_scale}, 10, 5, 0.14f, 0.14f, 0.95f + phase_off, leaf_sun},
        {{-12.0f * r_scale,  22.0f * r_scale, 412.0f * h_scale}, { 58.0f * r_scale, 54.0f * r_scale, 58.0f * h_scale}, 10, 5, 0.14f, 0.10f, 2.25f + phase_off, leaf_sun},
        {{ 10.0f * r_scale, -10.0f * r_scale, 434.0f * h_scale}, { 44.0f * r_scale, 42.0f * r_scale, 46.0f * h_scale},  8, 5, 0.13f, 0.08f, 3.90f + phase_off, leaf_sun},
    }};
    for (const FoliageClusterSpec& cluster : clusters) {
        AppendFoliageCluster(m, cluster, crown_center, crown_radii);
    }
    return m;
}

namespace {

/// Closed 6-face tapered rectangular prism along Z with planar trapezoidal faces.
/// Every face is oriented strictly outward via AppendOrientedHullQuad.
void AppendTaperedPrismZ(
    MeshData& mesh,
    float z0,
    float z1,
    float x0_min,
    float x0_max,
    float x1_min,
    float x1_max,
    float hy0,
    float hy1,
    const Vec3f& color) {
    const Vec3f b00{x0_min, -hy0, z0};
    const Vec3f b10{x0_max, -hy0, z0};
    const Vec3f b11{x0_max,  hy0, z0};
    const Vec3f b01{x0_min,  hy0, z0};
    const Vec3f t00{x1_min, -hy1, z1};
    const Vec3f t10{x1_max, -hy1, z1};
    const Vec3f t11{x1_max,  hy1, z1};
    const Vec3f t01{x1_min,  hy1, z1};

    const Vec3f centroid{
        0.25f * (x0_min + x0_max + x1_min + x1_max),
        0.0f,
        0.5f * (z0 + z1)
    };
    const auto emit_face = [&](const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& d) {
        const Vec3f fc = (a + b + c + d) * 0.25f;
        AppendOrientedHullQuad(mesh, a, b, c, d, fc - centroid, color);
    };

    emit_face(t00, t01, t11, t10);  // +Z top
    emit_face(b00, b10, b11, b01);  // -Z bottom
    emit_face(b10, t10, t11, b11);  // +X front
    emit_face(b00, b01, t01, t00);  // -X rear
    emit_face(b01, b11, t11, t01);  // +Y right
    emit_face(b00, t00, t10, b10);  // -Y left
}

/// Thin sloped rectangular panel flush against a front-facing raked surface
/// running from (x_bot, z_bot) to (x_top, z_top), extruded outward by `depth`.
void AppendRakedFrontPanel(
    MeshData& mesh,
    float x_bot,
    float z_bot,
    float x_top,
    float z_top,
    float half_width_y,
    float depth,
    const Vec3f& color) {
    const float dx = x_top - x_bot;
    const float dz = z_top - z_bot;
    const Vec3f out_n = Vec3f{dz, 0.0f, -dx}.Normalized();
    const Vec3f off = out_n * depth;

    const Vec3f i00{x_bot, -half_width_y, z_bot};
    const Vec3f i01{x_bot,  half_width_y, z_bot};
    const Vec3f i11{x_top,  half_width_y, z_top};
    const Vec3f i10{x_top, -half_width_y, z_top};
    const Vec3f o00 = i00 + off;
    const Vec3f o01 = i01 + off;
    const Vec3f o11 = i11 + off;
    const Vec3f o10 = i10 + off;

    const Vec3f centroid = (i00 + i01 + i11 + i10 + o00 + o01 + o11 + o10) * 0.125f;
    const auto emit_face = [&](const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& d) {
        const Vec3f fc = (a + b + c + d) * 0.25f;
        AppendOrientedHullQuad(mesh, a, b, c, d, fc - centroid, color);
    };

    emit_face(o00, o10, o11, o01);  // front outward face
    emit_face(i00, i01, i11, i10);  // back face
    emit_face(i10, o10, o11, i11);  // top edge
    emit_face(i00, i01, o01, o00);  // bottom edge
    emit_face(i01, i11, o11, o01);  // +Y edge
    emit_face(i00, o00, o10, i10);  // -Y edge
}

/// Appends a Y-axis cylinder with optional end caps (used to build recessed rims and dual rear wheels
/// without wasting hidden interior cap triangles).
void AppendRoadWheelCylinderY(
    MeshData& mesh,
    const Vec3f& center,
    float radius,
    float length_y,
    int segments,
    bool cap_neg_y,
    bool cap_pos_y,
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

        if (cap_neg_y) {
            const Vec3f c_neg{center.x, center.y - hy, center.z};
            AppendTriUE5(mesh, c_neg, p3, p0, {0.0f, -1.0f, 0.0f}, {0.5f, 0.5f}, {0.0f, v1}, {0.0f, v0}, color);
        }
        if (cap_pos_y) {
            const Vec3f c_pos{center.x, center.y + hy, center.z};
            AppendTriUE5(mesh, c_pos, p1, p2, {0.0f, 1.0f, 0.0f}, {0.5f, 0.5f}, {0.0f, v0}, {0.0f, v1}, color);
        }
    }
}

/// Appends a single-tire front steer wheel pair with recessed steel rim and center hub cap.
/// Outer tire edge stays at track_half_y + tire_width * 0.5 (never protruding outside body flank).
void AppendSteerWheelPair(
    MeshData& mesh,
    float x,
    float track_half_y,
    float radius,
    float tire_width,
    const Vec3f& tire_col,
    const Vec3f& rim_col,
    const Vec3f& hub_col) {
    const float outer_face = track_half_y + tire_width * 0.5f;
    for (float side : {-1.0f, 1.0f}) {
        const bool is_pos = (side > 0.0f);
        AppendRoadWheelCylinderY(mesh, {x, side * track_half_y, radius}, radius, tire_width, 12, true, true, tire_col);
        // Recessed wheel rim dish just inside the outer sidewall
        AppendRoadWheelCylinderY(
            mesh, {x, side * (outer_face - 1.2f), radius}, radius * 0.58f, 3.2f, 8, !is_pos, is_pos, rim_col);
        // Center steer hub cap
        AppendRoadWheelCylinderY(
            mesh, {x, side * (outer_face + 0.4f), radius}, radius * 0.27f, 2.8f, 8, !is_pos, is_pos, hub_col);
    }
}

/// Appends a heavy-duty dual rear drive wheel pair (twin tires per side + deep-dish steel rim + drive hub).
void AppendDualWheelPair(
    MeshData& mesh,
    float x,
    float inner_y,
    float outer_y,
    float radius,
    float single_tire_width,
    const Vec3f& tire_col,
    const Vec3f& rim_col,
    const Vec3f& hub_col) {
    const float outer_face = outer_y + single_tire_width * 0.5f;
    for (float side : {-1.0f, 1.0f}) {
        const bool is_pos = (side > 0.0f);
        // Inner dual tire (cap chassis-facing side; skip hidden face between twins)
        AppendRoadWheelCylinderY(
            mesh, {x, side * inner_y, radius}, radius, single_tire_width, 12, is_pos, !is_pos, tire_col);
        // Outer dual tire (cap exterior-facing side)
        AppendRoadWheelCylinderY(
            mesh, {x, side * outer_y, radius}, radius, single_tire_width, 12, !is_pos, is_pos, tire_col);
        // Deep-dish rim ring and axle hub boss
        AppendRoadWheelCylinderY(
            mesh, {x, side * (outer_face - 1.4f), radius}, radius * 0.54f, 3.4f, 8, !is_pos, is_pos, rim_col);
        AppendRoadWheelCylinderY(
            mesh, {x, side * (outer_face + 0.3f), radius}, radius * 0.25f, 3.0f, 8, !is_pos, is_pos, hub_col);
    }
}

/// Appends an open-ended cylindrical band ring along X (omitting hidden flat end caps).
void AppendCylinderBandX(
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
    }
}

/// Appends a horizontal pressure vessel along X with 2-ring ellipsoidal dished end heads.
void AppendDishedTankX(
    MeshData& mesh,
    const Vec3f& center,
    float radius,
    float barrel_len,
    float dome_depth,
    int segments,
    const Vec3f& color) {
    const float hx = barrel_len * 0.5f;
    const float step = (2.0f * kPi) / static_cast<float>(segments);

    // Cylindrical barrel (no flat end caps)
    AppendCylinderBandX(mesh, center, radius, barrel_len, segments, color);

    // 2-ring dished ellipsoidal heads on -X and +X
    const float r_mid = radius * 0.72f;
    const float x_mid_off = dome_depth * 0.65f;
    for (float end_sign : {-1.0f, 1.0f}) {
        const float x_rim = center.x + end_sign * hx;
        const float x_mid = x_rim + end_sign * x_mid_off;
        const float x_tip = x_rim + end_sign * dome_depth;
        const Vec3f tip{x_tip, center.y, center.z};

        for (int i = 0; i < segments; ++i) {
            const float a0 = static_cast<float>(i) * step;
            const float a1 = static_cast<float>(i + 1) * step;
            const float c0 = std::cos(a0);
            const float s0 = std::sin(a0);
            const float c1 = std::cos(a1);
            const float s1 = std::sin(a1);

            const Vec3f p0{x_rim, center.y + c0 * radius, center.z + s0 * radius};
            const Vec3f p1{x_rim, center.y + c1 * radius, center.z + s1 * radius};
            const Vec3f m0{x_mid, center.y + c0 * r_mid, center.z + s0 * r_mid};
            const Vec3f m1{x_mid, center.y + c1 * r_mid, center.z + s1 * r_mid};

            const Vec3f quad_hint{
                end_sign * 0.55f,
                (c0 + c1) * 0.5f,
                (s0 + s1) * 0.5f
            };
            AppendOrientedHullQuad(mesh, p0, p1, m1, m0, quad_hint, color);

            const Vec3f tri_hint{
                end_sign * 0.90f,
                (c0 + c1) * 0.25f,
                (s0 + s1) * 0.25f
            };
            AppendOrientedHullTri(mesh, m0, m1, tip, tri_hint, color);
        }
    }
}

/// Appends a timber log cylinder along X with contrasting bark and cut end-grain caps.
void AppendLogX(
    MeshData& mesh,
    const Vec3f& center,
    float radius,
    float length,
    int segments,
    const Vec3f& bark_col,
    const Vec3f& end_grain_col) {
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

        AppendQuadUE5(mesh, p0, p1, p2, p3, n, {0.0f, v0}, {u_len, v0}, {u_len, v1}, {0.0f, v1}, bark_col);

        const Vec3f c_neg{center.x - hx, center.y, center.z};
        const Vec3f c_pos{center.x + hx, center.y, center.z};
        AppendTriUE5(mesh, c_neg, p0, p3, {-1.0f, 0.0f, 0.0f}, {0.5f, 0.5f}, {0.0f, v0}, {0.0f, v1}, end_grain_col);
        AppendTriUE5(mesh, c_pos, p2, p1, {1.0f, 0.0f, 0.0f}, {0.5f, 0.5f}, {0.0f, v1}, {0.0f, v0}, end_grain_col);
    }
}

/// Appends a faceted 5-segment road-vehicle wheel-arch fender eyebrow and dark inner wheel-well backing.
void AppendWheelArch(
    MeshData& mesh,
    float wheel_x,
    float body_half_y,
    float arch_half_len,
    float z_top,
    const Vec3f& flare_col,
    const Vec3f& well_col) {
    // Dark inner wheel-well backing behind the tire
    AppendBox(mesh, {wheel_x, 0.0f, z_top - 15.0f}, {arch_half_len * 1.88f, (body_half_y - 26.0f) * 2.0f, 34.0f}, well_col);

    // 5-segment chamfered fender arch profile (6 inner/outer profile stations in X-Z)
    const float r_in = arch_half_len;
    const float r_out = arch_half_len + 6.0f;
    const float z_bot = z_top - 26.0f;
    const float z_mid = z_top - 8.0f;
    const float z_crown_in = z_top;
    const float z_crown_out = z_top + 6.5f;
    const float x_shoulder = r_in * 0.52f;

    const std::array<Vec2f, 6> inner_xz = {{
        {wheel_x - r_in, z_bot},
        {wheel_x - r_in, z_mid},
        {wheel_x - x_shoulder, z_crown_in},
        {wheel_x + x_shoulder, z_crown_in},
        {wheel_x + r_in, z_mid},
        {wheel_x + r_in, z_bot},
    }};
    const std::array<Vec2f, 6> outer_xz = {{
        {wheel_x - r_out, z_bot},
        {wheel_x - r_out, z_mid + 2.0f},
        {wheel_x - (x_shoulder + 3.0f), z_crown_out},
        {wheel_x + (x_shoulder + 3.0f), z_crown_out},
        {wheel_x + r_out, z_mid + 2.0f},
        {wheel_x + r_out, z_bot},
    }};

    for (float side : {-1.0f, 1.0f}) {
        const float y_in = side * (body_half_y - 3.5f);
        const float y_out = side * (body_half_y + 2.2f);
        for (size_t s = 0; s + 1u < inner_xz.size(); ++s) {
            const Vec3f i0{inner_xz[s].x, y_in, inner_xz[s].y};
            const Vec3f i1{inner_xz[s + 1u].x, y_in, inner_xz[s + 1u].y};
            const Vec3f o0{outer_xz[s].x, y_in, outer_xz[s].y};
            const Vec3f o1{outer_xz[s + 1u].x, y_in, outer_xz[s + 1u].y};
            const Vec3f fi0{inner_xz[s].x, y_out, inner_xz[s].y};
            const Vec3f fi1{inner_xz[s + 1u].x, y_out, inner_xz[s + 1u].y};
            const Vec3f fo0{outer_xz[s].x, y_out, outer_xz[s].y};
            const Vec3f fo1{outer_xz[s + 1u].x, y_out, outer_xz[s + 1u].y};

            const Vec3f seg_c = (i0 + i1 + o0 + o1 + fi0 + fi1 + fo0 + fo1) * 0.125f;
            auto emit = [&](const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& d) {
                AppendOrientedHullQuad(mesh, a, b, c, d, ((a + b + c + d) * 0.25f) - seg_c, flare_col);
            };
            emit(fi0, fi1, fo1, fo0);  // exterior side face
            emit(o0, o1, fo1, fo0);    // outer rim edge
            emit(i0, fi0, fi1, i1);    // inner arch lip
        }
    }
}

/// Appends a flush exterior transit boarding door on the +Y (curb) side of a bus.
void AppendBusDoor(
    MeshData& mesh,
    float center_x,
    float width_x,
    float body_half_y,
    bool double_leaf,
    const Vec3f& frame_col,
    const Vec3f& glass_col,
    const Vec3f& kick_col,
    const Vec3f& handle_col) {
    const float y_frame = body_half_y + 0.7f;
    const float y_glass = body_half_y + 1.3f;
    const float y_seal = body_half_y + 1.8f;
    // Outer recessed door surround (z = 36..154)
    AppendBox(mesh, {center_x, y_frame, 95.0f}, {width_x, 2.6f, 118.0f}, frame_col);
    // Lower kickplate / step threshold
    AppendBox(mesh, {center_x, y_glass, 44.0f}, {width_x - 6.0f, 2.0f, 15.0f}, kick_col);
    // Upper and lower glazed door panes (lower panes at z = 56..92, upper at z = 102..150)
    if (double_leaf) {
        const float leaf_w = (width_x - 10.0f) * 0.5f;
        for (float s : {-1.0f, 1.0f}) {
            const float lx = center_x + s * (leaf_w * 0.5f + 2.0f);
            AppendBox(mesh, {lx, y_glass, 126.0f}, {leaf_w, 2.0f, 48.0f}, glass_col);
            AppendBox(mesh, {lx, y_glass, 74.0f}, {leaf_w, 2.0f, 36.0f}, glass_col);
        }
        // Center rubber door seal & vertical exterior grab rail
        AppendBox(mesh, {center_x, y_seal, 98.0f}, {3.0f, 1.8f, 108.0f}, frame_col);
        AppendBox(mesh, {center_x + 4.5f, y_seal + 0.3f, 96.0f}, {2.0f, 1.8f, 22.0f}, handle_col);
    } else {
        AppendBox(mesh, {center_x, y_glass, 126.0f}, {width_x - 8.0f, 2.0f, 48.0f}, glass_col);
        AppendBox(mesh, {center_x, y_glass, 74.0f}, {width_x - 8.0f, 2.0f, 36.0f}, glass_col);
        AppendBox(mesh, {center_x - width_x * 0.34f, y_seal + 0.3f, 96.0f}, {2.2f, 1.8f, 20.0f}, handle_col);
    }
}

}  // namespace

MeshData ProceduralModels::BuildBusMesh() {
    MeshData m;
    const Vec3f chassis_col{0.16f, 0.17f, 0.20f};
    const Vec3f well_col{0.10f, 0.11f, 0.13f};
    const Vec3f tire_col{0.11f, 0.12f, 0.14f};
    const Vec3f rim_col{0.78f, 0.80f, 0.84f};
    const Vec3f hub_col{0.42f, 0.45f, 0.50f};
    const Vec3f body_col{0.94f, 0.70f, 0.16f};
    const Vec3f stripe_col{0.16f, 0.40f, 0.84f};
    const Vec3f trim_col{0.20f, 0.22f, 0.26f};
    const Vec3f win_col{0.13f, 0.24f, 0.36f};
    const Vec3f roof_col{0.93f, 0.93f, 0.89f};
    const Vec3f hvac_col{0.80f, 0.83f, 0.86f};
    const Vec3f bumper_col{0.24f, 0.26f, 0.30f};
    const Vec3f headlight_col{1.0f, 0.96f, 0.70f};
    const Vec3f amber_col{0.96f, 0.62f, 0.10f};
    const Vec3f taillight_col{0.94f, 0.14f, 0.14f};
    const Vec3f kick_col{0.58f, 0.60f, 0.64f};
    const Vec3f chrome_col{0.84f, 0.86f, 0.90f};

    constexpr float kBodyHalfY = 90.0f;
    constexpr float kFrontAxleX = 132.0f;
    constexpr float kRearAxleX = -132.0f;
    constexpr float kWheelRadius = 28.0f;

    // 1. Undercarriage ladder chassis, solid axle shafts, differential, exhaust tailpipe, and grounded wheels (Z = 0)
    AppendBox(m, {-4.0f, 0.0f, 36.0f}, {410.0f, 126.0f, 16.0f}, chassis_col);
    AppendCylinderY(m, {kFrontAxleX, 0.0f, kWheelRadius}, 6.0f, 146.0f, 8, chassis_col);
    AppendCylinderY(m, {kRearAxleX, 0.0f, kWheelRadius}, 6.5f, 140.0f, 8, chassis_col);
    AppendBox(m, {kRearAxleX, 0.0f, kWheelRadius}, {22.0f, 26.0f, 20.0f}, well_col);
    // Single front steer wheels + dual rear drive wheels tucked cleanly inside kBodyHalfY (|Y| <= 88)
    AppendSteerWheelPair(m, kFrontAxleX, 78.5f, kWheelRadius, 18.0f, tire_col, rim_col, hub_col);
    AppendDualWheelPair(m, kRearAxleX, 68.5f, 82.0f, kWheelRadius, 12.0f, tire_col, rim_col, hub_col);
    // Rear left exhaust tailpipe tucked under rear bumper
    AppendCylinderX(m, {-212.0f, -54.0f, 26.0f}, 4.5f, 28.0f, 8, chrome_col);

    // 2. Sculpted lower body skirts split cleanly around front and rear wheel arches + service bay panels
    AppendBox(m, {189.0f, 0.0f, 50.0f}, {42.0f, 178.0f, 34.0f}, body_col);     // front overhang skirt
    AppendBox(m, {0.0f, 0.0f, 50.0f}, {188.0f, 178.0f, 34.0f}, body_col);      // mid-wheelbase skirt
    AppendBox(m, {-193.0f, 0.0f, 50.0f}, {50.0f, 178.0f, 34.0f}, body_col);    // rear overhang skirt
    // Subtle dark panel seams for luggage/battery compartments on -Y mid-wheelbase skirt
    for (float bx : {-64.0f, -12.0f, 40.0f}) {
        AppendBox(m, {bx, -(kBodyHalfY - 0.3f), 49.0f}, {2.2f, 2.0f, 26.0f}, trim_col);
    }
    AppendWheelArch(m, kFrontAxleX, kBodyHalfY, 33.0f, 60.0f, bumper_col, well_col);
    AppendWheelArch(m, kRearAxleX, kBodyHalfY, 33.0f, 60.0f, bumper_col, well_col);

    // 3. Lower beltline body (z = 66..102), vertical window band (z = 102..156, flush glazing),
    //    and upper tumblehome header (z = 156..165) with raked front nose.
    AppendTaperedPrismZ(m, 66.0f, 102.0f, -218.0f, 212.0f, -218.0f, 208.0f, kBodyHalfY, kBodyHalfY, body_col);
    AppendTaperedPrismZ(m, 102.0f, 156.0f, -218.0f, 208.0f, -218.0f, 196.0f, kBodyHalfY, kBodyHalfY, body_col);
    AppendTaperedPrismZ(m, 156.0f, 165.0f, -218.0f, 196.0f, -214.0f, 193.0f, kBodyHalfY, kBodyHalfY - 2.0f, body_col);

    // Transit livery belt stripe & rub rail: continuous on -Y and rear -X, cleanly split around +Y boarding doors
    // -Y off-side continuous stripe & rub rail
    AppendBox(m, {-6.0f, -(kBodyHalfY + 0.5f), 82.0f}, {424.0f, 2.0f, 18.0f}, stripe_col);
    AppendBox(m, {-6.0f, -(kBodyHalfY + 0.7f), 68.0f}, {422.0f, 2.4f, 5.0f}, trim_col);
    // Rear -X wrap-around livery band
    AppendBox(m, {-218.6f, 0.0f, 82.0f}, {2.2f, 182.0f, 18.0f}, stripe_col);
    // +Y curb-side segments split around mid door (x = -17..29) and front overhang door (x = 171.5..195.5)
    const std::array<std::pair<float, float>, 3> kCurbBandSpans = {{
        {-218.0f, -18.0f},
        {30.0f, 171.0f},
        {196.0f, 207.0f},
    }};
    for (const auto& span : kCurbBandSpans) {
        const float cx = 0.5f * (span.first + span.second);
        const float len = span.second - span.first;
        AppendBox(m, {cx, kBodyHalfY + 0.5f, 82.0f}, {len, 2.0f, 18.0f}, stripe_col);
        AppendBox(m, {cx, kBodyHalfY + 0.7f, 68.0f}, {len, 2.4f, 5.0f}, trim_col);
    }
    // Upper continuous window drip rail on both sides
    for (float side : {-1.0f, 1.0f}) {
        AppendBox(m, {-12.0f, side * (kBodyHalfY + 0.6f), 156.5f}, {404.0f, 2.4f, 3.0f}, trim_col);
    }

    // 4. Front & rear wrap-around bumpers + radiator grille + rear engine bay louvers
    AppendBox(m, {214.0f, 0.0f, 39.0f}, {14.0f, 184.0f, 22.0f}, bumper_col);
    AppendBox(m, {220.0f, 0.0f, 39.0f}, {3.0f, 174.0f, 8.0f}, trim_col);
    AppendBox(m, {-221.0f, 0.0f, 40.0f}, {14.0f, 184.0f, 22.0f}, bumper_col);
    AppendBox(m, {212.0f, 0.0f, 64.0f}, {6.0f, 92.0f, 20.0f}, chassis_col);
    for (int s = 0; s < 3; ++s) {
        AppendBox(m, {214.5f, 0.0f, 58.0f + static_cast<float>(s) * 6.0f}, {3.0f, 84.0f, 2.5f}, chrome_col);
    }
    for (int s = 0; s < 4; ++s) {
        AppendBox(m, {-219.0f, 0.0f, 58.0f + static_cast<float>(s) * 8.0f}, {3.0f, 108.0f, 3.5f}, chassis_col);
    }

    // 5. Raked panoramic front windshield, center divider mullion, twin wipers, destination LED board, and flush rear window
    AppendRakedFrontPanel(m, 207.8f, 103.0f, 196.2f, 154.0f, 82.0f, 2.2f, trim_col);
    AppendRakedFrontPanel(m, 207.4f, 105.0f, 196.6f, 152.0f, 77.0f, 3.2f, win_col);
    // Center windshield divider pillar + twin dark wiper blades
    AppendRakedFrontPanel(m, 207.4f, 104.0f, 196.6f, 153.0f, 2.2f, 4.0f, trim_col);
    for (float wy : {-34.0f, 34.0f}) {
        AppendBox(m, {209.2f, wy, 109.5f}, {3.0f, 34.0f, 2.6f}, well_col);
    }
    // Destination LED sign box above windshield
    AppendRakedFrontPanel(m, 196.2f, 154.0f, 193.6f, 164.0f, 64.0f, 3.4f, trim_col);
    AppendRakedFrontPanel(m, 196.0f, 155.8f, 193.9f, 162.2f, 56.0f, 4.2f, amber_col);
    // Flush rear window on vertical -X upper wall (z = 102..156)
    AppendBox(m, {-218.0f, 0.0f, 132.0f}, {3.6f, 152.0f, 44.0f}, trim_col);
    AppendBox(m, {-219.2f, 0.0f, 132.0f}, {2.6f, 144.0f, 38.0f}, win_col);

    // 6. Distinct flush side window rows on vertical flanks (|y| = 90) + visible mullions + curb-side boarding doors
    AppendBox(m, {-14.0f, -kBodyHalfY, 132.0f}, {396.0f, 2.6f, 46.0f}, trim_col);
    AppendBox(m, {-14.0f,  kBodyHalfY, 132.0f}, {396.0f, 2.6f, 46.0f}, trim_col);
    // -Y (off-side / driver side): 6 balanced panoramic windows separated by structural pillars
    const std::array<float, 6> kLeftWinCenters = {-174.0f, -108.0f, -42.0f, 24.0f, 90.0f, 154.0f};
    for (float wx : kLeftWinCenters) {
        const float ww = (wx > 140.0f) ? 54.0f : 58.0f;
        AppendBox(m, {wx, -(kBodyHalfY + 0.8f), 132.0f}, {ww, 2.2f, 40.0f}, win_col);
    }
    // +Y (curb side): 5 passenger windows interspersed with mid-cabin & front-overhang boarding doors
    const std::array<float, 5> kRightWinCenters = {-174.0f, -108.0f, -48.0f, 68.0f, 134.0f};
    for (float wx : kRightWinCenters) {
        AppendBox(m, {wx, kBodyHalfY + 0.8f, 132.0f}, {56.0f, 2.2f, 40.0f}, win_col);
    }
    // Front overhang single-leaf (clear of both front wheel arch at x=171 and raked A-pillar at x=196)
    // and mid-cabin double-leaf boarding doors on +Y
    AppendBusDoor(m, 183.5f, 24.0f, kBodyHalfY, false, trim_col, win_col, kick_col, chrome_col);
    AppendBusDoor(m, 6.0f, 46.0f, kBodyHalfY, true, trim_col, win_col, kick_col, chrome_col);

    // 7. Crowned/beveled roof (z = 165..175, hy: 88 -> 76) + streamlined HVAC pods + emergency roof hatches
    AppendTaperedPrismZ(m, 165.0f, 175.0f, -214.0f, 193.0f, -206.0f, 185.0f, kBodyHalfY - 2.0f, 76.0f, roof_col);
    // Rear & forward low-profile HVAC pods with twin fan shroud grilles
    AppendTaperedPrismZ(m, 175.0f, 191.0f, -128.0f, -18.0f, -120.0f, -26.0f, 54.0f, 46.0f, hvac_col);
    AppendBox(m, {-94.0f, 0.0f, 191.6f}, {32.0f, 58.0f, 2.6f}, trim_col);
    AppendBox(m, {-52.0f, 0.0f, 191.6f}, {32.0f, 58.0f, 2.6f}, trim_col);
    AppendTaperedPrismZ(m, 175.0f, 189.0f, 28.0f, 114.0f, 36.0f, 106.0f, 48.0f, 40.0f, hvac_col);
    AppendBox(m, {71.0f, 0.0f, 189.6f}, {54.0f, 50.0f, 2.6f}, trim_col);
    // Roof emergency escape hatches (strategic top-down readability)
    AppendBox(m, {-164.0f, 0.0f, 176.8f}, {36.0f, 46.0f, 3.8f}, hvac_col);
    AppendBox(m, {146.0f, 0.0f, 176.8f}, {34.0f, 44.0f, 3.8f}, hvac_col);

    // 8. Side mirrors on twin stalks (keep |Y| <= 104 cm for lane clearance)
    for (float side : {-1.0f, 1.0f}) {
        AppendBox(m, {199.0f, side * 94.0f, 141.0f}, {12.0f, 12.0f, 4.0f}, bumper_col);
        AppendBox(m, {199.0f, side * 94.0f, 120.0f}, {12.0f, 12.0f, 4.0f}, bumper_col);
        AppendBox(m, {205.0f, side * 99.0f, 130.0f}, {10.0f, 8.0f, 28.0f}, bumper_col);
    }

    // 9. Headlights, amber turn indicators, vertical taillight clusters, and roof clearance lamps
    for (float side : {-1.0f, 1.0f}) {
        // Front headlight + outer amber turn indicator
        AppendBox(m, {212.0f, side * 62.0f, 64.0f}, {6.0f, 24.0f, 14.0f}, headlight_col);
        AppendBox(m, {211.0f, side * 80.0f, 64.0f}, {6.0f, 10.0f, 14.0f}, amber_col);
        // Rear vertical taillight cluster (red brake/tail + amber turn indicator)
        AppendBox(m, {-219.5f, side * 74.0f, 78.0f}, {6.0f, 16.0f, 26.0f}, taillight_col);
        AppendBox(m, {-219.5f, side * 74.0f, 60.0f}, {6.0f, 16.0f, 9.0f}, amber_col);
        // Roof clearance marker lamps (amber front, red rear)
        AppendBox(m, {188.0f, side * 64.0f, 170.0f}, {8.0f, 10.0f, 6.0f}, amber_col);
        AppendBox(m, {-210.0f, side * 64.0f, 170.0f}, {8.0f, 10.0f, 6.0f}, taillight_col);
    }

    return m;
}

MeshData ProceduralModels::BuildTruckMesh(uint8_t cargo_slot) {
    MeshData m;
    const Vec3f chassis_col{0.16f, 0.17f, 0.20f};
    const Vec3f dark_steel{0.11f, 0.12f, 0.14f};
    const Vec3f tire_col{0.11f, 0.12f, 0.14f};
    const Vec3f rim_col{0.76f, 0.78f, 0.82f};
    const Vec3f hub_col{0.40f, 0.43f, 0.48f};
    const Vec3f chrome_col{0.84f, 0.86f, 0.90f};
    const Vec3f cab_col{0.80f, 0.22f, 0.18f};
    const Vec3f cab_accent{0.62f, 0.15f, 0.13f};
    const Vec3f trim_col{0.20f, 0.22f, 0.26f};
    const Vec3f win_col{0.13f, 0.24f, 0.36f};
    const Vec3f headlight_col{1.0f, 0.96f, 0.70f};
    const Vec3f amber_col{0.96f, 0.62f, 0.10f};
    const Vec3f taillight_col{0.94f, 0.14f, 0.14f};

    constexpr float kWheelRadius = 28.0f;
    constexpr float kFrontAxleX = 144.0f;
    constexpr float kMidAxleX = -76.0f;
    constexpr float kRearAxleX = -154.0f;

    // 1. Twin-rail ladder chassis, crossmembers, axles, 10 tires (steer + tandem duals) touching Z = 0, and fuel tanks
    for (float side : {-1.0f, 1.0f}) {
        AppendBox(m, {-4.0f, side * 44.0f, 40.0f}, {418.0f, 18.0f, 18.0f}, chassis_col);
    }
    for (float cx : {-196.0f, -115.0f, -20.0f, 70.0f, 192.0f}) {
        AppendBox(m, {cx, 0.0f, 40.0f}, {14.0f, 88.0f, 14.0f}, dark_steel);
    }
    // Axles and rear tandem differentials (axle ends terminate inside wheels, so omit hidden end caps)
    AppendRoadWheelCylinderY(m, {kFrontAxleX, 0.0f, kWheelRadius}, 6.0f, 144.0f, 8, false, false, chassis_col);
    AppendRoadWheelCylinderY(m, {kMidAxleX, 0.0f, kWheelRadius}, 6.5f, 136.0f, 8, false, false, chassis_col);
    AppendRoadWheelCylinderY(m, {kRearAxleX, 0.0f, kWheelRadius}, 6.5f, 136.0f, 8, false, false, chassis_col);
    AppendBox(m, {kMidAxleX, 0.0f, kWheelRadius}, {22.0f, 24.0f, 20.0f}, dark_steel);
    AppendBox(m, {kRearAxleX, 0.0f, kWheelRadius}, {22.0f, 24.0f, 20.0f}, dark_steel);

    // Front single steer pair + tandem dual rear drive pairs (every tire touches Z = 0 at |Y| > 60)
    AppendSteerWheelPair(m, kFrontAxleX, 78.5f, kWheelRadius, 18.0f, tire_col, rim_col, hub_col);
    AppendDualWheelPair(m, kMidAxleX, 68.5f, 82.0f, kWheelRadius, 12.0f, tire_col, rim_col, hub_col);
    AppendDualWheelPair(m, kRearAxleX, 68.5f, 82.0f, kWheelRadius, 12.0f, tire_col, rim_col, hub_col);

    // Tandem rear mudguards with front/rear splash aprons + rear underrun bumper with taillights
    for (float side : {-1.0f, 1.0f}) {
        AppendBox(m, {-115.0f, side * 76.0f, 61.0f}, {148.0f, 30.0f, 5.0f}, trim_col);
        AppendBox(m, {-41.0f, side * 76.0f, 46.0f}, {4.0f, 28.0f, 26.0f}, dark_steel);
        AppendBox(m, {-189.0f, side * 76.0f, 41.0f}, {4.0f, 28.0f, 36.0f}, dark_steel);
        // Side cyclist underrun safety bars in the open bay between fuel tanks (x = 0) and splash aprons (x = -39)
        AppendBox(m, {-19.5f, side * 84.0f, 32.0f}, {35.0f, 4.5f, 9.0f}, rim_col);
    }
    AppendBox(m, {-215.0f, 0.0f, 34.0f}, {12.0f, 174.0f, 16.0f}, chassis_col);
    for (float side : {-1.0f, 1.0f}) {
        AppendBox(m, {-220.0f, side * 66.0f, 34.0f}, {4.0f, 24.0f, 10.0f}, taillight_col);
        AppendBox(m, {-220.0f, side * 82.0f, 34.0f}, {4.0f, 8.0f, 10.0f}, amber_col);
    }

    // Twin cylindrical side fuel tanks with slim mounting straps + filler caps
    for (float side : {-1.0f, 1.0f}) {
        AppendCylinderX(m, {32.0f, side * 72.0f, 41.0f}, 14.0f, 64.0f, 8, rim_col);
        AppendCylinderBandX(m, {16.0f, side * 72.0f, 41.0f}, 14.8f, 4.5f, 8, dark_steel);
        AppendCylinderBandX(m, {48.0f, side * 72.0f, 41.0f}, 14.8f, 4.5f, 8, dark_steel);
        AppendBox(m, {48.0f, side * 76.0f, 55.5f}, {7.0f, 7.0f, 4.0f}, dark_steel);
    }

    // 2. Credible cab-over lorry cab: stepped bumper, slatted grille, flush vertical glazing + upper tumblehome,
    //    raked windshield, wipers, aerodynamic visor, mirrors, door seams, entry steps, grab handles, exhaust
    // Heavy front bumper + recessed tow hitch + headlights & corner turn signals
    AppendBox(m, {212.0f, 0.0f, 40.0f}, {16.0f, 180.0f, 22.0f}, trim_col);
    AppendBox(m, {219.0f, 0.0f, 38.0f}, {4.0f, 76.0f, 12.0f}, dark_steel);
    for (float side : {-1.0f, 1.0f}) {
        AppendBox(m, {219.5f, side * 64.0f, 42.0f}, {4.0f, 24.0f, 12.0f}, headlight_col);
        AppendBox(m, {218.5f, side * 82.0f, 42.0f}, {5.0f, 10.0f, 12.0f}, amber_col);
    }

    // Lower cab body (z = 56..108) with arched front wheel fender flare, dual entry steps, door outline & grab handles
    AppendTaperedPrismZ(m, 56.0f, 108.0f, 82.0f, 210.0f, 82.0f, 206.0f, 87.0f, 87.0f, cab_col);
    AppendWheelArch(m, kFrontAxleX, 87.0f, 32.0f, 60.0f, trim_col, dark_steel);
    for (float side : {-1.0f, 1.0f}) {
        // Dual cab boarding steps behind front wheel arch
        AppendBox(m, {99.0f, side * 83.0f, 40.0f}, {20.0f, 10.0f, 4.5f}, rim_col);
        AppendBox(m, {99.0f, side * 85.0f, 52.0f}, {20.0f, 8.0f, 4.5f}, rim_col);
        // Side cab livery accent stripe, door vertical seam & handle
        AppendBox(m, {146.0f, side * 87.6f, 84.0f}, {122.0f, 2.0f, 11.0f}, cab_accent);
        AppendBox(m, {118.0f, side * 87.8f, 104.0f}, {2.2f, 2.0f, 86.0f}, trim_col);
        AppendBox(m, {128.0f, side * 88.4f, 96.0f}, {14.0f, 2.8f, 4.0f}, trim_col);
        // Vertical chrome boarding grab handle behind door
        AppendBox(m, {90.0f, side * 88.5f, 98.0f}, {3.0f, 3.0f, 42.0f}, chrome_col);
    }

    // Slatted front radiator grille with dark surround
    AppendBox(m, {209.0f, 0.0f, 80.0f}, {5.0f, 120.0f, 40.0f}, dark_steel);
    for (int g = 0; g < 4; ++g) {
        AppendBox(m, {211.0f, 0.0f, 66.0f + static_cast<float>(g) * 9.0f}, {3.0f, 110.0f, 3.5f}, chrome_col);
    }

    // Cab greenhouse: vertical sides through window zone (z = 108..156, hy = 87) for flush glazing,
    // then clean tumblehome shoulder (z = 156..164, hy: 87 -> 82) and crowned roof (z = 164..173, hy: 82 -> 75)
    AppendTaperedPrismZ(m, 108.0f, 156.0f, 82.0f, 206.0f, 82.0f, 194.0f, 87.0f, 87.0f, cab_col);
    AppendTaperedPrismZ(m, 156.0f, 164.0f, 82.0f, 194.0f, 84.0f, 191.0f, 87.0f, 82.0f, cab_col);
    AppendTaperedPrismZ(m, 164.0f, 173.0f, 84.0f, 191.0f, 88.0f, 185.0f, 82.0f, 75.0f, cab_col);

    // Raked front windshield + twin wipers + sloped aerodynamic sun visor + flush side & rear cab windows
    AppendRakedFrontPanel(m, 205.5f, 111.0f, 194.3f, 155.0f, 77.0f, 2.2f, trim_col);
    AppendRakedFrontPanel(m, 205.0f, 113.0f, 194.8f, 153.0f, 73.0f, 3.2f, win_col);
    for (float wy : {-32.0f, 32.0f}) {
        AppendBox(m, {206.8f, wy, 117.0f}, {3.0f, 32.0f, 2.5f}, dark_steel);
    }
    // Sloped smoked sun visor above windshield
    AppendRakedFrontPanel(m, 199.5f, 155.0f, 191.5f, 163.0f, 78.0f, 6.0f, trim_col);
    // Rear cab window on -X back wall
    AppendBox(m, {81.4f, 0.0f, 134.0f}, {2.6f, 82.0f, 34.0f}, trim_col);
    AppendBox(m, {80.8f, 0.0f, 134.0f}, {2.2f, 76.0f, 28.0f}, win_col);
    // Flush left and right cab side windows + framed rear quarter windows
    for (float side : {-1.0f, 1.0f}) {
        AppendBox(m, {154.0f, side * 87.2f, 134.0f}, {66.0f, 2.6f, 38.0f}, trim_col);
        AppendBox(m, {154.0f, side * 87.9f, 134.0f}, {60.0f, 2.2f, 32.0f}, win_col);
        AppendBox(m, {102.0f, side * 87.2f, 134.0f}, {24.0f, 2.6f, 36.0f}, trim_col);
        AppendBox(m, {102.0f, side * 87.9f, 134.0f}, {18.0f, 2.2f, 30.0f}, win_col);
        // Roof marker lights & side mirrors on twin brackets (|Y| <= 102 cm)
        AppendBox(m, {186.0f, side * 56.0f, 174.5f}, {8.0f, 10.0f, 5.0f}, amber_col);
        AppendBox(m, {189.0f, side * 93.0f, 144.0f}, {10.0f, 12.0f, 4.0f}, trim_col);
        AppendBox(m, {189.0f, side * 93.0f, 122.0f}, {10.0f, 12.0f, 4.0f}, trim_col);
        AppendBox(m, {193.0f, side * 98.0f, 133.0f}, {9.0f, 7.0f, 28.0f}, trim_col);
    }

    // Vertical chrome exhaust stack (-Y behind cab, z = 64..204) & air intake snorkel (+Y behind cab)
    AppendCylinderZ(m, {72.0f, -75.0f, 64.0f}, 7.0f, 7.0f, 140.0f, 8, chrome_col);
    AppendCylinderZ(m, {72.0f, -75.0f, 92.0f}, 10.0f, 10.0f, 64.0f, 8, trim_col);
    AppendBox(m, {72.0f, 72.0f, 118.0f}, {15.0f, 18.0f, 84.0f}, dark_steel);

    // 3. Cargo-dependent body behind cab (x = -216..62)
    if (cargo_slot == 3u) {
        // Liquid / Oil Tanker: ellipsoidal dished pressure tank, saddles, open band rings,
        // rollover spill rails, 3 manway domes, slatted catwalk, side hose tubes, rear valve manifold & ladder
        const Vec3f tank_col{0.83f, 0.86f, 0.89f};
        const Vec3f band_col{0.34f, 0.38f, 0.44f};
        AppendBox(m, {-76.0f, 0.0f, 60.0f}, {268.0f, 132.0f, 14.0f}, chassis_col);
        for (float sx : {-166.0f, -76.0f, 14.0f}) {
            AppendBox(m, {sx, 0.0f, 78.0f}, {16.0f, 126.0f, 26.0f}, band_col);
        }
        // Dished pressure vessel (barrel -192..40, domes extending to -212..60)
        AppendDishedTankX(m, {-76.0f, 0.0f, 124.0f}, 64.0f, 232.0f, 20.0f, 16, tank_col);
        // Open reinforcing tank bands (no hidden flat end caps)
        for (float bx : {-154.0f, -76.0f, 2.0f}) {
            AppendCylinderBandX(m, {bx, 0.0f, 124.0f}, 66.2f, 9.0f, 16, band_col);
        }
        // 3 top manway domes + flanking rollover spill-containment rails + offset catwalk
        for (float dx : {-144.0f, -76.0f, -8.0f}) {
            AppendCylinderZ(m, {dx, 0.0f, 184.0f}, 15.0f, 13.5f, 13.0f, 8, band_col);
        }
        for (float ry : {-24.0f, 24.0f}) {
            AppendBox(m, {-76.0f, ry, 191.0f}, {214.0f, 5.0f, 11.0f}, rim_col);
        }
        AppendBox(m, {-76.0f, -35.0f, 185.0f}, {206.0f, 14.0f, 4.0f}, band_col);
        // Side flexible hose-storage tubes below tank belly
        for (float side : {-1.0f, 1.0f}) {
            AppendCylinderX(m, {-76.0f, side * 66.0f, 76.0f}, 8.0f, 210.0f, 8, band_col);
        }
        // Rear discharge valve manifold + dual spigots + access ladder on -X
        AppendBox(m, {-212.0f, 0.0f, 80.0f}, {12.0f, 56.0f, 18.0f}, band_col);
        for (float vy : {-16.0f, 16.0f}) {
            AppendBox(m, {-218.0f, vy, 80.0f}, {8.0f, 8.0f, 8.0f}, chrome_col);
        }
        for (float ly : {-14.0f, 14.0f}) {
            AppendBox(m, {-214.0f, ly, 134.0f}, {5.0f, 4.5f, 102.0f}, chassis_col);
        }
        for (int r = 0; r < 5; ++r) {
            AppendBox(m, {-215.0f, 0.0f, 94.0f + static_cast<float>(r) * 20.0f}, {4.5f, 28.0f, 3.5f}, chassis_col);
        }
    } else if (cargo_slot == 7u) {
        // Timber / Wood Flatbed: planked deck, open tubular steel headache rack, bolster stakes,
        // staggered logs with contrasting bark & pale cut end-grain, and high-visibility lashing straps
        const Vec3f deck_col{0.44f, 0.30f, 0.18f};
        const Vec3f log_a{0.52f, 0.33f, 0.17f};
        const Vec3f log_b{0.44f, 0.27f, 0.14f};
        const Vec3f log_c{0.58f, 0.38f, 0.20f};
        const Vec3f end_grain{0.84f, 0.72f, 0.48f};
        const Vec3f strap_col{0.92f, 0.46f, 0.08f};
        AppendBox(m, {-76.0f, 0.0f, 64.0f}, {274.0f, 180.0f, 16.0f}, deck_col);
        // Side deck rub rails
        for (float side : {-1.0f, 1.0f}) {
            AppendBox(m, {-76.0f, side * 91.0f, 64.0f}, {276.0f, 4.0f, 14.0f}, chassis_col);
        }
        // Open tubular steel cab-protection headache rack (outer frame + guard bars)
        for (float side : {-1.0f, 1.0f}) {
            AppendBox(m, {56.0f, side * 84.0f, 126.0f}, {10.0f, 10.0f, 108.0f}, chassis_col);
        }
        AppendBox(m, {56.0f, 0.0f, 178.0f}, {10.0f, 178.0f, 9.0f}, chassis_col);
        for (float hz : {102.0f, 128.0f, 154.0f}) {
            AppendBox(m, {56.0f, 0.0f, hz}, {7.0f, 160.0f, 6.0f}, dark_steel);
        }
        // 4 pairs of upright timber bolsters/stakes seated on heavy steel cross-beams
        for (float sx : {-196.0f, -118.0f, -40.0f, 34.0f}) {
            for (float side : {-1.0f, 1.0f}) {
                AppendBox(m, {sx, side * 86.0f, 124.0f}, {10.0f, 10.0f, 108.0f}, chassis_col);
            }
            AppendBox(m, {sx, 0.0f, 74.0f}, {12.0f, 182.0f, 9.0f}, dark_steel);
        }
        // Stacked logs with subtle X-stagger and pale cut end-grain caps
        AppendLogX(m, {-76.0f, -52.0f, 102.0f}, 24.0f, 256.0f, 8, log_a, end_grain);
        AppendLogX(m, {-80.0f,   0.0f, 102.0f}, 24.0f, 252.0f, 8, log_b, end_grain);
        AppendLogX(m, {-75.0f,  52.0f, 102.0f}, 24.0f, 258.0f, 8, log_a, end_grain);
        AppendLogX(m, {-79.0f, -26.0f, 144.0f}, 23.0f, 248.0f, 8, log_c, end_grain);
        AppendLogX(m, {-75.0f,  26.0f, 144.0f}, 23.0f, 246.0f, 8, log_b, end_grain);
        AppendLogX(m, {-78.0f,   0.0f, 180.0f}, 20.0f, 234.0f, 8, log_a, end_grain);
        // High-contrast cargo lashing straps wrapping over the timber stack
        for (float lx : {-156.0f, -4.0f}) {
            AppendBox(m, {lx, 0.0f, 200.5f}, {7.0f, 38.0f, 4.0f}, strap_col);
            for (float side : {-1.0f, 1.0f}) {
                AppendBox(m, {lx, side * 78.0f, 112.0f}, {7.0f, 4.5f, 86.0f}, strap_col);
            }
        }
    } else if (cargo_slot == 1u || cargo_slot == 8u) {
        // Bulk Coal (1) or Iron Ore (8) Heavy Open-Top Tipper: hollow dump tub walls, structural ribs,
        // tailgate hinges, front hydraulic lift cylinder, clear cab-protector canopy, and multi-peaked bulk heap
        const bool is_coal = (cargo_slot == 1u);
        const Vec3f bed_col = is_coal ? Vec3f{0.34f, 0.37f, 0.42f} : Vec3f{0.38f, 0.34f, 0.31f};
        const Vec3f rib_col = is_coal ? Vec3f{0.22f, 0.24f, 0.28f} : Vec3f{0.25f, 0.22f, 0.20f};
        const Vec3f load_a = is_coal ? Vec3f{0.12f, 0.13f, 0.15f} : Vec3f{0.62f, 0.28f, 0.14f};
        const Vec3f load_b = is_coal ? Vec3f{0.17f, 0.18f, 0.21f} : Vec3f{0.72f, 0.35f, 0.17f};
        // Tipper subframe + floor
        AppendBox(m, {-76.0f, 0.0f, 62.0f}, {272.0f, 174.0f, 14.0f}, chassis_col);
        // Open-top dump tub walls (4 distinct walls + dark interior floor so open rim reads clearly from above)
        AppendBox(m, {-76.0f, 0.0f, 72.0f}, {264.0f, 164.0f, 8.0f}, dark_steel);
        for (float side : {-1.0f, 1.0f}) {
            AppendBox(m, {-76.0f, side * 84.0f, 112.0f}, {272.0f, 10.0f, 82.0f}, bed_col);
            // Horizontal side reinforcement belt
            AppendBox(m, {-76.0f, side * 90.0f, 112.0f}, {272.0f, 5.0f, 9.0f}, rib_col);
        }
        AppendBox(m, {55.0f, 0.0f, 114.0f}, {10.0f, 176.0f, 86.0f}, bed_col);    // front bulkhead
        AppendBox(m, {-209.0f, 0.0f, 112.0f}, {10.0f, 176.0f, 82.0f}, bed_col);  // rear tailgate
        // External vertical structural ribs along sides
        for (float rx : {-186.0f, -116.0f, -46.0f, 24.0f}) {
            for (float side : {-1.0f, 1.0f}) {
                AppendBox(m, {rx, side * 90.5f, 112.0f}, {11.0f, 6.0f, 82.0f}, rib_col);
            }
        }
        // Hollow 4-sided top rim rail (front/rear rails meet inner face of side rails at |y| = 80 with zero corner overlap)
        for (float side : {-1.0f, 1.0f}) {
            AppendBox(m, {-77.0f, side * 86.0f, 155.0f}, {278.0f, 12.0f, 7.0f}, rib_col);
        }
        AppendBox(m, {56.0f, 0.0f, 155.0f}, {12.0f, 160.0f, 7.0f}, rib_col);
        AppendBox(m, {-210.0f, 0.0f, 155.0f}, {12.0f, 160.0f, 7.0f}, rib_col);
        // Rear tailgate top pivot hinges & lower locking latches
        for (float side : {-1.0f, 1.0f}) {
            AppendBox(m, {-214.0f, side * 72.0f, 152.0f}, {9.0f, 10.0f, 12.0f}, dark_steel);
            AppendBox(m, {-214.0f, side * 72.0f, 78.0f}, {8.0f, 9.0f, 10.0f}, chrome_col);
        }
        // Front cab-protector canopy (x = 58..78, |y| <= 62: clear of cab back wall, exhaust stack, and intake snorkel)
        AppendBox(m, {68.0f, 0.0f, 166.0f}, {20.0f, 124.0f, 7.0f}, rib_col);
        // Multi-stage chrome hydraulic tipper lift cylinder mounted behind cab
        AppendCylinderZ(m, {63.0f, 0.0f, 62.0f}, 9.5f, 9.5f, 54.0f, 8, dark_steel);
        AppendCylinderZ(m, {63.0f, 0.0f, 114.0f}, 6.5f, 6.5f, 44.0f, 8, chrome_col);
        // Sculpted multi-peaked heaped bulk cargo mound rising cleanly above the open tub rim
        AppendTaperedPrismZ(m, 146.0f, 178.0f, -200.0f, 46.0f, -154.0f, 10.0f, 76.0f, 44.0f, load_a);
        AppendTaperedPrismZ(m, 166.0f, 186.0f, -162.0f, -42.0f, -124.0f, -72.0f, 50.0f, 24.0f, load_b);
        AppendTaperedPrismZ(m, 164.0f, 183.0f, -66.0f, 34.0f, -32.0f, 12.0f, 48.0f, 22.0f, load_b);
    } else {
        // Enclosed Box / Goods / Mail Freight Van with 2-step swept cab roof fairing, side aero wings,
        // upper-front reefer unit, metallic corner extrusions, roof ribs, and detailed rear barn doors.
        // Note: all cargo-zone geometry at x < 50, z > 75 stays strictly axis-aligned (no Y-Z sloped normals).
        const Vec3f van_col = (cargo_slot == 2u || cargo_slot == 0u)
            ? Vec3f{0.84f, 0.72f, 0.22f}
            : Vec3f{0.86f, 0.85f, 0.80f};
        const Vec3f stripe_col = (cargo_slot == 2u || cargo_slot == 0u)
            ? Vec3f{0.18f, 0.34f, 0.68f}
            : Vec3f{0.72f, 0.22f, 0.18f};
        const Vec3f van_roof{0.74f, 0.76f, 0.80f};
        // 2-step aerodynamic cab roof wind deflector + side gap fairings (x >= 74)
        AppendTaperedPrismZ(m, 173.0f, 190.0f, 86.0f, 174.0f, 86.0f, 132.0f, 74.0f, 72.0f, cab_col);
        AppendTaperedPrismZ(m, 190.0f, 200.0f, 86.0f, 132.0f, 86.0f, 102.0f, 72.0f, 68.0f, cab_col);
        for (float side : {-1.0f, 1.0f}) {
            AppendBox(m, {78.0f, side * 83.0f, 120.0f}, {10.0f, 6.0f, 92.0f}, cab_accent);
        }
        // Upper-front refrigeration / climate unit mounted on box front bulkhead (x = 62..74)
        AppendBox(m, {67.0f, 0.0f, 176.0f}, {12.0f, 96.0f, 34.0f}, van_roof);
        AppendBox(m, {73.2f, 0.0f, 176.0f}, {2.0f, 74.0f, 22.0f}, trim_col);
        // Full-height enclosed box van body + roof cap + longitudinal roof ribs
        AppendBox(m, {-76.0f, 0.0f, 130.0f}, {276.0f, 182.0f, 134.0f}, van_col);
        AppendBox(m, {-76.0f, 0.0f, 199.0f}, {278.0f, 184.0f, 8.0f}, van_roof);
        for (float ry : {-64.0f, 0.0f, 64.0f}) {
            AppendBox(m, {-76.0f, ry, 203.5f}, {268.0f, 8.0f, 2.5f}, rim_col);
        }
        // Aluminum corner extrusions + bottom rub rail + horizontal livery band + exterior stiffening ribs
        for (float side : {-1.0f, 1.0f}) {
            AppendBox(m, {60.0f, side * 90.0f, 130.0f}, {8.0f, 6.0f, 136.0f}, rim_col);
            AppendBox(m, {-212.0f, side * 90.0f, 130.0f}, {8.0f, 6.0f, 136.0f}, rim_col);
            AppendBox(m, {-76.0f, side * 91.5f, 66.0f}, {276.0f, 3.5f, 7.0f}, rim_col);
            // Upper rear red clearance marker lamps
            AppendBox(m, {-215.0f, side * 80.0f, 196.0f}, {4.0f, 10.0f, 6.0f}, taillight_col);
        }
        AppendBox(m, {-76.0f, 0.0f, 118.0f}, {278.0f, 184.0f, 20.0f}, stripe_col);
        for (float rx : {-186.0f, -112.0f, -38.0f, 34.0f}) {
            for (float side : {-1.0f, 1.0f}) {
                AppendBox(m, {rx, side * 91.5f, 130.0f}, {7.0f, 3.0f, 128.0f}, van_roof);
            }
        }
        // Rear double barn-door seam, vertical locking bars, 4 corner hinges, dock bumpers & pull-out step
        AppendBox(m, {-214.5f, 0.0f, 130.0f}, {3.0f, 4.0f, 126.0f}, trim_col);
        for (float by : {-28.0f, 28.0f}) {
            AppendBox(m, {-215.5f, by, 130.0f}, {4.0f, 4.0f, 116.0f}, chrome_col);
            AppendBox(m, {-216.5f, by, 96.0f}, {4.0f, 9.0f, 7.0f}, trim_col);
        }
        for (float side : {-1.0f, 1.0f}) {
            AppendBox(m, {-215.0f, side * 86.0f, 174.0f}, {5.0f, 9.0f, 8.0f}, trim_col);
            AppendBox(m, {-215.0f, side * 86.0f, 84.0f}, {5.0f, 9.0f, 8.0f}, trim_col);
            // Rubber dock bumpers at rear sill
            AppendBox(m, {-216.0f, side * 74.0f, 64.0f}, {8.0f, 14.0f, 12.0f}, dark_steel);
        }
        // Rear pull-out access step
        AppendBox(m, {-217.0f, 0.0f, 52.0f}, {12.0f, 54.0f, 4.0f}, rim_col);
    }

    return m;
}

namespace {

/// Convex hexahedron: p[0..3] is one quad ring and p[4..7] the matching ring on the
/// opposite end. Every face is oriented away from the centroid, so thin blades and
/// fittings stay front-facing regardless of their pitch or skew.
void AppendHexahedron(MeshData& mesh, const std::array<Vec3f, 8>& p, const Vec3f& color) {
    Vec3f centroid{0.0f, 0.0f, 0.0f};
    for (const Vec3f& v : p) {
        centroid = centroid + v;
    }
    centroid = centroid * 0.125f;
    static constexpr std::array<std::array<int, 4>, 6> kFaces = {{
        {{0, 1, 2, 3}}, {{4, 7, 6, 5}}, {{0, 1, 5, 4}},
        {{1, 2, 6, 5}}, {{2, 3, 7, 6}}, {{3, 0, 4, 7}},
    }};
    for (const auto& f : kFaces) {
        const Vec3f& a = p[static_cast<size_t>(f[0])];
        const Vec3f& b = p[static_cast<size_t>(f[1])];
        const Vec3f& c = p[static_cast<size_t>(f[2])];
        const Vec3f& d = p[static_cast<size_t>(f[3])];
        const Vec3f face_center = (a + b + c + d) * 0.25f;
        AppendOrientedHullQuad(mesh, a, b, c, d, face_center - centroid, color);
    }
}

/// Radial, tapered and pitched blades spinning about an axis parallel to +X (propeller
/// and turbofan rotors). Blade k starts at `phase + k * 2pi / count`.
void AppendRadialBlades(
    MeshData& mesh,
    const Vec3f& hub,
    int count,
    float phase,
    float root_radius,
    float tip_radius,
    float root_half_width,
    float tip_half_width,
    float half_thickness,
    float pitch,
    const Vec3f& color) {
    for (int k = 0; k < count; ++k) {
        const float theta = phase + (2.0f * kPi) * static_cast<float>(k) / static_cast<float>(count);
        const Vec3f radial{0.0f, std::cos(theta), std::sin(theta)};
        const Vec3f tangent{0.0f, -std::sin(theta), std::cos(theta)};
        const auto point = [&](float radius, float width, float thickness) -> Vec3f {
            return hub + radial * radius + tangent * width + Vec3f{thickness + pitch * width, 0.0f, 0.0f};
        };
        AppendHexahedron(mesh, {{
            point(root_radius, -root_half_width, -half_thickness),
            point(root_radius, -root_half_width, half_thickness),
            point(root_radius, root_half_width, half_thickness),
            point(root_radius, root_half_width, -half_thickness),
            point(tip_radius, -tip_half_width, -half_thickness),
            point(tip_radius, -tip_half_width, half_thickness),
            point(tip_radius, tip_half_width, half_thickness),
            point(tip_radius, tip_half_width, -half_thickness),
        }}, color);
    }
}

}  // namespace

MeshData ProceduralModels::BuildShipMesh() {
    MeshData m;
    const Vec3f hull_lower{0.58f, 0.16f, 0.14f};
    const Vec3f waterline_col{0.91f, 0.91f, 0.87f};
    const Vec3f hull_upper{0.10f, 0.21f, 0.32f};
    const Vec3f bulwark_col{0.90f, 0.90f, 0.86f};
    const Vec3f main_deck{0.66f, 0.56f, 0.42f};
    const Vec3f fore_deck{0.44f, 0.47f, 0.49f};
    const Vec3f cabin{0.91f, 0.91f, 0.88f};
    const Vec3f cabin_trim{0.76f, 0.78f, 0.80f};
    const Vec3f glass{0.11f, 0.28f, 0.42f};
    const Vec3f steel_dark{0.22f, 0.25f, 0.28f};
    const Vec3f hatch_oxide{0.58f, 0.24f, 0.16f};
    const Vec3f funnel_red{0.80f, 0.16f, 0.12f};
    const Vec3f accent_gold{0.92f, 0.72f, 0.18f};
    const Vec3f lifeboat_orange{0.92f, 0.36f, 0.08f};
    const Vec3f cargo_blue{0.18f, 0.44f, 0.62f};
    const Vec3f cargo_ochre{0.78f, 0.55f, 0.20f};

    // Multi-station maritime hull from stern transom (-X) to flared, raked bow stem (+X).
    struct HullSection {
        Vec3f keel;
        Vec3f bilge;
        Vec3f water;
        Vec3f boot_top;
        Vec3f deck;
        Vec3f rail;
    };

    const std::array<HullSection, 10> stations = {{
        // Stern transom (-X)
        {{-292.0f, 24.0f, 42.0f}, {-292.0f, 42.0f, 52.0f}, {-292.0f, 46.0f, 58.0f},
         {-292.0f, 48.0f, 64.0f}, {-292.0f, 58.0f, 90.0f}, {-292.0f, 58.0f, 100.0f}},
        // Aft counter
        {{-248.0f, 46.0f, 30.0f}, {-248.0f, 66.0f, 44.0f}, {-248.0f, 70.0f, 58.0f},
         {-248.0f, 71.0f, 64.0f}, {-248.0f, 76.0f, 88.0f}, {-248.0f, 76.0f, 98.0f}},
        // Aft shoulder
        {{-180.0f, 64.0f, 28.0f}, {-180.0f, 80.0f, 42.0f}, {-180.0f, 82.0f, 58.0f},
         {-180.0f, 83.0f, 64.0f}, {-180.0f, 86.0f, 86.0f}, {-180.0f, 86.0f, 95.0f}},
        // Aft midbody
        {{-80.0f, 68.0f, 28.0f},  {-80.0f, 83.0f, 42.0f},  {-80.0f, 85.0f, 58.0f},
         {-80.0f, 86.0f, 64.0f},  {-80.0f, 88.0f, 84.0f},  {-80.0f, 88.0f, 93.0f}},
        // Forward midbody
        {{70.0f, 68.0f, 28.0f},   {70.0f, 83.0f, 42.0f},   {70.0f, 85.0f, 58.0f},
         {70.0f, 86.0f, 64.0f},   {70.0f, 88.0f, 84.0f},   {70.0f, 88.0f, 93.0f}},
        // Fore shoulder
        {{155.0f, 56.0f, 28.0f},  {155.0f, 73.0f, 42.0f},  {155.0f, 76.0f, 58.0f},
         {155.0f, 78.0f, 64.0f},  {155.0f, 83.0f, 87.0f},  {155.0f, 83.0f, 97.0f}},
        // Forecastle break (sheer lift + bow flare)
        {{220.0f, 36.0f, 30.0f},  {220.0f, 53.0f, 44.0f},  {220.0f, 56.0f, 58.0f},
         {220.0f, 59.0f, 64.0f},  {220.0f, 70.0f, 95.0f},  {220.0f, 70.0f, 108.0f}},
        // Flared bow cheeks
        {{275.0f, 14.0f, 36.0f},  {275.0f, 30.0f, 48.0f},  {275.0f, 32.0f, 59.0f},
         {275.0f, 36.0f, 65.0f},  {275.0f, 48.0f, 100.0f}, {275.0f, 48.0f, 113.0f}},
        // Fine bow entry
        {{320.0f, 3.0f, 48.0f},   {320.0f, 9.0f, 56.0f},   {320.0f, 10.0f, 62.0f},
         {320.0f, 13.0f, 68.0f},  {320.0f, 22.0f, 104.0f}, {320.0f, 22.0f, 117.0f}},
        // Raked bow stem (overhanging flare at deck and gunwale)
        {{326.0f, 0.0f, 50.0f},   {332.0f, 0.0f, 57.0f},   {337.0f, 0.0f, 62.0f},
         {340.0f, 0.0f, 68.0f},   {350.0f, 0.0f, 106.0f},  {354.0f, 0.0f, 119.0f}},
    }};

    auto mirror_y = [](const Vec3f& p, float side) -> Vec3f {
        return {p.x, p.y * side, p.z};
    };

    auto inset_y = [](const Vec3f& p, float side, float amount) -> Vec3f {
        const float mag = std::max(0.0f, p.y - amount);
        return {p.x, mag * side, p.z};
    };

    for (size_t s = 0; s + 1u < stations.size(); ++s) {
        const HullSection& a = stations[s];
        const HullSection& b = stations[s + 1u];
        const bool is_bow_tip = (s + 2u == stations.size());

        // Keel bottom plate (-Z)
        if (is_bow_tip) {
            AppendOrientedHullTri(m,
                mirror_y(a.keel, -1.0f), mirror_y(a.keel, 1.0f), b.keel,
                {0.0f, 0.0f, -1.0f}, hull_lower);
        } else {
            AppendOrientedHullQuad(m,
                mirror_y(a.keel, -1.0f), mirror_y(a.keel, 1.0f),
                mirror_y(b.keel, 1.0f), mirror_y(b.keel, -1.0f),
                {0.0f, 0.0f, -1.0f}, hull_lower);
        }

        // Conforming weather deck (+Z), forecastle transitions to anti-slip grey
        const Vec3f deck_col = (a.deck.x >= 219.0f) ? fore_deck : main_deck;
        if (is_bow_tip) {
            AppendOrientedHullTri(m,
                mirror_y(a.deck, -1.0f), mirror_y(a.deck, 1.0f), b.deck,
                {0.0f, 0.0f, 1.0f}, deck_col);
        } else {
            AppendOrientedHullQuad(m,
                mirror_y(a.deck, -1.0f), mirror_y(a.deck, 1.0f),
                mirror_y(b.deck, 1.0f), mirror_y(b.deck, -1.0f),
                {0.0f, 0.0f, 1.0f}, deck_col);
        }

        // Port and starboard hull strakes + raised bulwark wall and gunwale cap
        for (float side : {-1.0f, 1.0f}) {
            const Vec3f out_hint{is_bow_tip ? 0.35f : 0.0f, side, 0.0f};
            const Vec3f in_hint{0.0f, -side, 0.0f};
            AppendOrientedHullQuad(m,
                mirror_y(a.keel, side), mirror_y(b.keel, side),
                mirror_y(b.bilge, side), mirror_y(a.bilge, side),
                {0.0f, side, -0.35f}, hull_lower);
            AppendOrientedHullQuad(m,
                mirror_y(a.bilge, side), mirror_y(b.bilge, side),
                mirror_y(b.water, side), mirror_y(a.water, side),
                out_hint, hull_lower);
            AppendOrientedHullQuad(m,
                mirror_y(a.water, side), mirror_y(b.water, side),
                mirror_y(b.boot_top, side), mirror_y(a.boot_top, side),
                out_hint, waterline_col);
            AppendOrientedHullQuad(m,
                mirror_y(a.boot_top, side), mirror_y(b.boot_top, side),
                mirror_y(b.deck, side), mirror_y(a.deck, side),
                out_hint, hull_upper);

            // Outer bulwark, inner bulwark, and top gunwale cap
            const Vec3f a_rail_out = mirror_y(a.rail, side);
            const Vec3f b_rail_out = mirror_y(b.rail, side);
            const Vec3f a_rail_in = inset_y(a.rail, side, 5.5f);
            const Vec3f b_rail_in = inset_y(b.rail, side, 5.5f);
            const Vec3f a_deck_in = inset_y(a.deck, side, 5.5f);
            const Vec3f b_deck_in = inset_y(b.deck, side, 5.5f);

            AppendOrientedHullQuad(m,
                mirror_y(a.deck, side), mirror_y(b.deck, side),
                b_rail_out, a_rail_out, out_hint, bulwark_col);
            AppendOrientedHullQuad(m,
                a_deck_in, b_deck_in, b_rail_in, a_rail_in, in_hint, cabin_trim);
            if (is_bow_tip) {
                AppendOrientedHullTri(m, a_rail_out, b_rail_out, a_rail_in, {0.0f, 0.0f, 1.0f}, cabin_trim);
            } else {
                AppendOrientedHullQuad(m, a_rail_out, b_rail_out, b_rail_in, a_rail_in,
                    {0.0f, 0.0f, 1.0f}, cabin_trim);
            }
        }
    }

    // Closed stern transom (-X) and stern gunwale rail
    const HullSection& st = stations[0];
    const Vec3f stern_n{-1.0f, 0.0f, 0.0f};
    AppendOrientedHullQuad(m,
        mirror_y(st.keel, -1.0f), mirror_y(st.keel, 1.0f),
        mirror_y(st.bilge, 1.0f), mirror_y(st.bilge, -1.0f), stern_n, hull_lower);
    AppendOrientedHullQuad(m,
        mirror_y(st.bilge, -1.0f), mirror_y(st.bilge, 1.0f),
        mirror_y(st.water, 1.0f), mirror_y(st.water, -1.0f), stern_n, hull_lower);
    AppendOrientedHullQuad(m,
        mirror_y(st.water, -1.0f), mirror_y(st.water, 1.0f),
        mirror_y(st.boot_top, 1.0f), mirror_y(st.boot_top, -1.0f), stern_n, waterline_col);
    AppendOrientedHullQuad(m,
        mirror_y(st.boot_top, -1.0f), mirror_y(st.boot_top, 1.0f),
        mirror_y(st.deck, 1.0f), mirror_y(st.deck, -1.0f), stern_n, hull_upper);
    AppendOrientedHullQuad(m,
        mirror_y(st.deck, -1.0f), mirror_y(st.deck, 1.0f),
        mirror_y(st.rail, 1.0f), mirror_y(st.rail, -1.0f), stern_n, bulwark_col);
    AppendBox(m, {-288.5f, 0.0f, 95.0f}, {6.0f, 110.0f, 10.0f}, bulwark_col);

    // Forecastle deck equipment: 3D breakwater V-shield, foremast, windlass, bollards, bow anchors.
    for (float side : {-1.0f, 1.0f}) {
        const Vec3f f0{236.0f, side * 46.0f, 95.0f};
        const Vec3f f1{252.0f, 0.0f, 97.0f};
        const Vec3f f2{252.0f, 0.0f, 110.0f};
        const Vec3f f3{236.0f, side * 46.0f, 108.0f};
        const Vec3f b0 = f0 + Vec3f{-3.5f, 0.0f, 0.0f};
        const Vec3f b1 = f1 + Vec3f{-3.5f, 0.0f, 0.0f};
        const Vec3f b2 = f2 + Vec3f{-3.5f, 0.0f, 0.0f};
        const Vec3f b3 = f3 + Vec3f{-3.5f, 0.0f, 0.0f};
        AppendOrientedHullQuad(m, f0, f1, f2, f3, {1.0f, side * 0.4f, 0.0f}, cabin);
        AppendOrientedHullQuad(m, b0, b1, b2, b3, {-1.0f, -side * 0.4f, 0.0f}, cabin_trim);
        AppendOrientedHullQuad(m, f3, f2, b2, b3, {0.0f, 0.0f, 1.0f}, cabin_trim);
        // Bow anchor stowed against flared bow cheek
        AppendBox(m, {294.0f, side * 34.0f, 84.0f}, {16.0f, 8.0f, 18.0f}, steel_dark);
        // Mooring bollards (bow and stern)
        AppendCylinderZ(m, {298.0f, side * 20.0f, 101.0f}, 4.5f, 4.5f, 11.0f, 8, steel_dark);
        AppendCylinderZ(m, {-270.0f, side * 38.0f, 89.0f}, 4.5f, 4.5f, 11.0f, 8, steel_dark);
    }
    AppendCylinderY(m, {282.0f, 0.0f, 109.0f}, 8.5f, 34.0f, 10, steel_dark);
    AppendBox(m, {282.0f, -18.0f, 104.0f}, {16.0f, 6.0f, 14.0f}, steel_dark);
    AppendBox(m, {282.0f,  18.0f, 104.0f}, {16.0f, 6.0f, 14.0f}, steel_dark);
    AppendCylinderZ(m, {254.0f, 0.0f, 98.0f}, 5.0f, 2.6f, 108.0f, 8, cabin);
    AppendBox(m, {254.0f, 0.0f, 184.0f}, {5.0f, 40.0f, 4.0f}, cabin_trim);
    AppendCleanEllipsoid(m, {254.0f, 0.0f, 208.0f}, {4.5f, 4.5f, 4.5f}, 8, 6, accent_gold);

    // Midships twin cargo holds with coamings, ribbed steel hatch covers, and deck cargo.
    auto append_hatch = [&](float cx, float len_x, float wid_y, float base_z) {
        AppendBox(m, {cx, 0.0f, base_z + 8.0f}, {len_x, wid_y, 16.0f}, steel_dark);
        AppendBox(m, {cx, 0.0f, base_z + 19.0f}, {len_x + 4.0f, wid_y + 4.0f, 7.0f}, hatch_oxide);
        for (int r = -1; r <= 1; ++r) {
            AppendBox(m, {cx + static_cast<float>(r) * (len_x * 0.28f), 0.0f, base_z + 24.0f},
                {7.0f, wid_y + 2.0f, 4.0f}, steel_dark);
        }
    };
    append_hatch(-18.0f, 104.0f, 102.0f, 84.0f);
    append_hatch(134.0f, 106.0f, 94.0f, 86.0f);

    // Two cargo containers secured on the aft hatch cover.
    AppendBox(m, {-22.0f, -23.0f, 121.0f}, {74.0f, 34.0f, 26.0f}, cargo_blue);
    AppendBox(m, {-12.0f,  23.0f, 121.0f}, {64.0f, 34.0f, 26.0f}, cargo_ochre);

    // Midships cargo deck crane between the two holds.
    AppendCylinderZ(m, {58.0f, 0.0f, 84.0f}, 14.0f, 11.0f, 58.0f, 10, steel_dark);
    AppendBox(m, {54.0f, 0.0f, 152.0f}, {32.0f, 26.0f, 22.0f}, accent_gold);
    AppendBox(m, {67.0f, 10.0f, 153.0f}, {10.0f, 10.0f, 13.0f}, glass);
    {
        const size_t boom_start = m.positions.size();
        const Vec3f boom_pivot{62.0f, 0.0f, 154.0f};
        constexpr float boom_len = 110.0f;
        constexpr float boom_rad = 0.78f;
        AppendCylinderZ(m, boom_pivot, 6.5f, 3.8f, boom_len, 8, accent_gold);
        AppendBox(m, {boom_pivot.x, 0.0f, boom_pivot.z + boom_len}, {10.0f, 10.0f, 10.0f}, steel_dark);
        RotateMeshRangeAroundY(m, boom_start, boom_pivot, boom_rad);
        // Short hoist cable hanging vertically below the rotated boom tip
        const float tip_x = boom_pivot.x + std::sin(boom_rad) * boom_len;
        const float tip_z = boom_pivot.z + std::cos(boom_rad) * boom_len;
        AppendBox(m, {tip_x, 0.0f, tip_z - 22.0f}, {3.0f, 3.0f, 44.0f}, steel_dark);
    }

    // Aft stepped white superstructure, cabin portholes, lifeboats, bridge wings, radar mast, and raked funnel.
    AppendBox(m, {-166.0f, 0.0f, 112.0f}, {152.0f, 122.0f, 54.0f}, cabin);
    for (float side : {-1.0f, 1.0f}) {
        for (int w = 0; w < 4; ++w) {
            const float wx = -216.0f + static_cast<float>(w) * 34.0f;
            AppendBox(m, {wx, side * 62.0f, 118.0f}, {20.0f, 3.0f, 16.0f}, glass);
        }
    }
    AppendBox(m, {-156.0f, 0.0f, 156.0f}, {116.0f, 100.0f, 36.0f}, cabin);
    // Port and starboard lifeboats on davit brackets.
    for (float side : {-1.0f, 1.0f}) {
        AppendCleanEllipsoid(m, {-172.0f, side * 60.0f, 152.0f}, {26.0f, 9.5f, 9.5f}, 12, 8, lifeboat_orange);
        AppendBox(m, {-188.0f, side * 54.0f, 152.0f}, {5.0f, 14.0f, 6.0f}, steel_dark);
        AppendBox(m, {-156.0f, side * 54.0f, 152.0f}, {5.0f, 14.0f, 6.0f}, steel_dark);
    }

    // Navigation bridge wheelhouse with overhanging bridge wings and mullioned panoramic glazing.
    AppendBox(m, {-132.0f, 0.0f, 190.0f}, {58.0f, 92.0f, 32.0f}, cabin);
    AppendBox(m, {-126.0f, 0.0f, 181.0f}, {32.0f, 152.0f, 14.0f}, cabin);
    AppendBox(m, {-112.0f, 0.0f, 190.0f}, {6.0f, 150.0f, 12.0f}, cabin_trim);
    AppendBox(m, {-102.0f, 0.0f, 194.0f}, {6.0f, 84.0f, 14.0f}, glass);
    for (float my : {-24.0f, 0.0f, 24.0f}) {
        AppendBox(m, {-100.0f, my, 194.0f}, {4.0f, 4.0f, 15.0f}, cabin);
    }
    for (float side : {-1.0f, 1.0f}) {
        AppendBox(m, {-130.0f, side * 46.5f, 194.0f}, {46.0f, 3.0f, 14.0f}, glass);
    }
    AppendBox(m, {-130.0f, 0.0f, 209.0f}, {68.0f, 102.0f, 7.0f}, cabin);

    // Bridge radar & signal mast.
    AppendCylinderZ(m, {-134.0f, 0.0f, 212.0f}, 6.0f, 3.0f, 66.0f, 8, cabin);
    AppendBox(m, {-134.0f, 0.0f, 248.0f}, {6.0f, 54.0f, 4.0f}, cabin_trim);
    AppendBox(m, {-124.0f, 0.0f, 256.0f}, {8.0f, 42.0f, 6.0f}, cabin);
    AppendCleanEllipsoid(m, {-134.0f, 0.0f, 280.0f}, {4.5f, 4.5f, 4.5f}, 8, 6, accent_gold);

    // ---- Realism pass: bulbous bow, propulsion train, railings, navigation lights, deck fittings ----
    const Vec3f bronze{0.74f, 0.54f, 0.22f};
    const Vec3f nav_red{0.92f, 0.07f, 0.07f};
    const Vec3f nav_green{0.06f, 0.82f, 0.22f};
    const Vec3f ensign_red{0.72f, 0.10f, 0.14f};

    // Bulbous bow below the waterline, forward of the fine entry.
    AppendCleanEllipsoid(m, {308.0f, 0.0f, 44.0f}, {28.0f, 11.0f, 10.5f}, 16, 8, hull_lower);

    // Stern propulsion: shaft boss, bronze hub and four pitched blades, plus a hung rudder on a horn
    // that bridges from the transom so the appendages read as one connected stern frame.
    AppendCylinderX(m, {-296.0f, 0.0f, 46.0f}, 4.6f, 12.0f, 10, hull_lower);
    AppendCleanEllipsoid(m, {-306.0f, 0.0f, 46.0f}, {9.0f, 6.2f, 6.2f}, 10, 6, bronze);
    AppendRadialBlades(m, {-303.0f, 0.0f, 46.0f}, 4, 0.5f, 5.0f, 21.0f, 4.6f, 2.8f, 1.1f, 0.45f, bronze);
    AppendBox(m, {-304.0f, 0.0f, 78.0f}, {24.0f, 6.0f, 8.0f}, hull_lower);
    const AirfoilSection rudder_top{{-316.0f, 0.0f, 80.0f}, 26.0f, 8.0f, {0.0f, 1.0f, 0.0f}, false};
    const AirfoilSection rudder_bottom{{-314.0f, 0.0f, 26.0f}, 22.0f, 5.0f, {0.0f, 1.0f, 0.0f}, false};
    AppendSweptAirfoil(m, rudder_top, rudder_bottom, hull_lower, true, true);

    // Aft mooring winch with drum, and an ensign on a stern staff.
    AppendBox(m, {-266.0f, 0.0f, 96.0f}, {20.0f, 34.0f, 14.0f}, steel_dark);
    AppendCylinderY(m, {-266.0f, 0.0f, 109.0f}, 7.5f, 30.0f, 10, hatch_oxide);
    AppendCylinderZ(m, {-283.0f, 0.0f, 98.0f}, 1.8f, 1.2f, 50.0f, 6, cabin_trim);
    AppendBox(m, {-293.0f, 0.0f, 138.0f}, {20.0f, 1.6f, 12.0f}, ensign_red);
    AppendBox(m, {-293.0f, 0.0f, 138.0f}, {20.0f, 1.9f, 3.5f}, cabin);

    // Stanchion-and-rail guard rails (posts every ~17 cm, mid and top rails) on the wheelhouse roof
    // and along both sides of the second accommodation tier.
    const auto append_rail_run = [&](float ax, float ay, float bx, float by, float z, float height) {
        const float len = std::sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
        const int posts = std::max(1, static_cast<int>(std::ceil(len / 17.0f)));
        for (int i = 0; i < posts; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(posts);
            AppendBox(m, {ax + (bx - ax) * t, ay + (by - ay) * t, z + height * 0.5f},
                {1.8f, 1.8f, height}, cabin_trim);
        }
        const float cx = 0.5f * (ax + bx);
        const float cy = 0.5f * (ay + by);
        const float sx = std::abs(bx - ax) + 1.8f;
        const float sy = std::abs(by - ay) + 1.8f;
        AppendBox(m, {cx, cy, z + height}, {sx, sy, 1.6f}, cabin_trim);
        AppendBox(m, {cx, cy, z + height * 0.5f}, {sx, sy, 1.2f}, cabin_trim);
    };
    append_rail_run(-163.0f, -50.0f, -97.0f, -50.0f, 212.5f, 11.0f);
    append_rail_run(-97.0f, -50.0f, -97.0f, 50.0f, 212.5f, 11.0f);
    append_rail_run(-97.0f, 50.0f, -163.0f, 50.0f, 212.5f, 11.0f);
    append_rail_run(-163.0f, 50.0f, -163.0f, -50.0f, 212.5f, 11.0f);
    for (float side : {-1.0f, 1.0f}) {
        append_rail_run(-212.0f, side * 49.0f, -146.0f, side * 49.0f, 174.0f, 11.0f);
    }

    // Port (red) and starboard (green) sidelights on housings at the bridge wing ends.
    for (float side : {-1.0f, 1.0f}) {
        AppendBox(m, {-126.0f, side * 73.0f, 190.5f}, {8.0f, 7.0f, 5.0f}, steel_dark);
        AppendCleanEllipsoid(m, {-126.0f, side * 73.0f, 194.0f}, {3.4f, 3.4f, 3.2f}, 8, 5,
            (side < 0.0f) ? nav_red : nav_green);
    }
    // Roof radome and compass platform.
    AppendCleanEllipsoid(m, {-152.0f, 30.0f, 220.0f}, {7.0f, 7.0f, 7.5f}, 10, 6, cabin);
    AppendBox(m, {-152.0f, -30.0f, 215.0f}, {10.0f, 10.0f, 5.0f}, steel_dark);

    // Superstructure windows and a weathertight door on the forward faces.
    for (int w = -2; w <= 2; ++w) {
        AppendBox(m, {-97.0f, static_cast<float>(w) * 18.0f, 158.0f}, {3.0f, 12.0f, 12.0f}, glass);
    }
    for (float wy : {-38.0f, -22.0f, 22.0f, 38.0f}) {
        AppendBox(m, {-89.0f, wy, 118.0f}, {3.0f, 11.0f, 12.0f}, glass);
    }
    AppendBox(m, {-89.0f, 0.0f, 103.0f}, {3.0f, 14.0f, 26.0f}, steel_dark);

    // Lifebuoy rings on the second tier sides and a load-line disc on the hull side.
    for (float side : {-1.0f, 1.0f}) {
        AppendCylinderY(m, {-118.0f, side * 51.5f, 150.0f}, 6.5f, 3.0f, 12, lifeboat_orange);
        AppendCylinderY(m, {-118.0f, side * 52.0f, 150.0f}, 3.2f, 3.6f, 10, cabin);
        AppendCylinderY(m, {-120.0f, side * 86.5f, 74.0f}, 7.0f, 2.4f, 12, cabin);
    }

    // Mushroom cargo-hold ventilators on both sides, and deck pipe runs on pipe supports.
    for (float side : {-1.0f, 1.0f}) {
        AppendCylinderZ(m, {-58.0f, side * 72.0f, 84.0f}, 5.5f, 5.0f, 24.0f, 10, funnel_red);
        AppendCylinderZ(m, {-58.0f, side * 72.0f, 108.0f}, 6.0f, 11.0f, 8.0f, 10, funnel_red);
        AppendCylinderX(m, {35.0f, side * 72.0f, 89.0f}, 2.8f, 230.0f, 8, steel_dark);
        for (int s = 0; s < 6; ++s) {
            AppendBox(m, {-70.0f + static_cast<float>(s) * 42.0f, side * 72.0f, 85.5f}, {4.0f, 5.0f, 7.0f}, steel_dark);
        }
    }

    // Raked maritime funnel aft of the bridge.
    AppendBox(m, {-196.0f, 0.0f, 174.0f}, {38.0f, 36.0f, 16.0f}, cabin);
    {
        const size_t funnel_start = m.positions.size();
        const Vec3f funnel_pivot{-196.0f, 0.0f, 174.0f};
        AppendCylinderZ(m, funnel_pivot, 19.0f, 15.0f, 42.0f, 12, funnel_red);
        AppendCylinderZ(m, {-196.0f, 0.0f, 206.0f}, 16.5f, 15.5f, 12.0f, 12, accent_gold);
        AppendCylinderZ(m, {-196.0f, 0.0f, 218.0f}, 15.5f, 13.5f, 18.0f, 12, steel_dark);
        AppendCylinderZ(m, {-196.0f, -5.0f, 232.0f}, 3.5f, 3.5f, 12.0f, 8, steel_dark);
        AppendCylinderZ(m, {-196.0f,  5.0f, 232.0f}, 3.5f, 3.5f, 12.0f, 8, steel_dark);
        RotateMeshRangeAroundY(m, funnel_start, funnel_pivot, -0.16f);
    }

    return m;
}

MeshData ProceduralModels::BuildAircraftMesh() {
    MeshData m;
    const Vec3f fuselage_top{0.92f, 0.93f, 0.95f};
    const Vec3f fuselage_belly{0.68f, 0.71f, 0.75f};
    const Vec3f wing_col{0.78f, 0.80f, 0.84f};
    const Vec3f glass{0.08f, 0.19f, 0.32f};
    const Vec3f accent{0.80f, 0.14f, 0.12f};
    const Vec3f metal_bright{0.84f, 0.86f, 0.90f};
    const Vec3f metal_dark{0.24f, 0.26f, 0.30f};
    const Vec3f intake_dark{0.11f, 0.13f, 0.16f};

    // Smooth tapered fuselage along +X: upswept tail cone, oval cabin barrel,
    // contoured cockpit brow, and rounded radome nose.
    const std::vector<LoftRingX> fuselage_rings = {
        {-335.0f, 0.0f, 148.0f,  0.0f,  0.0f,  0.0f},
        {-316.0f, 0.0f, 147.0f,  8.5f,  9.5f,  8.0f},
        {-264.0f, 0.0f, 142.0f, 20.0f, 23.0f, 18.0f},
        {-202.0f, 0.0f, 133.0f, 31.0f, 35.0f, 29.0f},
        {-138.0f, 0.0f, 125.0f, 39.0f, 43.0f, 38.0f},
        { -20.0f, 0.0f, 124.0f, 40.0f, 44.0f, 40.0f},
        {  95.0f, 0.0f, 124.0f, 40.0f, 44.0f, 40.0f},
        { 198.0f, 0.0f, 124.0f, 40.0f, 44.0f, 40.0f},
        { 236.0f, 0.0f, 122.0f, 38.0f, 42.0f, 38.0f},
        { 266.0f, 0.0f, 119.0f, 33.0f, 34.0f, 34.0f},
        { 298.0f, 0.0f, 116.0f, 24.5f, 23.5f, 25.0f},
        { 322.0f, 0.0f, 114.0f, 15.0f, 14.0f, 15.0f},
        { 338.0f, 0.0f, 113.0f,  7.0f,  6.5f,  7.0f},
        { 346.0f, 0.0f, 113.0f,  0.0f,  0.0f,  0.0f},
    };

    AppendEllipticalLoftX(m, fuselage_rings, 20, [&](size_t /*s*/, float mid_angle, const Vec3f& mid) {
        if (mid.x > 316.0f) {
            return metal_dark;  // Weather radar nose cap
        }
        if (mid.x < -312.0f) {
            return metal_dark;  // Tail APU exhaust cone
        }
        const float sa = std::sin(mid_angle);
        if (sa >= -0.32f && sa <= 0.02f && mid.x > -288.0f && mid.x < 292.0f) {
            return accent;  // Classic airline cheatline stripe
        }
        if (sa < -0.32f) {
            return fuselage_belly;
        }
        return fuselage_top;
    });

    // Wing-body belly fairing smoothly blending swept wing roots into the fuselage.
    AppendCleanEllipsoid(m, {10.0f, 0.0f, 94.0f}, {118.0f, 44.0f, 18.0f}, 16, 8, fuselage_belly);

    // Flush, wrap-around multi-pane cockpit windshield conforming to the cockpit brow.
    const LoftRingX& brow_aft = fuselage_rings[8];   // x = 236
    const LoftRingX& brow_fwd = fuselage_rings[9];   // x = 266
    struct AngleSpan {
        float a0;
        float a1;
    };
    const std::array<AngleSpan, 4> cockpit_panes = {{
        {0.58f, 1.00f},   // Starboard side flight-deck window
        {1.06f, 1.50f},   // Starboard front windshield
        {1.64f, 2.08f},   // Port front windshield
        {2.14f, 2.56f},   // Port side flight-deck window
    }};
    for (const AngleSpan& span : cockpit_panes) {
        const float a0 = span.a0;
        const float a1 = span.a1;
        const auto pane_pt = [&](const LoftRingX& r, float a) -> Vec3f {
            const Vec3f p = EvalLoftRingPoint(r, a);
            const Vec3f out = Vec3f{0.25f, p.y - r.center_y, p.z - r.center_z}.Normalized();
            return p + out * 1.8f;
        };
        const Vec3f p00 = pane_pt(brow_aft, a0);
        const Vec3f p10 = pane_pt(brow_fwd, a0);
        const Vec3f p11 = pane_pt(brow_fwd, a1);
        const Vec3f p01 = pane_pt(brow_aft, a1);
        const Vec3f out_hint = Vec3f{0.35f, std::cos(0.5f * (a0 + a1)), std::sin(0.5f * (a0 + a1))};
        AppendOrientedHullQuad(m, p00, p10, p11, p01, out_hint, glass);
    }

    // Crisp passenger cabin window row along both sides above the cheatline.
    for (int w = 0; w < 13; ++w) {
        const float wx = -112.0f + static_cast<float>(w) * 24.0f;
        for (float side : {-1.0f, 1.0f}) {
            AppendBox(m, {wx, side * 39.2f, 134.0f}, {11.0f, 3.0f, 12.0f}, glass);
        }
    }

    // Conforming passenger doors, pitot probes, antennas, and anti-collision beacons.
    const Vec3f beacon_red{0.95f, 0.08f, 0.06f};
    const Vec3f door_frame{0.50f, 0.53f, 0.58f};
    const auto fuselage_surface = [&](float x, float angle, float lift) -> Vec3f {
        size_t ring = 0u;
        while (ring + 2u < fuselage_rings.size() && x > fuselage_rings[ring + 1u].x) {
            ++ring;
        }
        const LoftRingX& r0 = fuselage_rings[ring];
        const LoftRingX& r1 = fuselage_rings[ring + 1u];
        const float t = std::clamp((x - r0.x) / (r1.x - r0.x), 0.0f, 1.0f);
        const Vec3f p0 = EvalLoftRingPoint(r0, angle);
        const Vec3f p1 = EvalLoftRingPoint(r1, angle);
        Vec3f p = p0 + (p1 - p0) * t;
        p.x = x;
        const float ry = std::max(1.0f, r0.radius_y + (r1.radius_y - r0.radius_y) * t);
        const float ca = std::cos(angle);
        const float sa = std::sin(angle);
        const float rz = std::max(1.0f, (sa >= 0.0f)
            ? r0.radius_z_top + (r1.radius_z_top - r0.radius_z_top) * t
            : r0.radius_z_bot + (r1.radius_z_bot - r0.radius_z_bot) * t);
        return p + Vec3f{0.0f, ca / ry, sa / rz}.Normalized() * lift;
    };
    const auto append_conformal_panel = [&](float x0, float x1, float a0, float a1, float lift, const Vec3f& col) {
        constexpr int kStrips = 4;
        for (int s = 0; s < kStrips; ++s) {
            const float s0 = a0 + (a1 - a0) * static_cast<float>(s) / static_cast<float>(kStrips);
            const float s1 = a0 + (a1 - a0) * static_cast<float>(s + 1) / static_cast<float>(kStrips);
            const float mid = 0.5f * (s0 + s1);
            AppendOrientedHullQuad(m,
                fuselage_surface(x0, s0, lift), fuselage_surface(x1, s0, lift),
                fuselage_surface(x1, s1, lift), fuselage_surface(x0, s1, lift),
                Vec3f{0.0f, std::cos(mid), std::sin(mid)}, col);
        }
    };
    for (float door_x : {202.0f, -160.0f}) {
        for (float side : {-1.0f, 1.0f}) {
            const float base = (side > 0.0f) ? 0.0f : kPi;
            append_conformal_panel(door_x - 11.0f, door_x + 11.0f, base - 0.46f, base + 0.46f, 1.1f, door_frame);
            append_conformal_panel(door_x - 9.4f, door_x + 9.4f, base - 0.40f, base + 0.40f, 1.7f, fuselage_top);
            append_conformal_panel(door_x - 3.5f, door_x + 3.5f,
                base + side * 0.12f - 0.08f, base + side * 0.12f + 0.08f, 2.3f, glass);
        }
    }
    for (float side : {-1.0f, 1.0f}) {
        AppendCylinderX(m, {278.0f, side * 30.5f, 118.0f}, 1.4f, 16.0f, 6, metal_bright);
    }
    AppendBox(m, {118.0f, 0.0f, 172.0f}, {12.0f, 2.0f, 16.0f}, fuselage_top);
    AppendBox(m, {-60.0f, 0.0f, 170.0f}, {9.0f, 2.0f, 12.0f}, fuselage_top);
    AppendBox(m, {150.0f, 0.0f, 78.0f}, {10.0f, 2.0f, 14.0f}, fuselage_belly);
    AppendCleanEllipsoid(m, {20.0f, 0.0f, 164.0f}, {7.0f, 5.0f, 3.2f}, 8, 5, beacon_red);
    AppendCleanEllipsoid(m, {-96.0f, 0.0f, 85.0f}, {7.0f, 5.0f, 3.2f}, 8, 5, beacon_red);

    // Swept, tapered, cambered main wings with dihedral, upturned winglets,
    // underwing flap-track fairings, and twin sculpted turbofan nacelles on swept pylons.
    for (float side : {-1.0f, 1.0f}) {
        const AirfoilSection wing_root{{112.0f, side * 32.0f, 102.0f}, 186.0f, 24.0f, {0.0f, 0.0f, 1.0f}, true};
        const AirfoilSection wing_mid{{36.0f, side * 205.0f, 114.0f}, 122.0f, 16.0f, {0.0f, 0.0f, 1.0f}, true};
        const AirfoilSection wing_tip{{-98.0f, side * 484.0f, 134.0f}, 52.0f, 9.0f, {0.0f, 0.0f, 1.0f}, true};
        AppendSweptAirfoil(m, wing_root, wing_mid, wing_col, true, false);
        AppendSweptAirfoil(m, wing_mid, wing_tip, wing_col, false, true);

        // Blended upturned winglet in airline livery accent.
        const Vec3f winglet_n = Vec3f{0.0f, -side * 0.94f, 0.34f}.Normalized();
        const AirfoilSection wl_base{{-100.0f, side * 484.0f, 134.0f}, 46.0f, 7.0f, winglet_n, false};
        const AirfoilSection wl_top{{-124.0f, side * 504.0f, 186.0f}, 22.0f, 4.0f, winglet_n, false};
        AppendSweptAirfoil(m, wl_base, wl_top, accent, true, true);

        // Navigation wingtip light (red port -Y, green starboard +Y).
        const Vec3f nav_col = (side < 0.0f) ? Vec3f{0.94f, 0.16f, 0.14f} : Vec3f{0.16f, 0.88f, 0.28f};
        AppendCleanEllipsoid(m, {-96.0f, side * 487.0f, 135.0f}, {4.5f, 4.0f, 4.0f}, 8, 6, nav_col);

        // Underwing flap-track canoe fairings.
        AppendCleanEllipsoid(m, {-76.0f, side * 124.0f, 102.0f}, {26.0f, 5.5f, 5.5f}, 10, 6, fuselage_belly);
        AppendCleanEllipsoid(m, {-104.0f, side * 265.0f, 112.0f}, {22.0f, 4.8f, 4.8f}, 10, 6, fuselage_belly);
        AppendCleanEllipsoid(m, {-132.0f, side * 375.0f, 121.0f}, {18.0f, 4.2f, 4.2f}, 8, 6, fuselage_belly);

        // Swept engine mounting pylon bridging nacelle up into wing underside.
        const float eng_y = side * 195.0f;
        const AirfoilSection pylon_bot{{90.0f, eng_y, 96.0f}, 106.0f, 10.0f, {0.0f, 1.0f, 0.0f}, false};
        const AirfoilSection pylon_top{{46.0f, eng_y, 116.0f}, 112.0f, 12.0f, {0.0f, 1.0f, 0.0f}, false};
        AppendSweptAirfoil(m, pylon_bot, pylon_top, fuselage_belly, true, true);

        // Watertight sculpted underwing turbofan nacelle (exhaust -> cowling -> silver intake lip -> recessed fan + spinner).
        const float eng_z = 78.0f;
        const std::vector<LoftRingX> nacelle_rings = {
            {-34.0f, eng_y, eng_z,  0.0f,  0.0f,  0.0f},  // Exhaust plug apex
            {-18.0f, eng_y, eng_z,  9.0f,  9.0f,  9.0f},  // Exhaust plug base
            {-14.0f, eng_y, eng_z, 15.0f, 15.0f, 15.0f},  // Core nozzle exit
            { 12.0f, eng_y, eng_z, 19.0f, 19.0f, 19.0f},  // Core nozzle root
            { 14.0f, eng_y, eng_z, 23.0f, 23.0f, 23.0f},  // Bypass cowl aft
            { 62.0f, eng_y, eng_z, 27.0f, 27.0f, 27.0f},  // Bypass cowl mid
            {108.0f, eng_y, eng_z, 26.0f, 26.0f, 26.0f},  // Bypass cowl forward
            {122.0f, eng_y, eng_z, 24.0f, 24.0f, 24.0f},  // Intake lip outer
            {126.0f, eng_y, eng_z, 21.0f, 21.0f, 21.0f},  // Intake lip crest
            {122.0f, eng_y, eng_z, 18.0f, 18.0f, 18.0f},  // Intake lip inner
            {108.0f, eng_y, eng_z, 18.0f, 18.0f, 18.0f},  // Inner intake barrel
            {108.0f, eng_y, eng_z,  6.5f,  6.5f,  6.5f},  // Recessed fan face
            {118.0f, eng_y, eng_z,  0.0f,  0.0f,  0.0f},  // Spinner cone apex
        };

        AppendEllipticalLoftX(m, nacelle_rings, 16, [&](size_t s, float /*angle*/, const Vec3f& /*mid*/) {
            if (s <= 2u) {
                return metal_dark;    // Core exhaust nozzle & plug
            }
            if (s <= 5u) {
                return fuselage_top;  // Main painted nacelle cowling
            }
            if (s <= 8u) {
                return metal_bright;  // Polished metallic intake lip
            }
            if (s <= 10u) {
                return intake_dark;   // Recessed inner duct & dark fan blades
            }
            return metal_bright;      // Central intake spinner cone
        });

        // Fourteen pitched, tapered turbofan blades on the recessed fan face.
        AppendRadialBlades(m, {109.0f, eng_y, eng_z}, 14, 0.0f, 7.0f, 17.5f, 2.4f, 4.6f, 0.9f, 0.4f,
            {0.35f, 0.37f, 0.41f});

        // Swept horizontal tailplane (elevator).
        const AirfoilSection hstab_root{{-216.0f, side * 12.0f, 144.0f}, 96.0f, 12.0f, {0.0f, 0.0f, 1.0f}, false};
        const AirfoilSection hstab_tip{{-300.0f, side * 184.0f, 155.0f}, 42.0f, 7.0f, {0.0f, 0.0f, 1.0f}, false};
        AppendSweptAirfoil(m, hstab_root, hstab_tip, wing_col, true, true);
    }

    // Tricycle landing gear: twin-wheel steerable nose leg with taxi light and gear doors, and
    // four-wheel main bogies on oleo struts with drag stays. Tire contact patches sit on local Z = 0.
    const Vec3f tire_black{0.07f, 0.07f, 0.08f};
    const Vec3f wheel_hub{0.62f, 0.64f, 0.68f};
    const auto append_gear_wheel = [&](const Vec3f& center, float radius, float width) {
        AppendCylinderY(m, center, radius, width, 16, tire_black);
        AppendCylinderY(m, center, radius * 0.55f, width + 2.0f, 10, wheel_hub);
    };
    {
        constexpr float nose_x = 214.0f;
        for (float side : {-1.0f, 1.0f}) {
            append_gear_wheel({nose_x, side * 9.0f, 15.0f}, 15.0f, 9.0f);
            AppendBox(m, {nose_x, side * 15.5f, 34.0f}, {4.0f, 3.0f, 38.0f}, metal_bright);
            AppendBox(m, {nose_x + 2.0f, side * 15.0f, 70.0f}, {26.0f, 2.5f, 22.0f}, door_frame);
        }
        AppendCylinderY(m, {nose_x, 0.0f, 15.0f}, 2.4f, 34.0f, 8, metal_dark);
        AppendBox(m, {nose_x, 0.0f, 52.0f}, {8.0f, 34.0f, 4.0f}, metal_bright);
        AppendCylinderZ(m, {nose_x, 0.0f, 50.0f}, 3.0f, 3.0f, 14.0f, 8, metal_dark);
        AppendCylinderZ(m, {nose_x, 0.0f, 54.0f}, 5.2f, 5.2f, 33.0f, 10, metal_bright);
        AppendBox(m, {nose_x + 5.0f, 0.0f, 66.0f}, {4.0f, 6.0f, 5.0f}, {1.0f, 0.97f, 0.78f});
    }
    for (float side : {-1.0f, 1.0f}) {
        constexpr float gear_x = 30.0f;
        const float gear_y = side * 78.0f;
        for (float axle_x : {gear_x - 22.0f, gear_x + 22.0f}) {
            for (float wheel_dy : {-12.0f, 12.0f}) {
                append_gear_wheel({axle_x, gear_y + wheel_dy, 19.0f}, 19.0f, 11.0f);
            }
            AppendCylinderY(m, {axle_x, gear_y, 19.0f}, 2.6f, 36.0f, 8, metal_dark);
        }
        AppendBox(m, {gear_x, gear_y, 23.0f}, {50.0f, 7.0f, 6.0f}, metal_dark);
        AppendCylinderZ(m, {gear_x, gear_y, 24.0f}, 4.2f, 4.2f, 38.0f, 10, metal_bright);
        AppendCylinderZ(m, {gear_x, gear_y, 60.0f}, 6.2f, 6.2f, 42.0f, 10, metal_dark);
        const size_t stay_start = m.positions.size();
        const Vec3f stay_pivot{gear_x, gear_y, 56.0f};
        AppendCylinderZ(m, stay_pivot, 2.2f, 2.2f, 48.0f, 8, metal_dark);
        RotateMeshRangeAroundY(m, stay_start, stay_pivot, 0.7f);
    }

    // Swept vertical tail fin (stabilizer + rudder) with dorsal fillet and livery stripe.
    const AirfoilSection vfin_root{{-162.0f, 0.0f, 150.0f}, 156.0f, 18.0f, {0.0f, 1.0f, 0.0f}, false};
    const AirfoilSection vfin_mid{{-222.0f, 0.0f, 206.0f}, 108.0f, 13.0f, {0.0f, 1.0f, 0.0f}, false};
    const AirfoilSection vfin_stripe{{-236.0f, 0.0f, 222.0f}, 94.0f, 11.5f, {0.0f, 1.0f, 0.0f}, false};
    const AirfoilSection vfin_tip{{-268.0f, 0.0f, 266.0f}, 62.0f, 9.0f, {0.0f, 1.0f, 0.0f}, false};
    AppendSweptAirfoil(m, vfin_root, vfin_mid, accent, true, false);
    AppendSweptAirfoil(m, vfin_mid, vfin_stripe, fuselage_top, false, false);
    AppendSweptAirfoil(m, vfin_stripe, vfin_tip, accent, false, true);

    return m;
}

MeshData ProceduralModels::BuildRoadDepotMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;

    const Vec3f concrete_col{0.66f, 0.67f, 0.64f};
    const Vec3f curb_col{0.76f, 0.76f, 0.72f};
    const Vec3f asphalt_col{0.28f, 0.30f, 0.33f};
    const Vec3f stripe_col{0.88f, 0.74f, 0.18f};
    const Vec3f pit_col{0.16f, 0.18f, 0.21f};
    const Vec3f plinth_col{0.52f, 0.53f, 0.50f};
    const Vec3f wall_col{0.36f, 0.47f, 0.61f};
    const Vec3f pilaster_col{0.30f, 0.38f, 0.50f};
    const Vec3f steel_col{0.21f, 0.24f, 0.28f};
    const Vec3f shutter_col{0.44f, 0.48f, 0.52f};
    const Vec3f roof_col{0.74f, 0.27f, 0.21f};
    const Vec3f roof_trim_col{0.56f, 0.22f, 0.18f};
    const Vec3f glass_col{0.48f, 0.68f, 0.84f};
    const Vec3f lamp_col{0.96f, 0.92f, 0.74f};
    const Vec3f tank_col{0.68f, 0.68f, 0.65f};
    const Vec3f pump_col{0.76f, 0.24f, 0.18f};

    // Ground slab + asphalt driveway apron extending along +X to meet the adjacent road curb.
    // Keep surface top strictly <= 20 cm to match baseline ground level.
    AppendBox(surface, {-20.0f, 0.0f, 8.0f}, {720.0f, 520.0f, 16.0f}, concrete_col);
    AppendBox(surface, {545.0f, 0.0f, 9.5f}, {510.0f, 320.0f, 19.0f}, asphalt_col);
    // Concrete driveway curbs and painted yellow entry guide stripes flush at Z=20 cm.
    AppendBox(surface, {565.0f, -156.0f, 18.0f}, {450.0f, 12.0f, 4.0f}, curb_col);
    AppendBox(surface, {565.0f,  156.0f, 18.0f}, {450.0f, 12.0f, 4.0f}, curb_col);
    AppendBox(surface, {550.0f, -124.0f, 19.5f}, {420.0f, 8.0f, 1.0f}, stripe_col);
    AppendBox(surface, {550.0f,  124.0f, 19.5f}, {420.0f, 8.0f, 1.0f}, stripe_col);
    // Interior workshop floor slab & inspection pit bay markings.
    AppendBox(surface, {10.0f, 0.0f, 17.5f}, {560.0f, 324.0f, 3.0f}, {0.56f, 0.57f, 0.55f});
    AppendBox(surface, {-30.0f, 0.0f, 19.5f}, {300.0f, 84.0f, 1.0f}, pit_col);
    AppendBox(surface, {-30.0f, -46.0f, 19.5f}, {308.0f, 6.0f, 1.0f}, stripe_col);
    AppendBox(surface, {-30.0f,  46.0f, 19.5f}, {308.0f, 6.0f, 1.0f}, stripe_col);

    // Lower concrete masonry plinth around side and rear walls (clear interior Y in [-166, +166]).
    AppendBox(m, {0.0f, -190.0f, 51.0f}, {628.0f, 52.0f, 70.0f}, plinth_col);
    AppendBox(m, {0.0f,  190.0f, 51.0f}, {628.0f, 52.0f, 70.0f}, plinth_col);
    AppendBox(m, {-286.0f, 0.0f, 51.0f}, {52.0f, 340.0f, 70.0f}, plinth_col);

    // Main garage/workshop walls above plinth.
    AppendBox(m, {0.0f, -190.0f, 176.0f}, {620.0f, 48.0f, 180.0f}, wall_col);
    AppendBox(m, {0.0f,  190.0f, 176.0f}, {620.0f, 48.0f, 180.0f}, wall_col);
    AppendBox(m, {-286.0f, 0.0f, 176.0f}, {48.0f, 336.0f, 180.0f}, wall_col);

    // Exterior structural pilasters along side and rear walls.
    for (float px : {-292.0f, -98.0f, 98.0f, 292.0f}) {
        AppendBox(m, {px, -217.0f, 141.0f}, {22.0f, 10.0f, 250.0f}, pilaster_col);
        AppendBox(m, {px,  217.0f, 141.0f}, {22.0f, 10.0f, 250.0f}, pilaster_col);
    }
    for (float py : {-130.0f, 0.0f, 130.0f}) {
        AppendBox(m, {-313.0f, py, 141.0f}, {10.0f, 22.0f, 250.0f}, pilaster_col);
    }

    // Framed industrial workshop windows on both side walls (2 per side).
    for (float sy : {-1.0f, 1.0f}) {
        for (float wx : {-195.0f, 0.0f}) {
            const float wy_outer = sy * 216.0f;
            AppendBox(m, {wx, wy_outer, 178.0f}, {114.0f, 8.0f, 74.0f}, steel_col);
            AppendBox(m, {wx, wy_outer + sy * 2.0f, 178.0f}, {100.0f, 6.0f, 60.0f}, glass_col);
            AppendBox(m, {wx, wy_outer + sy * 4.0f, 178.0f}, {6.0f, 5.0f, 62.0f}, steel_col);
            AppendBox(m, {wx, wy_outer + sy * 3.0f, 139.0f}, {122.0f, 12.0f, 8.0f}, plinth_col);
        }
    }

    // Personnel service door on +Y side near the front bay.
    AppendBox(m, {195.0f, 216.0f, 108.0f}, {66.0f, 8.0f, 184.0f}, steel_col);
    AppendBox(m, {195.0f, 218.0f, 108.0f}, {54.0f, 6.0f, 172.0f}, {0.34f, 0.37f, 0.40f});
    AppendBox(m, {195.0f, 220.0f, 154.0f}, {32.0f, 4.0f, 34.0f}, glass_col);
    AppendBox(m, {195.0f, 228.0f, 206.0f}, {78.0f, 26.0f, 8.0f}, steel_col);

    // Front +X facade with REAL OPEN GARAGE DOOR APERTURE (clear Y in [-138, +138], Z in [20, 238]).
    // Flanking front corner piers.
    AppendBox(m, {295.0f, -178.0f, 141.0f}, {38.0f, 72.0f, 250.0f}, wall_col);
    AppendBox(m, {295.0f,  178.0f, 141.0f}, {38.0f, 72.0f, 250.0f}, wall_col);
    // Heavy steel door jambs framing the open bay.
    AppendBox(m, {296.0f, -143.0f, 130.0f}, {44.0f, 10.0f, 228.0f}, steel_col);
    AppendBox(m, {296.0f,  143.0f, 130.0f}, {44.0f, 10.0f, 228.0f}, steel_col);
    // Steel header lintel + high-visibility clearance bar above Z=238 cm.
    AppendBox(m, {298.0f, 0.0f, 255.0f}, {48.0f, 356.0f, 30.0f}, steel_col);
    AppendBox(m, {322.0f, 0.0f, 244.0f}, {4.0f, 296.0f, 10.0f}, stripe_col);
    // Partially raised sectional shutter tucked at top of the aperture (Z >= 238 cm).
    AppendBox(m, {286.0f, 0.0f, 249.0f}, {16.0f, 274.0f, 22.0f}, shutter_col);
    // Overhead entrance awning & work lamp above the lintel.
    AppendBox(m, {342.0f, 0.0f, 271.0f}, {56.0f, 340.0f, 10.0f}, steel_col);
    AppendBox(m, {338.0f, 0.0f, 263.0f}, {16.0f, 110.0f, 6.0f}, lamp_col);
    // Safety bumper bollards flanking the driveway entrance (outside clear lane |Y| <= 138).
    AppendCylinderZ(m, {334.0f, -156.0f, 16.0f}, 10.0f, 10.0f, 82.0f, 8, stripe_col);
    AppendCylinderZ(m, {334.0f,  156.0f, 16.0f}, 10.0f, 10.0f, 82.0f, 8, stripe_col);
    AppendCylinderZ(m, {334.0f, -156.0f, 98.0f}, 11.0f, 9.0f, 10.0f, 8, steel_col);
    AppendCylinderZ(m, {334.0f,  156.0f, 98.0f}, 11.0f, 9.0f, 10.0f, 8, steel_col);

    // Pitched workshop roof + ridge cap + gable fascia trim.
    AppendPitchedRoof(m, {0.0f, 0.0f, 266.0f}, 660.0f, 468.0f, 118.0f, roof_col);
    AppendBox(m, {0.0f, 0.0f, 385.0f}, {666.0f, 24.0f, 12.0f}, roof_trim_col);
    // Eaves gutters along both roof sides.
    AppendBox(m, {0.0f, -234.0f, 264.0f}, {664.0f, 12.0f, 10.0f}, steel_col);
    AppendBox(m, {0.0f,  234.0f, 264.0f}, {664.0f, 12.0f, 10.0f}, steel_col);

    // Clerestory roof monitor / skylight straddling the central ridge.
    AppendBox(m, {-10.0f, 0.0f, 376.0f}, {260.0f, 120.0f, 44.0f}, steel_col);
    AppendBox(m, {-10.0f, -61.0f, 380.0f}, {236.0f, 4.0f, 24.0f}, glass_col);
    AppendBox(m, {-10.0f,  61.0f, 380.0f}, {236.0f, 4.0f, 24.0f}, glass_col);
    AppendPitchedRoof(m, {-10.0f, 0.0f, 398.0f}, 276.0f, 138.0f, 26.0f, roof_trim_col);

    // Workshop exhaust chimney stack with rain cap.
    AppendCylinderZ(m, {-215.0f, -110.0f, 318.0f}, 14.0f, 12.0f, 118.0f, 8, steel_col);
    AppendCylinderZ(m, {-215.0f, -110.0f, 436.0f}, 22.0f, 6.0f, 14.0f, 8, steel_col);

    // Exterior service yard details on -Y side (within concrete pad Y in [-260, -214]).
    // Fuel/oil storage tank on steel cradles + service pump cabinet.
    AppendBox(m, {-142.0f, -234.0f, 34.0f}, {12.0f, 34.0f, 36.0f}, steel_col);
    AppendBox(m, { -78.0f, -234.0f, 34.0f}, {12.0f, 34.0f, 36.0f}, steel_col);
    AppendCylinderX(m, {-110.0f, -234.0f, 68.0f}, 22.0f, 108.0f, 10, tank_col);
    AppendBox(m, {55.0f, -234.0f, 70.0f}, {44.0f, 32.0f, 108.0f}, pump_col);
    AppendBox(m, {55.0f, -251.0f, 96.0f}, {28.0f, 4.0f, 24.0f}, lamp_col);
    AppendBox(m, {-235.0f, -234.0f, 52.0f}, {56.0f, 34.0f, 72.0f}, steel_col);

    return m;
}

MeshData ProceduralModels::BuildHQMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;
    AppendBox(surface, {0.0f, 0.0f, 30.0f}, {1200.0f, 1200.0f, 60.0f}, {0.68f, 0.67f, 0.63f});
    AppendBox(m, {0.0f, 0.0f, 280.0f}, {720.0f, 720.0f, 480.0f}, {0.84f, 0.82f, 0.78f});
    for (int f = 1; f <= 3; ++f) {
        AppendBox(m, {0.0f, 0.0f, 110.0f + static_cast<float>(f) * 115.0f},
            {732.0f, 732.0f, 44.0f}, {0.20f, 0.40f, 0.66f});
    }
    AppendBox(m, {0.0f, 0.0f, 610.0f}, {460.0f, 460.0f, 180.0f}, {0.78f, 0.77f, 0.75f});
    AppendCylinderZ(m, {0.0f, 0.0f, 700.0f}, 18.0f, 8.0f, 240.0f, 8, {0.90f, 0.74f, 0.24f});
    return m;
}

MeshData ProceduralModels::BuildMapObjectMesh(uint16_t native_type, MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;
    const Vec3f concrete{0.60f, 0.59f, 0.54f};
    const Vec3f metal{0.38f, 0.42f, 0.44f};
    if (native_type == 0) { // Transmitter
        AppendBox(surface, {0.0f, 0.0f, 28.0f}, {1040.0f, 1040.0f, 56.0f}, concrete);
        AppendCylinderZ(m, {0.0f, 0.0f, 56.0f}, 100.0f, 45.0f, 1920.0f, 12, metal);
        for (int i = 0; i < 5; ++i) {
            const float z = 320.0f + static_cast<float>(i) * 320.0f;
            const float width = 420.0f - static_cast<float>(i) * 55.0f;
            AppendBox(m, {0.0f, 0.0f, z}, {width, 30.0f, 28.0f}, {0.66f, 0.68f, 0.64f});
            AppendBox(m, {0.0f, 0.0f, z}, {30.0f, width, 28.0f}, {0.66f, 0.68f, 0.64f});
        }
        AppendEllipsoid(m, {0.0f, 0.0f, 2010.0f}, {60.0f, 60.0f, 60.0f}, 12, 8, {0.92f, 0.22f, 0.12f});
    } else if (native_type == 1) { // Lighthouse
        AppendCylinderZ(surface, {0.0f, 0.0f, 0.0f}, 440.0f, 360.0f, 120.0f, 20, concrete);
        AppendCylinderZ(m, {0.0f, 0.0f, 120.0f}, 300.0f, 210.0f, 1120.0f, 20, {0.88f, 0.83f, 0.67f});
        AppendCylinderZ(m, {0.0f, 0.0f, 400.0f}, 258.0f, 235.0f, 100.0f, 20, {0.76f, 0.17f, 0.13f});
        AppendCylinderZ(m, {0.0f, 0.0f, 900.0f}, 230.0f, 217.0f, 90.0f, 20, {0.76f, 0.17f, 0.13f});
        AppendCylinderZ(m, {0.0f, 0.0f, 1240.0f}, 350.0f, 350.0f, 34.0f, 20, metal);
        AppendCylinderZ(m, {0.0f, 0.0f, 1274.0f}, 265.0f, 265.0f, 250.0f, 20, {0.70f, 0.80f, 0.82f});
        AppendCylinderZ(m, {0.0f, 0.0f, 1524.0f}, 285.0f, 0.0f, 150.0f, 20, {0.78f, 0.16f, 0.12f});
    } else if (native_type == 2) { // Town statue
        AppendBox(surface, {0.0f, 0.0f, 45.0f}, {850.0f, 850.0f, 90.0f}, concrete);
        AppendBox(m, {0.0f, 0.0f, 250.0f}, {510.0f, 510.0f, 320.0f}, {0.64f, 0.58f, 0.43f});
        AppendCylinderZ(m, {0.0f, 0.0f, 410.0f}, 145.0f, 105.0f, 360.0f, 12, {0.42f, 0.43f, 0.40f});
        AppendEllipsoid(m, {0.0f, 0.0f, 845.0f}, {190.0f, 170.0f, 220.0f}, 12, 10, {0.48f, 0.48f, 0.44f});
    } else {
        // Neutral NewGRF/object fallback. Its dimensions still come from the
        // native ObjectSpec, while OpenTTD's original sprites remain the visual authority.
        AppendBox(surface, {0.0f, 0.0f, 38.0f}, {1180.0f, 1180.0f, 76.0f}, concrete);
        AppendBox(m, {0.0f, 0.0f, 440.0f}, {860.0f, 860.0f, 730.0f}, {0.54f, 0.58f, 0.57f});
        AppendPitchedRoof(m, {0.0f, 0.0f, 805.0f}, 920.0f, 920.0f, 280.0f, {0.35f, 0.40f, 0.40f});
    }
    return m;
}

MeshData ProceduralModels::BuildStadiumMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;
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
        AppendBox(surface, {sx, 0.0f, 14.0f}, {strip_w, 960.0f, 28.0f}, (i & 1) ? pitch_a : pitch_b);
    }

    // Crisp white touchlines, halfway line, penalty boxes, center circle & goalposts
    AppendBox(surface, {0.0f, 0.0f, 30.0f}, {16.0f, 820.0f, 6.0f}, line_col);
    AppendBox(surface, {0.0f, -410.0f, 30.0f}, {1100.0f, 16.0f, 6.0f}, line_col);
    AppendBox(surface, {0.0f,  410.0f, 30.0f}, {1100.0f, 16.0f, 6.0f}, line_col);
    AppendBox(surface, {-550.0f, 0.0f, 30.0f}, {16.0f, 820.0f, 6.0f}, line_col);
    AppendBox(surface, { 550.0f, 0.0f, 30.0f}, {16.0f, 820.0f, 6.0f}, line_col);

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

MeshData ProceduralModels::BuildTownFountainMesh() {
    MeshData m;
    const Vec3f plaza_col{0.69f, 0.68f, 0.64f};
    const Vec3f curb_col{0.78f, 0.76f, 0.71f};
    const Vec3f stone_col{0.83f, 0.81f, 0.76f};
    const Vec3f water_col{0.16f, 0.58f, 0.84f};
    const Vec3f spray_col{0.74f, 0.88f, 0.96f};
    const Vec3f bollard_col{0.34f, 0.36f, 0.38f};

    // Paved town square slab (SPR_CONCRETE_GROUND semantics, no grass lawn)
    AppendBox(m, {0.0f, 0.0f, 10.0f}, {920.0f, 920.0f, 20.0f}, plaza_col);
    AppendBox(m, {0.0f, 0.0f, 24.0f}, {740.0f, 740.0f, 12.0f}, curb_col);

    // Corner plaza bollards framing the square
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sy = -1; sy <= 1; sy += 2) {
            const float bx = static_cast<float>(sx) * 340.0f;
            const float by = static_cast<float>(sy) * 340.0f;
            AppendCylinderZ(m, {bx, by, 20.0f}, 20.0f, 16.0f, 76.0f, 8, bollard_col);
            AppendEllipsoid(m, {bx, by, 104.0f}, {20.0f, 20.0f, 18.0f}, 8, 6, curb_col);
        }
    }

    // Stepped octagonal stone basin + water pool + tiered bowls + finial jet
    AppendCylinderZ(m, {0.0f, 0.0f, 30.0f}, 240.0f, 232.0f, 22.0f, 8, curb_col);
    AppendCylinderZ(m, {0.0f, 0.0f, 52.0f}, 212.0f, 218.0f, 56.0f, 16, stone_col);
    AppendCylinderZ(m, {0.0f, 0.0f, 96.0f}, 182.0f, 182.0f, 16.0f, 16, water_col);
    AppendCylinderZ(m, {0.0f, 0.0f, 100.0f}, 54.0f, 38.0f, 126.0f, 12, stone_col);
    AppendCylinderZ(m, {0.0f, 0.0f, 220.0f}, 108.0f, 118.0f, 26.0f, 16, stone_col);
    AppendCylinderZ(m, {0.0f, 0.0f, 240.0f}, 94.0f, 94.0f, 10.0f, 16, water_col);
    AppendCylinderZ(m, {0.0f, 0.0f, 246.0f}, 28.0f, 18.0f, 78.0f, 10, stone_col);
    AppendCylinderZ(m, {0.0f, 0.0f, 318.0f}, 56.0f, 62.0f, 18.0f, 12, stone_col);
    AppendCylinderZ(m, {0.0f, 0.0f, 336.0f}, 16.0f, 4.0f, 74.0f, 10, spray_col);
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

MeshData ProceduralModels::BuildBroadleafTreeMesh(uint32_t variant) {
    MeshData m;
    // Temperate broadleaf family (variant 0: spreading oak, 1: copper/spreading
    // beech, 2: chestnut/linden): root-flared curved bark trunk, forked primary
    // structural limbs reaching under the canopy skirt, and sculpted multi-tiered
    // foliage clusters with warm-sunlit / cool-shaded leaf-mass vertex coloring.
    const uint32_t species = variant % 3u;

    Vec3f bark_ridge{0.40f, 0.29f, 0.18f};
    Vec3f bark_furrow{0.24f, 0.17f, 0.11f};
    Vec3f leaf_tint{1.0f, 1.0f, 1.0f};
    float spread = 1.0f;
    float h_scale = 1.0f;
    float lean_sign = 1.0f;
    float phase_off = 0.0f;

    if (species == 1u) {
        // Spreading beech: smoother gray-brown bark, wider domed canopy, warm sunlit tips.
        bark_ridge = {0.44f, 0.39f, 0.33f};
        bark_furrow = {0.27f, 0.23f, 0.19f};
        leaf_tint = {1.12f, 0.96f, 0.88f};
        spread = 1.06f;
        h_scale = 0.97f;
        lean_sign = -1.0f;
        phase_off = 1.45f;
    } else if (species == 2u) {
        // Chestnut/linden: stouter trunk, slightly taller layered crown, fresh meadow green.
        bark_ridge = {0.37f, 0.26f, 0.16f};
        bark_furrow = {0.21f, 0.14f, 0.09f};
        leaf_tint = {0.95f, 1.07f, 1.04f};
        spread = 0.95f;
        h_scale = 1.05f;
        lean_sign = 0.75f;
        phase_off = 2.85f;
    }

    auto tint_leaf = [&leaf_tint](const Vec3f& c) -> Vec3f {
        return ClampColor({c.x * leaf_tint.x, c.y * leaf_tint.y, c.z * leaf_tint.z});
    };

    const std::vector<WoodRing> trunk_rings = {
        {{ 0.0f,             0.0f,             0.0f},            49.0f * spread, 0.22f, 5, 0.35f + phase_off, 0.72f},
        {{ 2.0f * lean_sign, -1.0f * lean_sign, 36.0f * h_scale}, 35.0f,         0.11f, 5, 0.35f + phase_off, 0.88f},
        {{ 5.0f * lean_sign, -2.5f * lean_sign, 92.0f * h_scale}, 29.0f,         0.04f, 5, 0.35f + phase_off, 1.00f},
        {{ 3.0f * lean_sign,  1.0f * lean_sign, 152.0f * h_scale}, 25.5f,        0.02f, 5, 0.35f + phase_off, 0.94f},
        {{-1.0f * lean_sign,  3.0f * lean_sign, 198.0f * h_scale}, 21.0f,        0.00f, 5, 0.35f + phase_off, 0.78f},
        {{-2.0f * lean_sign,  2.0f * lean_sign, 232.0f * h_scale}, 13.0f,        0.00f, 5, 0.35f + phase_off, 0.66f},
    };
    AppendWoodTube(m, trunk_rings, 10, bark_ridge, bark_furrow, true, true);

    // Four primary boughs + two upward secondary forks visibly anchor the
    // spreading crown to the trunk from isometric and low camera angles.
    const std::vector<WoodRing> limb_wnw = {
        {{   2.0f * lean_sign,  0.0f,          156.0f * h_scale}, 16.5f, 0.0f, 4, 0.0f, 0.84f},
        {{ -44.0f * spread,    24.0f * spread, 194.0f * h_scale}, 12.5f, 0.0f, 4, 0.0f, 0.78f},
        {{ -88.0f * spread,    44.0f * spread, 234.0f * h_scale},  8.5f, 0.0f, 4, 0.0f, 0.68f},
        {{-112.0f * spread,    54.0f * spread, 266.0f * h_scale},  5.0f, 0.0f, 4, 0.0f, 0.60f},
    };
    const std::vector<WoodRing> limb_ese = {
        {{  3.0f * lean_sign,  -1.0f,          162.0f * h_scale}, 16.0f, 0.0f, 4, 0.8f, 0.84f},
        {{ 46.0f * spread,    -32.0f * spread, 200.0f * h_scale}, 12.0f, 0.0f, 4, 0.8f, 0.78f},
        {{ 90.0f * spread,    -54.0f * spread, 238.0f * h_scale},  8.0f, 0.0f, 4, 0.8f, 0.68f},
        {{112.0f * spread,    -62.0f * spread, 268.0f * h_scale},  5.0f, 0.0f, 4, 0.8f, 0.60f},
    };
    const std::vector<WoodRing> limb_ssw = {
        {{  0.0f,              -2.0f,          170.0f * h_scale}, 14.5f, 0.0f, 4, 1.6f, 0.82f},
        {{-18.0f * spread,    -46.0f * spread, 210.0f * h_scale}, 10.5f, 0.0f, 4, 1.6f, 0.74f},
        {{-34.0f * spread,    -84.0f * spread, 250.0f * h_scale},  7.0f, 0.0f, 4, 1.6f, 0.64f},
    };
    const std::vector<WoodRing> limb_nne = {
        {{ -1.0f * lean_sign,   2.0f,          176.0f * h_scale}, 15.0f, 0.0f, 4, 2.4f, 0.82f},
        {{ 36.0f * spread,     42.0f * spread, 216.0f * h_scale}, 11.0f, 0.0f, 4, 2.4f, 0.74f},
        {{ 70.0f * spread,     74.0f * spread, 258.0f * h_scale},  7.0f, 0.0f, 4, 2.4f, 0.64f},
    };
    const std::vector<WoodRing> fork_west = {
        {{-44.0f * spread,     24.0f * spread, 194.0f * h_scale},  9.5f, 0.0f, 4, 0.4f, 0.76f},
        {{-54.0f * spread,     -8.0f * spread, 248.0f * h_scale},  5.5f, 0.0f, 4, 0.4f, 0.64f},
    };
    const std::vector<WoodRing> fork_east = {
        {{ 46.0f * spread,    -32.0f * spread, 200.0f * h_scale},  9.5f, 0.0f, 4, 1.2f, 0.76f},
        {{ 58.0f * spread,     12.0f * spread, 256.0f * h_scale},  5.5f, 0.0f, 4, 1.2f, 0.64f},
    };
    AppendWoodTube(m, limb_wnw, 6, bark_ridge, bark_furrow, true);
    AppendWoodTube(m, limb_ese, 6, bark_ridge, bark_furrow, true);
    AppendWoodTube(m, limb_ssw, 6, bark_ridge, bark_furrow, true);
    AppendWoodTube(m, limb_nne, 6, bark_ridge, bark_furrow, true);
    AppendWoodTube(m, fork_west, 5, bark_ridge, bark_furrow, true);
    AppendWoodTube(m, fork_east, 5, bark_ridge, bark_furrow, true);

    // Sculpted, organically displaced broadleaf crown clusters (~1,320 tris total with trunk & boughs).
    const Vec3f crown_center{0.0f, 0.0f, 292.0f * h_scale};
    const Vec3f crown_radii{175.0f * spread, 165.0f * spread, 152.0f * h_scale};
    const std::array<FoliageClusterSpec, 10> clusters = {{
        // Inner core filler around the main branch crotch
        {{  0.0f,            2.0f,            276.0f * h_scale}, {106.0f * spread, 100.0f * spread, 86.0f * h_scale}, 10, 6, 0.11f, 0.20f, 0.30f + phase_off, tint_leaf({0.16f, 0.41f, 0.13f})},
        // Four wide lower/mid bough shelves anchored over the primary limbs
        {{-94.0f * spread,  46.0f * spread,   268.0f * h_scale}, { 86.0f * spread,  78.0f * spread, 66.0f * h_scale}, 12, 6, 0.15f, 0.26f, 1.20f + phase_off, tint_leaf({0.19f, 0.46f, 0.14f})},
        {{ 92.0f * spread, -52.0f * spread,   262.0f * h_scale}, { 88.0f * spread,  76.0f * spread, 64.0f * h_scale}, 12, 6, 0.15f, 0.26f, 2.40f + phase_off, tint_leaf({0.17f, 0.43f, 0.13f})},
        {{-34.0f * spread, -88.0f * spread,   276.0f * h_scale}, { 80.0f * spread,  76.0f * spread, 62.0f * h_scale}, 12, 6, 0.15f, 0.24f, 3.70f + phase_off, tint_leaf({0.18f, 0.45f, 0.14f})},
        {{ 72.0f * spread,  74.0f * spread,   286.0f * h_scale}, { 82.0f * spread,  74.0f * spread, 66.0f * h_scale}, 12, 6, 0.15f, 0.24f, 4.90f + phase_off, tint_leaf({0.20f, 0.48f, 0.15f})},
        // Three staggered mid-upper billowy crown lobes
        {{-26.0f * spread,  86.0f * spread,   314.0f * h_scale}, { 76.0f * spread,  70.0f * spread, 62.0f * h_scale}, 10, 6, 0.14f, 0.18f, 5.60f + phase_off, tint_leaf({0.21f, 0.49f, 0.15f})},
        {{ 96.0f * spread,  16.0f * spread,   322.0f * h_scale}, { 74.0f * spread,  68.0f * spread, 62.0f * h_scale}, 10, 6, 0.14f, 0.18f, 0.90f + phase_off, tint_leaf({0.22f, 0.50f, 0.16f})},
        {{-78.0f * spread, -36.0f * spread,   326.0f * h_scale}, { 74.0f * spread,  68.0f * spread, 60.0f * h_scale}, 10, 6, 0.14f, 0.18f, 2.10f + phase_off, tint_leaf({0.20f, 0.47f, 0.15f})},
        // Asymmetric sunlit upper crown dome and crest tuft
        {{-10.0f * spread,  12.0f * spread,   376.0f * h_scale}, { 80.0f * spread,  74.0f * spread, 66.0f * h_scale}, 10, 5, 0.14f, 0.12f, 3.30f + phase_off, tint_leaf({0.23f, 0.52f, 0.16f})},
        {{ 36.0f * spread, -18.0f * spread,   386.0f * h_scale}, { 62.0f * spread,  58.0f * spread, 54.0f * h_scale}, 10, 5, 0.15f, 0.12f, 4.50f + phase_off, tint_leaf({0.24f, 0.54f, 0.17f})},
    }};
    for (const FoliageClusterSpec& cluster : clusters) {
        AppendFoliageCluster(m, cluster, crown_center, crown_radii);
    }
    return m;
}

MeshData ProceduralModels::BuildDyingTreeMesh(uint32_t variant) {
    MeshData m;
    // OpenTTD TreeGrowthStage::Dying1/Dying2: root-flared leaning weathered trunk,
    // exposed bare structural boughs and upper snag tips, plus sparse organically
    // sculpted autumn/senescent foliage tufts so deadwood shows through the crown.
    const uint32_t species = variant % 3u;
    const Vec3f bark_ridge = (species == 1u) ? Vec3f{0.39f, 0.30f, 0.22f} : Vec3f{0.35f, 0.26f, 0.18f};
    const Vec3f bark_furrow{0.21f, 0.15f, 0.10f};
    const Vec3f amber = (species == 2u) ? Vec3f{0.58f, 0.28f, 0.11f} : Vec3f{0.68f, 0.37f, 0.11f};
    const Vec3f russet = (species == 1u) ? Vec3f{0.62f, 0.30f, 0.10f} : Vec3f{0.56f, 0.31f, 0.11f};
    const Vec3f gold = (species == 2u) ? Vec3f{0.66f, 0.42f, 0.14f} : Vec3f{0.78f, 0.52f, 0.14f};

    const float lean = (species == 1u) ? -1.35f : (species == 2u ? 0.65f : 1.0f);
    const float h_scale = (species == 1u) ? 1.04f : (species == 2u ? 1.08f : 1.0f);
    const float phase_off = static_cast<float>(species) * 1.65f;

    const std::vector<WoodRing> trunk_rings = {
        {{ 0.0f,        0.0f,         0.0f},            42.0f, 0.22f, 5, 0.40f + phase_off, 0.72f},
        {{ 3.0f * lean, -2.0f,        46.0f * h_scale}, 30.0f, 0.10f, 5, 0.40f + phase_off, 0.88f},
        {{ 8.0f * lean, -4.0f,       126.0f * h_scale}, 24.5f, 0.04f, 5, 0.40f + phase_off, 0.96f},
        {{ 5.0f * lean,  2.0f,       226.0f * h_scale}, 19.5f, 0.02f, 5, 0.40f + phase_off, 0.92f},
        {{-2.0f * lean,  5.0f,       340.0f * h_scale}, 13.5f, 0.00f, 5, 0.40f + phase_off, 0.84f},
        {{-6.0f * lean,  2.0f,       452.0f * h_scale},  6.5f, 0.00f, 5, 0.40f + phase_off, 0.76f},
    };
    AppendWoodTube(m, trunk_rings, 10, bark_ridge, bark_furrow, true, true);

    // Crooked 3D structural limbs with bare tips emerging past the sparse foliage.
    const std::array<std::vector<WoodRing>, 5> limbs = {{
        {
            {{  6.0f * lean, -2.0f, 184.0f * h_scale}, 13.5f, 0.0f, 4, 0.1f, 0.86f},
            {{-48.0f,        24.0f, 232.0f * h_scale},  9.5f, 0.0f, 4, 0.1f, 0.80f},
            {{-96.0f,        44.0f, 286.0f * h_scale},  6.0f, 0.0f, 4, 0.1f, 0.74f},
            {{-126.0f,       52.0f, 326.0f * h_scale},  3.2f, 0.0f, 4, 0.1f, 0.68f},
        },
        {
            {{  5.0f * lean,  1.0f, 210.0f * h_scale}, 13.0f, 0.0f, 4, 1.0f, 0.86f},
            {{ 52.0f,       -34.0f, 258.0f * h_scale},  9.0f, 0.0f, 4, 1.0f, 0.78f},
            {{ 98.0f,       -58.0f, 304.0f * h_scale},  5.5f, 0.0f, 4, 1.0f, 0.72f},
            {{124.0f,       -64.0f, 342.0f * h_scale},  3.0f, 0.0f, 4, 1.0f, 0.66f},
        },
        {
            {{  2.0f * lean,  3.0f, 248.0f * h_scale}, 11.0f, 0.0f, 4, 1.9f, 0.82f},
            {{-24.0f,       -52.0f, 298.0f * h_scale},  7.5f, 0.0f, 4, 1.9f, 0.76f},
            {{-40.0f,       -92.0f, 354.0f * h_scale},  4.0f, 0.0f, 4, 1.9f, 0.68f},
        },
        {
            {{ -1.0f * lean,  4.0f, 276.0f * h_scale}, 10.5f, 0.0f, 4, 2.8f, 0.82f},
            {{ 36.0f,        48.0f, 330.0f * h_scale},  7.0f, 0.0f, 4, 2.8f, 0.74f},
            {{ 62.0f,        82.0f, 386.0f * h_scale},  3.6f, 0.0f, 4, 2.8f, 0.68f},
        },
        {
            {{ -3.0f * lean,  4.0f, 344.0f * h_scale},  8.5f, 0.0f, 4, 3.6f, 0.80f},
            {{ 28.0f * lean, -16.0f, 408.0f * h_scale}, 5.2f, 0.0f, 4, 3.6f, 0.74f},
            {{ 46.0f * lean, -24.0f, 466.0f * h_scale}, 2.6f, 0.0f, 4, 3.6f, 0.68f},
        },
    }};
    for (const auto& limb : limbs) {
        AppendWoodTube(m, limb, 6, bark_ridge, bark_furrow, true);
    }

    // Sparse, ragged senescent foliage clusters leaving clear gaps around bare boughs.
    const float crown_r = (species == 2u) ? 0.82f : 1.0f;
    const Vec3f crown_center{0.0f, 0.0f, 316.0f * h_scale};
    const Vec3f crown_radii{145.0f * crown_r, 138.0f * crown_r, 128.0f * h_scale};
    const std::array<FoliageClusterSpec, 6> clusters = {{
        {{-76.0f * crown_r,  34.0f * crown_r, 274.0f * h_scale}, {62.0f * crown_r, 56.0f * crown_r, 48.0f}, 10, 5, 0.18f, 0.24f, 0.60f + phase_off, amber},
        {{ 78.0f * crown_r, -44.0f * crown_r, 294.0f * h_scale}, {58.0f * crown_r, 52.0f * crown_r, 46.0f}, 10, 5, 0.18f, 0.24f, 1.85f + phase_off, russet},
        {{-28.0f * crown_r, -64.0f * crown_r, 320.0f * h_scale}, {52.0f * crown_r, 48.0f * crown_r, 44.0f}, 10, 5, 0.17f, 0.22f, 3.10f + phase_off, gold},
        {{ 44.0f * crown_r,  54.0f * crown_r, 344.0f * h_scale}, {52.0f * crown_r, 48.0f * crown_r, 44.0f}, 10, 5, 0.17f, 0.20f, 4.35f + phase_off, amber},
        {{-12.0f * crown_r,   8.0f * crown_r, 304.0f * h_scale}, {58.0f * crown_r, 54.0f * crown_r, 46.0f}, 10, 5, 0.16f, 0.22f, 5.20f + phase_off, russet},
        {{  6.0f * crown_r,  -8.0f * crown_r, 388.0f * h_scale}, {42.0f * crown_r, 40.0f * crown_r, 38.0f},  8, 5, 0.18f, 0.16f, 2.40f + phase_off, gold},
    }};
    for (const FoliageClusterSpec& cluster : clusters) {
        AppendFoliageCluster(m, cluster, crown_center, crown_radii);
    }
    return m;
}

MeshData ProceduralModels::BuildDeadTreeMesh(uint32_t variant) {
    MeshData m;
    // OpenTTD TreeGrowthStage::Dead: root-flared, twisted weathered silver-gray /
    // driftwood snag with 3D crooked primary limbs and secondary forked twigs
    // spanning all horizontal quadrants (no planar stick silhouette).
    const uint32_t species = variant % 3u;
    const Vec3f bark_ridge = (species == 1u)
        ? Vec3f{0.48f, 0.44f, 0.39f}
        : (species == 2u ? Vec3f{0.38f, 0.31f, 0.24f} : Vec3f{0.43f, 0.37f, 0.31f});
    const Vec3f bark_furrow{0.23f, 0.19f, 0.15f};

    const float lean_x = (species == 2u) ? 2.1f : (species == 1u ? -0.8f : 1.0f);
    const float lean_y = (species == 2u) ? -1.4f : (species == 1u ? 0.9f : 0.6f);
    const float h_scale = (species == 1u) ? 1.06f : (species == 2u ? 0.93f : 1.0f);
    const float phase_off = static_cast<float>(species) * 1.5f;

    const std::vector<WoodRing> trunk_rings = {
        {{ 0.0f,           0.0f,          0.0f},            42.0f, 0.24f, 5, 0.25f + phase_off, 0.72f},
        {{ 4.0f * lean_x,  2.5f * lean_y, 50.0f * h_scale}, 29.5f, 0.12f, 5, 0.25f + phase_off, 0.88f},
        {{11.0f * lean_x,  5.5f * lean_y, 138.0f * h_scale}, 23.5f, 0.05f, 5, 0.25f + phase_off, 0.96f},
        {{ 7.0f * lean_x, -2.0f * lean_y, 244.0f * h_scale}, 18.0f, 0.02f, 5, 0.25f + phase_off, 0.94f},
        {{14.0f * lean_x, -7.0f * lean_y, 356.0f * h_scale}, 12.0f, 0.00f, 5, 0.25f + phase_off, 0.88f},
        {{ 8.0f * lean_x, -4.0f * lean_y, 466.0f * h_scale},  5.5f, 0.00f, 5, 0.25f + phase_off, 0.82f},
    };
    AppendWoodTube(m, trunk_rings, 10, bark_ridge, bark_furrow, true, true);

    const std::array<std::vector<WoodRing>, 6> primary_limbs = {{
        // WNW gnarled bough
        {
            {{ 10.0f * lean_x,  4.0f * lean_y, 168.0f * h_scale}, 13.5f, 0.0f, 4, 0.2f, 0.88f},
            {{-42.0f,          34.0f,          208.0f * h_scale},  9.5f, 0.0f, 4, 0.2f, 0.82f},
            {{-92.0f,          58.0f,          258.0f * h_scale},  6.0f, 0.0f, 4, 0.2f, 0.78f},
            {{-122.0f,         74.0f,          296.0f * h_scale},  2.8f, 0.0f, 4, 0.2f, 0.72f},
        },
        // ESE crooked bough
        {
            {{  8.0f * lean_x,  0.0f,          214.0f * h_scale}, 12.5f, 0.0f, 4, 1.1f, 0.88f},
            {{ 54.0f,         -44.0f,          256.0f * h_scale},  8.8f, 0.0f, 4, 1.1f, 0.82f},
            {{104.0f,         -74.0f,          312.0f * h_scale},  5.2f, 0.0f, 4, 1.1f, 0.76f},
            {{132.0f,         -82.0f,          356.0f * h_scale},  2.6f, 0.0f, 4, 1.1f, 0.72f},
        },
        // SSW upward dead limb
        {
            {{  8.0f * lean_x, -2.0f * lean_y, 260.0f * h_scale}, 11.0f, 0.0f, 4, 2.0f, 0.86f},
            {{-26.0f,         -60.0f,          314.0f * h_scale},  7.2f, 0.0f, 4, 2.0f, 0.80f},
            {{-48.0f,        -106.0f,          376.0f * h_scale},  3.4f, 0.0f, 4, 2.0f, 0.74f},
        },
        // NNE sweeping upper limb
        {
            {{ 11.0f * lean_x, -5.0f * lean_y, 312.0f * h_scale}, 10.0f, 0.0f, 4, 2.9f, 0.86f},
            {{ 44.0f,          52.0f,          368.0f * h_scale},  6.5f, 0.0f, 4, 2.9f, 0.80f},
            {{ 72.0f,          94.0f,          428.0f * h_scale},  3.0f, 0.0f, 4, 2.9f, 0.74f},
        },
        // Split upper crown fork
        {
            {{ 13.0f * lean_x, -6.5f * lean_y, 362.0f * h_scale},  8.5f, 0.0f, 4, 3.7f, 0.84f},
            {{-26.0f,          18.0f,          426.0f * h_scale},  5.2f, 0.0f, 4, 3.7f, 0.80f},
            {{-42.0f,          28.0f,          482.0f * h_scale},  2.4f, 0.0f, 4, 3.7f, 0.76f},
        },
        // Low broken stub
        {
            {{  9.0f * lean_x,  4.0f * lean_y, 118.0f * h_scale},  8.0f, 0.0f, 4, 4.4f, 0.82f},
            {{ 38.0f,          22.0f,          106.0f * h_scale},  4.0f, 0.0f, 4, 4.4f, 0.74f},
        },
    }};
    for (const auto& limb : primary_limbs) {
        AppendWoodTube(m, limb, 6, bark_ridge, bark_furrow, true);
    }

    // Secondary forked twigs for natural broken-snag silhouette breakup.
    const std::array<std::vector<WoodRing>, 3> forks = {{
        {
            {{-42.0f,  34.0f, 208.0f * h_scale}, 6.2f, 0.0f, 4, 0.5f, 0.80f},
            {{-66.0f, -12.0f, 266.0f * h_scale}, 3.6f, 0.0f, 4, 0.5f, 0.74f},
            {{-78.0f, -32.0f, 304.0f * h_scale}, 2.0f, 0.0f, 4, 0.5f, 0.70f},
        },
        {
            {{ 54.0f, -44.0f, 256.0f * h_scale}, 5.8f, 0.0f, 4, 1.4f, 0.80f},
            {{ 74.0f,   8.0f, 318.0f * h_scale}, 3.4f, 0.0f, 4, 1.4f, 0.74f},
            {{ 88.0f,  26.0f, 354.0f * h_scale}, 1.9f, 0.0f, 4, 1.4f, 0.70f},
        },
        {
            {{-26.0f, -60.0f, 314.0f * h_scale}, 5.0f, 0.0f, 4, 2.3f, 0.78f},
            {{ 14.0f, -84.0f, 368.0f * h_scale}, 2.4f, 0.0f, 4, 2.3f, 0.72f},
        },
    }};
    for (const auto& fork : forks) {
        AppendWoodTube(m, fork, 5, bark_ridge, bark_furrow, true);
    }
    return m;
}

MeshData ProceduralModels::BuildConiferTreeMesh(uint32_t variant) {
    MeshData m;
    // Temperate & sub-arctic conifer family (variant 0: Norway spruce, 1: Scots /
    // alpine pine with higher exposed reddish trunk, 2: narrow boreal fir):
    // root-flared tapering bark trunk, lower deadwood stubs, and staggered
    // scalloped bough whorls with closed shadowed undersides tapering to a spire.
    const uint32_t species = variant % 3u;

    Vec3f bark_ridge{0.33f, 0.23f, 0.15f};
    Vec3f bark_furrow{0.20f, 0.14f, 0.09f};
    Vec3f needle_tint{1.0f, 1.0f, 1.0f};
    float radius_scale = 1.0f;
    float height_scale = 1.0f;
    float skirt_lift = 0.0f;
    float phase_off = 0.0f;

    if (species == 1u) {
        // Scots/alpine pine: warmer reddish-brown bark, taller exposed lower trunk, blue-green needles.
        bark_ridge = {0.46f, 0.26f, 0.16f};
        bark_furrow = {0.26f, 0.15f, 0.09f};
        needle_tint = {0.92f, 1.02f, 1.18f};
        radius_scale = 1.06f;
        height_scale = 0.98f;
        skirt_lift = 44.0f;
        phase_off = 1.15f;
    } else if (species == 2u) {
        // Narrow sub-arctic fir: slender columnar spire, cooler boreal blue-spruce green.
        bark_ridge = {0.29f, 0.22f, 0.17f};
        bark_furrow = {0.17f, 0.13f, 0.10f};
        needle_tint = {0.86f, 0.98f, 1.24f};
        radius_scale = 0.82f;
        height_scale = 1.06f;
        skirt_lift = -10.0f;
        phase_off = 2.35f;
    }

    auto tint_needle = [&needle_tint](const Vec3f& c) -> Vec3f {
        return ClampColor({c.x * needle_tint.x, c.y * needle_tint.y, c.z * needle_tint.z});
    };

    const std::vector<WoodRing> trunk_rings = {
        {{ 0.0f,  0.0f,   0.0f},                34.0f, 0.22f, 5, 0.20f + phase_off, 0.72f},
        {{ 2.0f, -1.0f,  38.0f * height_scale}, 24.0f, 0.08f, 5, 0.20f + phase_off, 0.90f},
        {{ 3.5f, -1.5f, 110.0f * height_scale}, 19.5f, 0.02f, 5, 0.20f + phase_off, 0.92f},
        {{ 1.5f,  1.5f, 240.0f * height_scale}, 15.0f, 0.00f, 5, 0.20f + phase_off, 0.72f},
        {{-1.0f,  2.0f, 380.0f * height_scale}, 10.5f, 0.00f, 5, 0.20f + phase_off, 0.64f},
        {{ 0.0f,  0.5f, 495.0f * height_scale},  5.5f, 0.00f, 5, 0.20f + phase_off, 0.58f},
    };
    AppendWoodTube(m, trunk_rings, 10, bark_ridge, bark_furrow, true, true);

    // Subtle weathered lower dead-branch stubs peeking below the lowest skirt.
    const std::array<std::vector<WoodRing>, 3> lower_stubs = {{
        {
            {{ 4.0f,  0.0f,  (82.0f + skirt_lift * 0.5f) * height_scale}, 5.5f, 0.0f, 4, 0.0f, 0.74f},
            {{32.0f, 14.0f,  (76.0f + skirt_lift * 0.5f) * height_scale}, 2.2f, 0.0f, 4, 0.0f, 0.64f},
        },
        {
            {{  2.0f,  -2.0f, (94.0f + skirt_lift * 0.5f) * height_scale}, 5.0f, 0.0f, 4, 0.7f, 0.72f},
            {{-26.0f, -20.0f, (87.0f + skirt_lift * 0.5f) * height_scale}, 2.0f, 0.0f, 4, 0.7f, 0.62f},
        },
        {
            {{  1.0f,   2.0f, (102.0f + skirt_lift * 0.5f) * height_scale}, 4.8f, 0.0f, 4, 1.4f, 0.70f},
            {{-18.0f,  28.0f,  (96.0f + skirt_lift * 0.5f) * height_scale}, 1.9f, 0.0f, 4, 1.4f, 0.60f},
        },
    }};
    for (const auto& stub : lower_stubs) {
        AppendWoodTube(m, stub, 5, bark_ridge, bark_furrow, true);
    }

    // Seven staggered, scalloped, drooping evergreen whorls from lower skirt to spire apex.
    const std::array<ConiferWhorlSpec, 7> whorls = {{
        {{ 3.0f, -2.0f, (128.0f + skirt_lift) * height_scale}, 15.0f, 132.0f * radius_scale, 22.0f, 108.0f * height_scale, 34.0f * radius_scale, 20, 6, 0.00f + phase_off, 0.22f, 16.0f,
         tint_needle({0.09f, 0.26f, 0.11f}), tint_needle({0.15f, 0.35f, 0.14f}), tint_needle({0.05f, 0.14f, 0.07f}), false},
        {{-3.0f,  3.0f, (202.0f + skirt_lift * 0.80f) * height_scale}, 14.0f, 118.0f * radius_scale, 20.0f, 104.0f * height_scale, 30.0f * radius_scale, 20, 6, 0.52f + phase_off, 0.22f, 14.0f,
         tint_needle({0.10f, 0.29f, 0.12f}), tint_needle({0.17f, 0.38f, 0.15f}), tint_needle({0.06f, 0.16f, 0.08f}), false},
        {{ 4.0f,  2.0f, (274.0f + skirt_lift * 0.60f) * height_scale}, 12.0f, 100.0f * radius_scale, 18.0f,  98.0f * height_scale, 24.0f * radius_scale, 18, 5, 1.18f + phase_off, 0.21f, 13.0f,
         tint_needle({0.11f, 0.32f, 0.13f}), tint_needle({0.18f, 0.41f, 0.16f}), tint_needle({0.07f, 0.18f, 0.08f}), false},
        {{-4.0f, -3.0f, (344.0f + skirt_lift * 0.40f) * height_scale}, 10.0f,  80.0f * radius_scale, 15.0f,  90.0f * height_scale, 19.0f * radius_scale, 18, 5, 1.85f + phase_off, 0.20f, 11.0f,
         tint_needle({0.13f, 0.35f, 0.14f}), tint_needle({0.20f, 0.44f, 0.17f}), tint_needle({0.08f, 0.20f, 0.09f}), false},
        {{ 2.0f, -2.0f, (408.0f + skirt_lift * 0.24f) * height_scale},  8.5f,  61.0f * radius_scale, 12.0f,  80.0f * height_scale, 14.0f * radius_scale, 16, 5, 2.52f + phase_off, 0.19f,  9.0f,
         tint_needle({0.14f, 0.38f, 0.15f}), tint_needle({0.22f, 0.47f, 0.18f}), tint_needle({0.09f, 0.22f, 0.10f}), false},
        {{-1.0f,  2.0f, (464.0f + skirt_lift * 0.10f) * height_scale},  6.5f,  42.0f * radius_scale,  9.0f,  68.0f * height_scale,  8.5f * radius_scale, 14, 4, 3.20f + phase_off, 0.18f,  7.0f,
         tint_needle({0.16f, 0.41f, 0.16f}), tint_needle({0.24f, 0.49f, 0.19f}), tint_needle({0.10f, 0.24f, 0.11f}), false},
        {{ 0.0f,  0.0f, 510.0f * height_scale},  4.5f,  25.0f * radius_scale,  6.0f,  54.0f * height_scale,  0.0f, 12, 4, 0.40f + phase_off, 0.15f,  4.0f,
         tint_needle({0.18f, 0.43f, 0.17f}), tint_needle({0.26f, 0.52f, 0.20f}), tint_needle({0.11f, 0.26f, 0.12f}), true},
    }};
    for (const ConiferWhorlSpec& whorl : whorls) {
        AppendConiferWhorl(m, whorl);
    }
    return m;
}

MeshData ProceduralModels::BuildPalmTreeMesh(uint32_t variant) {
    MeshData m;
    // OpenTTD tropical/sub-tropical palm family (variant 0: leaning coconut palm,
    // 1: tall rainforest canopy palm, 2: coastal wind-bent palm): root-flared
    // curved ringed trunk, fibrous crownshaft + coconut cluster, and two staggered
    // tiers of arched, V-folded 3D pinnate palm fronds.
    const uint32_t species = variant % 3u;
    const Vec3f trunk_ridge = (species == 1u) ? Vec3f{0.48f, 0.40f, 0.30f} : Vec3f{0.46f, 0.34f, 0.22f};
    const Vec3f trunk_scar{0.27f, 0.19f, 0.12f};
    const Vec3f rachis_col{0.34f, 0.54f, 0.16f};
    const Vec3f blade_base = (species == 1u) ? Vec3f{0.14f, 0.40f, 0.13f} : Vec3f{0.17f, 0.44f, 0.13f};
    const Vec3f blade_tip = (species == 2u) ? Vec3f{0.36f, 0.56f, 0.16f} : Vec3f{0.29f, 0.55f, 0.16f};
    const Vec3f blade_under{0.08f, 0.23f, 0.08f};

    const float h_scale = (species == 1u) ? 1.08f : (species == 2u ? 0.92f : 1.0f);
    const float curve_x = (species == 2u) ? 58.0f : (species == 1u ? 18.0f : 36.0f);
    const float curve_y = (species == 2u) ? -28.0f : (species == 1u ? 14.0f : -16.0f);
    const float az_off = static_cast<float>(species) * 0.42f;

    // Gently curving segmented trunk with subtle annular leaf-scar swells.
    const std::vector<WoodRing> trunk_rings = {
        {{ 0.0f,            0.0f,             0.0f},            42.0f, 0.14f, 6, 0.3f, 0.72f},
        {{ 0.10f * curve_x, 0.10f * curve_y,  52.0f * h_scale}, 31.0f, 0.05f, 6, 0.3f, 0.88f},
        {{ 0.26f * curve_x, 0.24f * curve_y, 134.0f * h_scale}, 27.5f, 0.02f, 6, 0.3f, 0.98f},
        {{ 0.48f * curve_x, 0.44f * curve_y, 228.0f * h_scale}, 24.5f, 0.02f, 6, 0.3f, 0.92f},
        {{ 0.70f * curve_x, 0.66f * curve_y, 330.0f * h_scale}, 22.0f, 0.02f, 6, 0.3f, 0.98f},
        {{ 0.88f * curve_x, 0.84f * curve_y, 434.0f * h_scale}, 19.5f, 0.02f, 6, 0.3f, 0.92f},
        {{ 0.98f * curve_x, 0.95f * curve_y, 514.0f * h_scale}, 17.5f, 0.01f, 6, 0.3f, 0.84f},
        {{ 1.00f * curve_x, 1.00f * curve_y, 558.0f * h_scale}, 22.0f, 0.04f, 6, 0.3f, 0.76f},
    };
    AppendWoodTube(m, trunk_rings, 10, trunk_ridge, trunk_scar, true, true);

    const Vec3f crown_origin{curve_x, curve_y, 554.0f * h_scale};

    // Fibrous green-brown crownshaft heart and tucked coconut cluster.
    const std::vector<WoodRing> crownshaft = {
        {crown_origin + Vec3f{0.0f, 0.0f, -12.0f}, 21.0f, 0.03f, 6, 0.0f, 0.86f},
        {crown_origin + Vec3f{0.0f, 0.0f,  16.0f}, 24.0f, 0.04f, 6, 0.0f, 0.94f},
        {crown_origin + Vec3f{0.0f, 0.0f,  34.0f}, 12.0f, 0.00f, 6, 0.0f, 0.98f},
    };
    AppendWoodTube(m, crownshaft, 8, {0.30f, 0.42f, 0.16f}, {0.20f, 0.28f, 0.11f}, true, false);

    for (int c = 0; c < 3; ++c) {
        const float ca = az_off + static_cast<float>(c) * (2.0f * kPi / 3.0f) + 0.35f;
        const Vec3f nut_pos = crown_origin + Vec3f{std::cos(ca) * 19.0f, std::sin(ca) * 19.0f, -12.0f};
        AppendCleanEllipsoid(m, nut_pos, {10.5f, 9.5f, 12.0f}, 8, 5, {0.36f, 0.24f, 0.12f});
    }

    // Lower drooping older frond tier (5 fronds, wider & heavier arch).
    for (int i = 0; i < 5; ++i) {
        const float fi = static_cast<float>(i);
        const float az = az_off + fi * (2.0f * kPi / 5.0f) + 0.12f * std::sin(fi * 2.1f);
        PalmFrondSpec frond{};
        frond.origin = crown_origin + Vec3f{0.0f, 0.0f, 4.0f};
        frond.azimuth = az;
        frond.length = 232.0f + 18.0f * std::sin(fi * 1.7f + az_off);
        frond.max_width = 44.0f;
        frond.lift_height = 46.0f + 8.0f * std::cos(fi * 1.9f);
        frond.arch_drop = 124.0f + 16.0f * std::sin(fi * 2.3f);
        frond.droop_v = 18.0f;
        frond.roll = 0.16f * std::sin(fi * 2.7f);
        frond.phase = fi * 1.3f + az_off;
        frond.steps = 7;
        frond.rachis_color = rachis_col;
        frond.blade_base_color = blade_base;
        frond.blade_tip_color = blade_tip;
        frond.underside_color = blade_under;
        AppendPalmFrond(m, frond);
    }

    // Upper arching younger frond tier (6 fronds, higher lift & brighter green).
    const int upper_count = (species == 1u) ? 7 : 6;
    for (int i = 0; i < upper_count; ++i) {
        const float fi = static_cast<float>(i);
        const float az = az_off + 0.31f + fi * (2.0f * kPi / static_cast<float>(upper_count)) +
                         0.09f * std::cos(fi * 2.5f);
        PalmFrondSpec frond{};
        frond.origin = crown_origin + Vec3f{0.0f, 0.0f, 16.0f};
        frond.azimuth = az;
        frond.length = 192.0f + 16.0f * std::cos(fi * 1.5f + az_off);
        frond.max_width = 38.0f;
        frond.lift_height = 84.0f + 10.0f * std::sin(fi * 1.8f);
        frond.arch_drop = 76.0f + 12.0f * std::cos(fi * 2.1f);
        frond.droop_v = 14.0f;
        frond.roll = -0.14f * std::cos(fi * 2.3f);
        frond.phase = fi * 1.7f + 0.8f + az_off;
        frond.steps = 6;
        frond.rachis_color = ClampColor(rachis_col * 1.06f);
        frond.blade_base_color = ClampColor(blade_base * 1.12f);
        frond.blade_tip_color = ClampColor(blade_tip * 1.06f);
        frond.underside_color = blade_under;
        AppendPalmFrond(m, frond);
    }

    // Emerging central spear frond rising above the crown.
    PalmFrondSpec spear{};
    spear.origin = crown_origin + Vec3f{0.0f, 0.0f, 22.0f};
    spear.azimuth = az_off + 0.9f;
    spear.length = 72.0f;
    spear.max_width = 16.0f;
    spear.lift_height = 76.0f;
    spear.arch_drop = 12.0f;
    spear.droop_v = 6.0f;
    spear.roll = 0.0f;
    spear.phase = 0.5f;
    spear.steps = 5;
    spear.rachis_color = {0.40f, 0.62f, 0.18f};
    spear.blade_base_color = {0.28f, 0.56f, 0.16f};
    spear.blade_tip_color = {0.42f, 0.64f, 0.18f};
    spear.underside_color = {0.14f, 0.34f, 0.10f};
    AppendPalmFrond(m, spear);
    return m;
}

MeshData ProceduralModels::BuildCactusTreeMesh(uint32_t variant) {
    MeshData m;
    // OpenTTD desert saguaro cactus family (variant 0: classic three-arm saguaro,
    // 1: tall twin-arm saguaro, 2: stout multi-branch saguaro): vertically fluted
    // ribbed stem, woody base darkening, smoothly curved 3D L-elbow arms, and
    // hemispherical dome-capped crowns.
    const uint32_t species = variant % 3u;
    const Vec3f ridge_col = (species == 1u)
        ? Vec3f{0.25f, 0.45f, 0.24f}
        : (species == 2u ? Vec3f{0.28f, 0.44f, 0.21f} : Vec3f{0.24f, 0.44f, 0.22f});
    const Vec3f pleat_col = (species == 1u)
        ? Vec3f{0.11f, 0.24f, 0.12f}
        : Vec3f{0.12f, 0.24f, 0.11f};

    const float h_scale = (species == 1u) ? 1.07f : (species == 2u ? 0.94f : 1.0f);
    const float r_scale = (species == 2u) ? 1.08f : (species == 1u ? 0.94f : 1.0f);
    const float phase_off = static_cast<float>(species) * 0.85f;

    // Vertically fluted main saguaro column with subtle organic sway and dome tip.
    const std::vector<WoodRing> main_stem = {
        {{ 0.0f,  0.0f,   0.0f},            46.0f * r_scale, 0.13f, 9, 0.10f + phase_off, 0.72f},
        {{ 1.5f, -1.0f,  58.0f * h_scale},  43.0f * r_scale, 0.14f, 9, 0.10f + phase_off, 0.88f},
        {{ 4.0f, -2.0f, 154.0f * h_scale},  41.0f * r_scale, 0.14f, 9, 0.10f + phase_off, 0.98f},
        {{ 2.0f,  1.0f, 266.0f * h_scale},  39.0f * r_scale, 0.14f, 9, 0.10f + phase_off, 1.00f},
        {{-1.5f,  2.0f, 376.0f * h_scale},  36.0f * r_scale, 0.13f, 9, 0.10f + phase_off, 1.02f},
        {{-2.0f,  1.0f, 452.0f * h_scale},  33.0f * r_scale, 0.11f, 9, 0.10f + phase_off, 1.04f},
    };
    AppendDomedTube(m, main_stem, 18, ridge_col, pleat_col, 34.0f, true);

    auto append_saguaro_arm = [&](float start_z, float azimuth, float reach, float rise, float radius) {
        const float ca = std::cos(azimuth);
        const float sa = std::sin(azimuth);
        const auto pt = [&](float radial, float dz) -> Vec3f {
            return {ca * radial, sa * radial, start_z + dz};
        };
        const std::vector<WoodRing> arm_rings = {
            {pt(16.0f * r_scale,   0.0f),       radius * 0.86f, 0.10f, 8, azimuth, 0.84f},
            {pt(reach * 0.52f,    -4.0f),       radius * 0.96f, 0.13f, 8, azimuth, 0.92f},
            {pt(reach * 0.84f,    12.0f),       radius * 1.00f, 0.14f, 8, azimuth, 0.96f},
            {pt(reach * 0.98f,    46.0f),       radius * 0.96f, 0.14f, 8, azimuth, 1.00f},
            {pt(reach,            rise * 0.60f), radius * 0.90f, 0.13f, 8, azimuth, 1.02f},
            {pt(reach * 0.98f,    rise),        radius * 0.82f, 0.11f, 8, azimuth, 1.04f},
        };
        AppendDomedTube(m, arm_rings, 14, ridge_col, pleat_col, radius * 0.95f, false);
    };

    if (species == 0u) {
        // Classic three-arm saguaro distributed in 3D azimuths (not planar XZ).
        append_saguaro_arm(212.0f * h_scale, 2.92f, 118.0f, 196.0f * h_scale, 25.0f * r_scale);
        append_saguaro_arm(286.0f * h_scale, 0.34f, 108.0f, 162.0f * h_scale, 23.0f * r_scale);
        append_saguaro_arm(250.0f * h_scale, 4.62f,  86.0f, 118.0f * h_scale, 19.5f * r_scale);
    } else if (species == 1u) {
        // Tall twin-arm saguaro with high sweeping opposing arms.
        append_saguaro_arm(256.0f * h_scale, 2.65f, 114.0f, 206.0f * h_scale, 23.5f * r_scale);
        append_saguaro_arm(314.0f * h_scale, 5.75f, 104.0f, 174.0f * h_scale, 21.5f * r_scale);
    } else {
        // Stout multi-branch desert saguaro with lower, wider 3D arms.
        append_saguaro_arm(184.0f * h_scale, 3.30f, 128.0f, 188.0f * h_scale, 26.0f * r_scale);
        append_saguaro_arm(232.0f * h_scale, 0.78f, 122.0f, 174.0f * h_scale, 24.5f * r_scale);
        append_saguaro_arm(292.0f * h_scale, 5.05f,  98.0f, 134.0f * h_scale, 21.0f * r_scale);
    }
    return m;
}

NativeTreeFamily ProceduralModels::SelectNativeTreeFamily(
    uint32_t tree_type,
    uint32_t growth_stage,
    bool is_desert_surface,
    bool is_rainforest_surface) noexcept {
    if (growth_stage >= 6u) {
        return NativeTreeFamily::Dead;
    }
    if (growth_stage >= 4u) {
        return NativeTreeFamily::Dying;
    }
    if (is_desert_surface || tree_type == 0x1Bu) {
        return NativeTreeFamily::Cactus;
    }
    if (is_rainforest_surface ||
        (tree_type >= 0x14u && tree_type <= 0x1Au) ||
        (tree_type >= 0x1Cu && tree_type <= 0x1Fu)) {
        return NativeTreeFamily::Palm;
    }
    if ((tree_type >= 0x0Cu && tree_type < 0x14u) || (tree_type % 3u) == 0u) {
        return NativeTreeFamily::Conifer;
    }
    if ((tree_type & 1u) != 0u) {
        return NativeTreeFamily::Broadleaf;
    }
    return NativeTreeFamily::TemperateDeciduous;
}

uint32_t ProceduralModels::SelectNativeTreeVariant(
    uint32_t tree_type,
    int32_t tile_x,
    int32_t tile_y,
    uint32_t tree_index) noexcept {
    // Deterministic Murmur/SplitMix-style avalanche seeded strictly from
    // authoritative OpenTTD tile/tree identity so refreshes and chunk reloads
    // select the exact same within-family silhouette across all climates.
    uint32_t h = tree_type * 747796405u +
                 static_cast<uint32_t>(tile_x) * 2891336453u +
                 static_cast<uint32_t>(tile_y) * 277803737u +
                 tree_index * 1013904223u +
                 0x9E3779B9u;
    h ^= (h >> 16u);
    h *= 2246822519u;
    h ^= (h >> 13u);
    h *= 3266489917u;
    h ^= (h >> 16u);
    return h % kTreeVariantCount;
}

MeshData ProceduralModels::BuildNativeTreeMesh(NativeTreeFamily family, uint32_t variant) {
    switch (family) {
        case NativeTreeFamily::Broadleaf:
            return BuildBroadleafTreeMesh(variant);
        case NativeTreeFamily::Dying:
            return BuildDyingTreeMesh(variant);
        case NativeTreeFamily::Dead:
            return BuildDeadTreeMesh(variant);
        case NativeTreeFamily::Conifer:
            return BuildConiferTreeMesh(variant);
        case NativeTreeFamily::Palm:
            return BuildPalmTreeMesh(variant);
        case NativeTreeFamily::Cactus:
            return BuildCactusTreeMesh(variant);
        case NativeTreeFamily::TemperateDeciduous:
        default:
            return BuildTreeMesh(variant);
    }
}

namespace {

/// Appends a closed sloped slab along X with planar end caps (used for arched/mono-pitch
/// stop canopies and standing-seam roof ribs without coplanar overlap).
void AppendSlopedSlabX(
    MeshData& mesh,
    float x_min,
    float x_max,
    float y0,
    float z0_bot,
    float z0_top,
    float y1,
    float z1_bot,
    float z1_top,
    const Vec3f& color) {
    AppendHexahedron(mesh, {{
        {x_min, y0, z0_bot},
        {x_min, y1, z1_bot},
        {x_min, y1, z1_top},
        {x_min, y0, z0_top},
        {x_max, y0, z0_bot},
        {x_max, y1, z1_bot},
        {x_max, y1, z1_top},
        {x_max, y0, z0_top},
    }}, color);
}

}  // namespace

MeshData ProceduralModels::BuildBusStopMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;

    const Vec3f pad_col{0.72f, 0.73f, 0.70f};
    const Vec3f joint_col{0.58f, 0.59f, 0.57f};
    const Vec3f curb_col{0.84f, 0.84f, 0.80f};
    const Vec3f tactile_col{0.92f, 0.76f, 0.16f};
    const Vec3f frame_col{0.19f, 0.23f, 0.28f};
    const Vec3f steel_trim{0.34f, 0.39f, 0.45f};
    const Vec3f glass_col{0.42f, 0.68f, 0.86f};
    const Vec3f roof_col{0.16f, 0.43f, 0.78f};
    const Vec3f roof_cap_col{0.25f, 0.52f, 0.85f};
    const Vec3f wood_col{0.66f, 0.43f, 0.22f};
    const Vec3f board_col{0.93f, 0.92f, 0.87f};
    const Vec3f lamp_col{0.96f, 0.94f, 0.80f};
    const Vec3f led_amber{0.98f, 0.64f, 0.12f};
    const Vec3f dark_screen{0.10f, 0.12f, 0.15f};

    // 1. Ground platform slab (exact baseline footprint 420x220, Z in [0, 24]) with stepped curb,
    //    tactile boarding strip, rear border, and non-overlapping paving joints (stopped at Y = 74).
    AppendBox(surface, {0.0f, 0.0f, 11.0f}, {420.0f, 220.0f, 22.0f}, pad_col);
    AppendBox(surface, {0.0f, 103.0f, 23.0f}, {420.0f, 14.0f, 2.0f}, curb_col);
    AppendBox(surface, {0.0f,  84.0f, 23.0f}, {396.0f, 16.0f, 2.0f}, tactile_col);
    AppendBox(surface, {0.0f, -106.0f, 22.6f}, {416.0f, 8.0f, 1.2f}, curb_col);
    for (float jx : {-105.0f, 0.0f, 105.0f}) {
        AppendBox(surface, {jx, -14.0f, 22.5f}, {4.0f, 176.0f, 1.0f}, joint_col);
    }

    // 2. Clean non-coplanar steel shelter frame (open toward +Y boarding edge; side posts at Y = -76, +32
    //    extend cleanly into the arched roof ribs above them with zero air gap).
    for (float sx : {-140.0f, 140.0f}) {
        for (float sy : {-76.0f, 32.0f}) {
            const float post_h = (sy > 0.0f) ? 189.0f : 179.0f;
            AppendBox(m, {sx, sy, 26.5f}, {18.0f, 18.0f, 5.0f}, steel_trim);
            AppendBox(m, {sx, sy, 29.0f + post_h * 0.5f}, {12.0f, 12.0f, post_h}, frame_col);
        }
        // Side kickrail, mid safety bar, and top transom spanning cleanly between posts (Y in [-70, 26]).
        AppendBox(m, {sx, -22.0f, 40.0f}, {8.0f, 96.0f, 10.0f}, frame_col);
        AppendBox(m, {sx, -22.0f, 108.0f}, {8.0f, 96.0f, 6.0f}, steel_trim);
        AppendBox(m, {sx, -22.0f, 196.0f}, {9.0f, 96.0f, 10.0f}, frame_col);
        // Side glazed windscreen tucked cleanly into kickrail and transom (Z in [45, 191]).
        AppendBox(m, {sx, -22.0f, 118.0f}, {4.0f, 96.0f, 146.0f}, glass_col);
    }

    // Intermediate back mullions (with base plates), back kickrail, and back top transom (X in [-134, 134]).
    for (float mx : {-46.0f, 46.0f}) {
        AppendBox(m, {mx, -76.0f, 26.5f}, {14.0f, 14.0f, 5.0f}, steel_trim);
        AppendBox(m, {mx, -76.0f, 116.5f}, {10.0f, 10.0f, 175.0f}, frame_col);
    }
    AppendBox(m, {0.0f, -76.0f, 40.0f}, {268.0f, 8.0f, 10.0f}, frame_col);
    AppendBox(m, {0.0f, -76.0f, 196.0f}, {268.0f, 9.0f, 10.0f}, frame_col);

    // Three framed glazed back windscreen panels tucked cleanly into mullions and rails.
    for (float gx : {-93.0f, 0.0f, 93.0f}) {
        AppendBox(m, {gx, -76.0f, 118.0f}, {84.0f, 4.0f, 146.0f}, glass_col);
    }

    // 3. Arched 3-segment cantilevered transit shelter canopy (all vertices over Y >= 40 stay Z >= 202
    //    to preserve the unobstructed boarding corridor Z <= 200).
    //    Arch profile along Y: rear (-96, Z 202..212) -> rear-mid (-42, Z 220..230) -> crown (16, Z 224..234) -> front (74, Z 214..224).
    AppendSlopedSlabX(m, -166.0f, 166.0f, -96.0f, 202.0f, 212.0f, -42.0f, 220.0f, 230.0f, roof_col);
    AppendSlopedSlabX(m, -166.0f, 166.0f, -42.0f, 220.0f, 230.0f,  16.0f, 224.0f, 234.0f, roof_cap_col);
    AppendSlopedSlabX(m, -166.0f, 166.0f,  16.0f, 224.0f, 234.0f,  74.0f, 214.0f, 224.0f, roof_col);
    // Front fascia trim (non-coplanar X = +-167) + rear rainwater gutter
    AppendBox(m, {0.0f,  76.0f, 219.0f}, {334.0f, 4.0f, 9.0f}, tactile_col);
    AppendBox(m, {0.0f, -98.0f, 206.0f}, {334.0f, 6.0f, 8.0f}, frame_col);
    // 4 steel arch roof ribs / cantilever brackets connecting posts & mullions up into the arched canopy
    for (float rx : {-140.0f, -46.0f, 46.0f, 140.0f}) {
        AppendSlopedSlabX(m, rx - 4.5f, rx + 4.5f, -82.0f, 202.0f, 208.0f, -42.0f, 214.0f, 222.0f, frame_col);
        AppendSlopedSlabX(m, rx - 4.5f, rx + 4.5f, -42.0f, 214.0f, 222.0f,  16.0f, 218.0f, 226.0f, frame_col);
        AppendSlopedSlabX(m, rx - 4.5f, rx + 4.5f,  16.0f, 218.0f, 226.0f,  66.0f, 210.0f, 216.0f, frame_col);
    }
    // Under-canopy warm LED light bar & suspended digital next-bus arrival display (Z in [203, 216])
    AppendBox(m, {0.0f, -12.0f, 220.0f}, {176.0f, 14.0f, 5.0f}, lamp_col);
    AppendBox(m, {0.0f,  48.0f, 210.0f}, {124.0f, 10.0f, 14.0f}, frame_col);
    AppendBox(m, {0.0f,  53.5f, 210.0f}, {114.0f,  2.0f, 10.0f}, dark_screen);
    AppendBox(m, {-14.0f, 54.8f, 212.5f}, {72.0f,  1.6f,  2.5f}, led_amber);
    AppendBox(m, {-24.0f, 54.8f, 207.5f}, {52.0f,  1.6f,  2.5f}, led_amber);

    // 4. Slatted wooden passenger bench with grounded legs, reclined backrest uprights, and armrests
    //    (X in [-98, 54], staying 10 cm clear of the route map kiosk frame at X >= 64).
    for (float lx : {-86.0f, -22.0f, 42.0f}) {
        AppendBox(m, {lx, -44.0f, 39.0f}, {8.0f, 32.0f, 30.0f}, frame_col);
        // Contoured reclined backrest support struts from seat frame up to top backrest slat
        AppendIndustryStrut(m, {lx, -56.0f, 52.0f}, {lx, -64.0f, 97.0f}, 3.5f, frame_col);
    }
    for (float by : {-54.0f, -42.0f, -30.0f}) {
        AppendBox(m, {-22.0f, by, 56.0f}, {152.0f, 9.0f, 5.5f}, wood_col);
    }
    AppendBox(m, {-22.0f, -60.5f, 79.0f}, {152.0f, 5.5f, 9.5f}, wood_col);
    AppendBox(m, {-22.0f, -63.0f, 93.0f}, {152.0f, 5.5f, 9.5f}, wood_col);
    for (float ax : {-96.0f, 52.0f}) {
        AppendBox(m, {ax, -44.0f, 67.0f}, {5.0f, 30.0f, 22.0f}, frame_col);
        AppendBox(m, {ax, -44.0f, 79.0f}, {6.5f, 32.0f, 4.0f}, steel_trim);
    }

    // 5. Standoff-mounted backlit route map / timetable kiosk inside the right back bay (zero air gap).
    AppendBox(m, {93.0f, -72.0f, 154.0f}, {44.0f, 8.0f, 6.0f}, frame_col);
    AppendBox(m, {93.0f, -72.0f, 110.0f}, {44.0f, 8.0f, 6.0f}, frame_col);
    AppendBox(m, {93.0f, -66.0f, 132.0f}, {58.0f, 8.0f, 78.0f}, frame_col);
    AppendBox(m, {93.0f, -61.5f, 132.0f}, {48.0f, 3.0f, 66.0f}, board_col);
    AppendBox(m, {93.0f, -59.5f, 154.0f}, {44.0f, 2.0f, 10.0f}, roof_col);
    AppendBox(m, {93.0f, -59.5f, 134.0f}, {38.0f, 2.0f, 5.0f}, frame_col);
    AppendBox(m, {93.0f, -59.5f, 120.0f}, {34.0f, 2.0f, 5.0f}, tactile_col);
    AppendBox(m, {93.0f, -59.5f, 108.0f}, {30.0f, 2.0f, 4.0f}, frame_col);

    // 6. Roadside passenger waste bin (left end) + reflective-collared curb safety bollards
    //    (placed at X = -168 and X = +148, strictly outside [-130, 130] boarding corridor).
    AppendCylinderZ(m, {-172.0f, -28.0f, 24.0f}, 15.0f, 17.0f, 66.0f, 8, frame_col);
    AppendCylinderZ(m, {-172.0f, -28.0f, 90.0f}, 18.0f, 14.0f, 10.0f, 8, roof_col);
    for (float bx : {-168.0f, 148.0f}) {
        AppendCylinderZ(m, {bx, 72.0f, 24.0f}, 6.0f, 5.5f, 74.0f, 6, frame_col);
        AppendCylinderZ(m, {bx, 72.0f, 80.0f}, 6.3f, 6.3f, 10.0f, 6, tactile_col);
    }

    // 7. Tall transit bus stop sign totem / flag at +X, +Y boarding corner (slim pole stays strictly inside sign box).
    AppendCylinderZ(m, {178.0f, 64.0f, 24.0f}, 13.0f, 10.0f, 14.0f, 8, frame_col);
    AppendCylinderZ(m, {178.0f, 64.0f, 38.0f}, 6.0f, 5.5f, 246.0f, 8, steel_trim);
    // Double-sided transit flag box with yellow header bar & stylized bus-front pictogram
    AppendBox(m, {178.0f, 64.0f, 258.0f}, {16.0f, 58.0f, 58.0f}, roof_col);
    AppendBox(m, {178.0f, 64.0f, 277.0f}, {18.0f, 50.0f, 12.0f}, tactile_col);
    AppendBox(m, {178.0f, 64.0f, 252.0f}, {18.0f, 30.0f, 28.0f}, board_col);
    AppendBox(m, {178.0f, 64.0f, 257.0f}, {19.5f, 22.0f, 11.0f}, frame_col);
    // Lower timetable case mounted around slim pole (thickness 16 cm > 12 cm pole diameter)
    AppendBox(m, {178.0f, 64.0f, 198.0f}, {16.0f, 40.0f, 34.0f}, frame_col);
    AppendBox(m, {178.0f, 64.0f, 198.0f}, {18.0f, 32.0f, 26.0f}, board_col);

    return m;
}

MeshData ProceduralModels::BuildTruckStopMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;

    const Vec3f pad_col{0.66f, 0.66f, 0.63f};
    const Vec3f bay_wear_col{0.52f, 0.52f, 0.50f};
    const Vec3f hazard_col{0.92f, 0.74f, 0.16f};
    const Vec3f dock_col{0.54f, 0.52f, 0.48f};
    const Vec3f plinth_col{0.44f, 0.43f, 0.41f};
    const Vec3f rubber_col{0.14f, 0.15f, 0.17f};
    const Vec3f wall_col{0.78f, 0.62f, 0.34f};
    const Vec3f wall_trim_col{0.62f, 0.48f, 0.26f};
    const Vec3f steel_col{0.24f, 0.29f, 0.35f};
    const Vec3f canopy_col{0.28f, 0.34f, 0.40f};
    const Vec3f shutter_col{0.46f, 0.49f, 0.52f};
    const Vec3f glass_col{0.44f, 0.66f, 0.82f};
    const Vec3f crate_col{0.66f, 0.47f, 0.25f};
    const Vec3f crate_trim_col{0.50f, 0.34f, 0.17f};
    const Vec3f drum_blue{0.22f, 0.46f, 0.68f};
    const Vec3f drum_rust{0.72f, 0.34f, 0.18f};
    const Vec3f lamp_col{0.96f, 0.92f, 0.74f};

    // 1. Concrete loading apron (exact baseline footprint 560x440, Z in [0, 28]) + bay lines,
    //    tire-wear pads, and flush wheel-guide rails (strictly Z <= 28 so Z >= 29 lane stays clear).
    AppendBox(surface, {0.0f, 0.0f, 13.0f}, {560.0f, 440.0f, 26.0f}, pad_col);
    for (float bx : {-208.0f, -40.0f, 128.0f}) {
        AppendBox(surface, {bx, 92.0f, 27.0f}, {10.0f, 212.0f, 2.0f}, hazard_col);
    }
    AppendBox(surface, {0.0f, 206.0f, 27.0f}, {520.0f, 10.0f, 2.0f}, hazard_col);
    AppendBox(surface, {-124.0f, 92.0f, 26.6f}, {132.0f, 176.0f, 1.2f}, bay_wear_col);
    AppendBox(surface, {  44.0f, 92.0f, 26.6f}, {132.0f, 176.0f, 1.2f}, bay_wear_col);
    // Flush steel wheel-guide bars along bay edges (Z in [26, 28])
    for (float gx : {-192.0f, -56.0f, 112.0f}) {
        AppendBox(surface, {gx, 46.0f, 27.0f}, {6.0f, 118.0f, 2.0f}, steel_col);
    }

    // 2. Raised concrete freight loading dock on -Y side (Y in [-210, -30], Z in [28, 118];
    //    all dock hardware stays Y <= -20.5 so Y >= -19 truck lane stays completely clear).
    AppendBox(m, {0.0f, -120.0f, 73.0f}, {504.0f, 180.0f, 90.0f}, dock_col);
    // Yellow safety coping raised slightly above dock top (Z in [109, 119.2], zero Z-fighting)
    AppendBox(m, {0.0f, -31.0f, 114.1f}, {506.0f, 9.0f, 10.2f}, hazard_col);
    // Aligned Bay 1 (X = -124) and Bay 2 (X = +44): heavy rubber dock bumpers & steel dock levelers
    for (float bx : {-184.0f, -64.0f, -16.0f, 104.0f}) {
        AppendBox(m, {bx, -25.5f, 86.0f}, {20.0f, 9.0f, 44.0f}, rubber_col);
    }
    AppendBox(m, {-124.0f, -45.0f, 119.5f}, {86.0f, 28.0f, 3.0f}, steel_col);
    AppendBox(m, {  44.0f, -45.0f, 119.5f}, {86.0f, 28.0f, 3.0f}, steel_col);
    // Dock-corner safety bollards at Y = -25 (r = 4.5 -> Y <= -20.5 < -19)
    for (float bx : {-244.0f, 244.0f}) {
        AppendCylinderZ(m, {bx, -25.0f, 28.0f}, 4.5f, 4.5f, 78.0f, 6, hazard_col);
    }

    // 3. Connected steel access stairs at +X end of the dock (X in [253, 277], Y in [-106, -38])
    //    with sloped stringers, 5 solid treads, top landing, handrail posts, and sloped handrail.
    for (float sx : {254.0f, 274.0f}) {
        AppendIndustryStrut(m, {sx, -38.0f, 30.0f}, {sx, -104.0f, 116.0f}, 3.5f, steel_col);
    }
    for (int step = 0; step < 5; ++step) {
        const float sz = 36.0f + static_cast<float>(step) * 18.0f;
        const float sy = -42.0f - static_cast<float>(step) * 14.0f;
        AppendBox(m, {264.0f, sy, sz}, {22.0f, 16.0f, 6.0f}, steel_col);
    }
    AppendBox(m, {264.0f, -110.0f, 115.0f}, {24.0f, 22.0f, 6.0f}, steel_col);
    AppendBox(m, {275.0f, -40.0f, 56.0f}, {4.0f, 4.0f, 54.0f}, steel_col);
    AppendBox(m, {275.0f, -106.0f, 134.0f}, {4.0f, 4.0f, 48.0f}, steel_col);
    AppendIndustryStrut(m, {275.0f, -40.0f, 82.0f}, {275.0f, -106.0f, 157.0f}, 2.8f, hazard_col);

    // 4. Freight warehouse & dispatch office at rear of the dock (Y in [-208, -112], Z in [118, 294]
    //    rising cleanly into the mono-pitch canopy underside with zero air gap).
    AppendBox(m, {0.0f, -160.0f, 206.0f}, {492.0f, 96.0f, 176.0f}, wall_col);
    // Concrete dado plinth along base of warehouse walls
    AppendBox(m, {0.0f, -160.0f, 128.0f}, {496.0f, 100.0f, 20.0f}, plinth_col);
    // Non-coplanar structural pilasters (Z in [138, 286], proud of +Y wall)
    for (float px : {-242.0f, -40.0f, 124.0f, 242.0f}) {
        AppendBox(m, {px, -110.0f, 212.0f}, {14.0f, 8.0f, 148.0f}, wall_trim_col);
    }
    // Vertical corrugated cladding ribs on rear -Y facade (placed clear of both clerestory windows)
    for (float rx : {-212.0f, -40.0f, 124.0f, 212.0f}) {
        AppendBox(m, {rx, -209.5f, 214.0f}, {8.0f, 3.0f, 148.0f}, wall_trim_col);
    }
    for (float cx : {-124.0f, 44.0f}) {
        AppendBox(m, {cx, -209.0f, 260.0f}, {92.0f, 4.0f, 24.0f}, steel_col);
        AppendBox(m, {cx, -210.2f, 260.0f}, {82.0f, 2.5f, 16.0f}, glass_col);
    }

    // Two aligned rolling-shutter freight bay doors (X = -124 and X = +44) seated flush on Z = 118
    // with black rubber dock shelter seals (side pads stop at Z = 247 under top pad) and hazard headers.
    for (float dx : {-124.0f, 44.0f}) {
        // Rubber dock shelter cushions (left/right side pads + top header pad, zero corner overlap)
        AppendBox(m, {dx - 58.0f, -108.0f, 182.5f}, {10.0f, 12.0f, 129.0f}, rubber_col);
        AppendBox(m, {dx + 58.0f, -108.0f, 182.5f}, {10.0f, 12.0f, 129.0f}, rubber_col);
        AppendBox(m, {dx, -108.0f, 252.0f}, {126.0f, 12.0f, 10.0f}, rubber_col);
        // Steel rolling shutter recessed cleanly inside shelter cushions
        AppendBox(m, {dx, -110.0f, 182.0f}, {104.0f, 6.0f, 128.0f}, shutter_col);
        for (float rz : {150.0f, 182.0f, 214.0f}) {
            AppendBox(m, {dx, -106.5f, rz}, {100.0f, 2.5f, 4.0f}, steel_col);
        }
        // Non-coplanar hazard stripe header above dock shelter
        AppendBox(m, {dx, -107.0f, 261.0f}, {122.0f, 6.0f, 7.0f}, hazard_col);
    }

    // Dispatch clerk office on right end of freight shed (X in [132, 236]): personnel door + clerk window
    AppendBox(m, {154.0f, -110.5f, 168.0f}, {36.0f, 6.0f, 100.0f}, steel_col);
    AppendBox(m, {154.0f, -108.0f, 196.0f}, {22.0f, 3.0f, 28.0f}, glass_col);
    AppendBox(m, {206.0f, -110.5f, 196.0f}, {52.0f, 6.0f, 52.0f}, steel_col);
    AppendBox(m, {206.0f, -108.0f, 196.0f}, {42.0f, 3.5f, 40.0f}, glass_col);
    AppendBox(m, {206.0f, -106.0f, 196.0f}, {3.5f, 3.0f, 42.0f}, steel_col);

    // 5. Mono-pitch cantilevered steel loading canopy (columns set cleanly behind coping at Y = -44;
    //    all overhanging members crossing Y > -19 stay strictly Z >= 250.5 to clear 248 cm truck corridor).
    for (float cx : {-232.0f, 232.0f}) {
        AppendBox(m, {cx, -44.0f, 121.0f}, {24.0f, 24.0f, 6.0f}, plinth_col);
        AppendBox(m, {cx, -44.0f, 200.0f}, {16.0f, 16.0f, 164.0f}, steel_col);
        // Forward knee brace from column top out to overhanging rafter (all vertices Z >= 250.5 > 248)
        AppendIndustryStrut(m, {cx, -38.0f, 255.0f}, {cx, 28.0f, 276.0f}, 4.5f, steel_col);
        // Rear brace back into warehouse wall
        AppendIndustryStrut(m, {cx, -50.0f, 252.0f}, {cx, -110.0f, 284.0f}, 4.5f, steel_col);
    }
    // 3 sloped cantilever steel rafters supporting the mono-pitch canopy
    for (float cx : {-232.0f, -40.0f, 232.0f}) {
        AppendSlopedSlabX(m, cx - 6.0f, cx + 6.0f, -112.0f, 280.0f, 292.0f, 68.0f, 266.0f, 278.0f, steel_col);
    }
    // Mono-pitch roof deck (rear Y = -216, Z 294..308 -> front Y = +72, Z 274..288) + standing-seam ribs
    AppendSlopedSlabX(m, -268.0f, 268.0f, -216.0f, 294.0f, 308.0f, 72.0f, 274.0f, 288.0f, canopy_col);
    for (float rx : {-220.0f, -110.0f, 0.0f, 110.0f, 220.0f}) {
        AppendSlopedSlabX(m, rx - 6.0f, rx + 6.0f, -212.0f, 307.0f, 313.0f, 68.0f, 287.0f, 293.0f, steel_col);
    }
    // Non-coplanar safety fascia on front edge + dual under-canopy bay floodlights seated flush into roof
    AppendBox(m, {0.0f, 73.5f, 281.0f}, {538.0f, 3.5f, 10.0f}, hazard_col);
    AppendBox(m, {-124.0f, 16.0f, 275.5f}, {84.0f, 14.0f, 6.0f}, lamp_col);
    AppendBox(m, {  44.0f, 16.0f, 275.5f}, {84.0f, 14.0f, 6.0f}, lamp_col);
    // Dual industrial roof extractor vents on rear roof (max_z = 323 <= 325)
    for (float vx : {-124.0f, 124.0f}) {
        AppendCylinderZ(m, {vx, -168.0f, 302.0f}, 16.0f, 16.0f, 14.0f, 8, steel_col);
        AppendCylinderZ(m, {vx, -168.0f, 316.0f}, 21.0f, 12.0f, 7.0f, 8, canopy_col);
    }

    // 6. Grounded freight handling props on the raised dock (Z = 118):
    //    Left bay: slatted timber pallet + iron-banded shipping crate + stacked crate
    //    (X in [-214, -150], Y in [-98, -46]: clear of left column plinth X <= -220 and Bay 1 shelter Y <= -102).
    AppendBox(m, {-182.0f, -72.0f, 122.0f}, {64.0f, 52.0f, 8.0f}, crate_trim_col);
    AppendBox(m, {-182.0f, -72.0f, 157.0f}, {56.0f, 46.0f, 62.0f}, crate_col);
    AppendBox(m, {-182.0f, -72.0f, 185.0f}, {60.0f, 50.0f, 7.0f}, crate_trim_col);
    AppendBox(m, {-186.0f, -74.0f, 204.0f}, {40.0f, 36.0f, 32.0f}, crate_col);

    // Center bay: trio of non-overlapping cylindrical steel cargo drums (center dist >= 36.05 > 2*17.5,
    // clear of dado plinth Y <= -110 and Bay 1/2 dock shelter cushions) with raised steel chime rim rings.
    const std::array<std::pair<Vec2f, Vec3f>, 3> kDrums = {{
        {{-58.0f, -58.0f}, drum_blue},
        {{-18.0f, -58.0f}, drum_rust},
        {{-38.0f, -88.0f}, drum_blue},
    }};
    for (const auto& d : kDrums) {
        AppendCylinderZ(m, {d.first.x, d.first.y, 118.0f}, 16.5f, 16.5f, 56.0f, 8, d.second);
        AppendCylinderZ(m, {d.first.x, d.first.y, 173.0f}, 17.5f, 17.5f, 4.0f, 8, steel_col);
    }

    // Right bay: palletized cargo box + grounded yellow pallet jack (wheels Z [118, 122], mast Z [122, 150]).
    AppendBox(m, {186.0f, -72.0f, 122.0f}, {68.0f, 58.0f, 8.0f}, crate_trim_col);
    AppendBox(m, {186.0f, -72.0f, 148.0f}, {60.0f, 50.0f, 44.0f}, drum_blue);
    // Grounded pallet jack at X = 116..154, Y = -72
    AppendBox(m, {136.0f, -64.0f, 122.0f}, {38.0f, 8.0f, 5.0f}, hazard_col);
    AppendBox(m, {136.0f, -80.0f, 122.0f}, {38.0f, 8.0f, 5.0f}, hazard_col);
    AppendBox(m, {118.0f, -72.0f, 120.0f}, {10.0f, 20.0f, 4.0f}, rubber_col);
    AppendBox(m, {118.0f, -72.0f, 136.0f}, {10.0f, 22.0f, 28.0f}, hazard_col);
    AppendIndustryStrut(m, {116.0f, -72.0f, 148.0f}, {104.0f, -72.0f, 178.0f}, 2.2f, steel_col);
    AppendBox(m, {104.0f, -72.0f, 179.0f}, {5.0f, 18.0f, 4.0f}, rubber_col);

    return m;
}

MeshData ProceduralModels::BuildDriveThroughBusStopMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;

    const Vec3f pad_col{0.72f, 0.73f, 0.70f};
    const Vec3f curb_col{0.84f, 0.84f, 0.80f};
    const Vec3f tactile_col{0.92f, 0.76f, 0.16f};
    const Vec3f frame_col{0.19f, 0.23f, 0.28f};
    const Vec3f steel_trim{0.34f, 0.39f, 0.45f};
    const Vec3f glass_col{0.42f, 0.68f, 0.86f};
    const Vec3f roof_col{0.16f, 0.43f, 0.78f};
    const Vec3f roof_cap_col{0.25f, 0.52f, 0.85f};
    const Vec3f wood_col{0.66f, 0.43f, 0.22f};
    const Vec3f board_col{0.93f, 0.92f, 0.87f};
    const Vec3f lamp_col{0.96f, 0.94f, 0.80f};

    // Twin roadside boarding platforms flanking the open through-road corridor (Y in [-295, +295]
    // stays 100% clear across the full tile X in [-800, +800] for two-way road/tram traffic).
    for (float side : {-1.0f, 1.0f}) {
        // 1. Ground platform slab (X in [-480, 480], |Y| in [300, 540], Z in [0, 24]) + road-facing curb & tactile strip.
        AppendBox(surface, {0.0f, side * 420.0f, 11.0f}, {960.0f, 240.0f, 22.0f}, pad_col);
        AppendBox(surface, {0.0f, side * 307.0f, 23.0f}, {960.0f, 14.0f, 2.0f}, curb_col);
        AppendBox(surface, {0.0f, side * 326.0f, 23.0f}, {920.0f, 16.0f, 2.0f}, tactile_col);
        AppendBox(surface, {0.0f, side * 536.0f, 22.6f}, {956.0f, 8.0f, 1.2f}, curb_col);

        // 2. Roadside glazed transit shelter opening inward toward Y = 0 (front posts at |Y| = 398, back at |Y| = 504).
        for (float sx : {-160.0f, 160.0f}) {
            for (float ay : {398.0f, 504.0f}) {
                const float post_h = (ay < 450.0f) ? 189.0f : 179.0f;
                AppendBox(m, {sx, side * ay, 26.5f}, {18.0f, 18.0f, 5.0f}, steel_trim);
                AppendBox(m, {sx, side * ay, 29.0f + post_h * 0.5f}, {12.0f, 12.0f, post_h}, frame_col);
            }
            // Side kickrail, top transom, and glazed windscreen (|Y| in [404, 498])
            AppendBox(m, {sx, side * 451.0f, 40.0f}, {8.0f, 94.0f, 10.0f}, frame_col);
            AppendBox(m, {sx, side * 451.0f, 196.0f}, {9.0f, 94.0f, 10.0f}, frame_col);
            AppendBox(m, {sx, side * 451.0f, 118.0f}, {4.0f, 94.0f, 146.0f}, glass_col);
        }

        // Intermediate back mullions (with base plates), back rails, and 3 framed back glazing panels (|Y| = 504)
        for (float mx : {-54.0f, 54.0f}) {
            AppendBox(m, {mx, side * 504.0f, 26.5f}, {14.0f, 14.0f, 5.0f}, steel_trim);
            AppendBox(m, {mx, side * 504.0f, 118.5f}, {10.0f, 10.0f, 179.0f}, frame_col);
        }
        AppendBox(m, {0.0f, side * 504.0f, 40.0f}, {308.0f, 8.0f, 10.0f}, frame_col);
        AppendBox(m, {0.0f, side * 504.0f, 196.0f}, {308.0f, 9.0f, 10.0f}, frame_col);
        for (float gx : {-107.0f, 0.0f, 107.0f}) {
            AppendBox(m, {gx, side * 504.0f, 118.0f}, {100.0f, 4.0f, 146.0f}, glass_col);
        }

        // 3. 2-segment arched cantilevered canopy (|Y| in [356, 520], rising to crown at |Y| = 438).
        const float y_front = side * 356.0f;
        const float y_crown = side * 438.0f;
        const float y_rear = side * 520.0f;
        const float y_rib_front = side * 364.0f;
        const float y_rib_rear = side * 510.0f;
        if (side > 0.0f) {
            AppendSlopedSlabX(m, -190.0f, 190.0f, y_front, 214.0f, 224.0f, y_crown, 224.0f, 234.0f, roof_col);
            AppendSlopedSlabX(m, -190.0f, 190.0f, y_crown, 224.0f, 234.0f, y_rear, 204.0f, 214.0f, roof_cap_col);
            for (float rx : {-160.0f, 160.0f}) {
                AppendSlopedSlabX(m, rx - 4.5f, rx + 4.5f, y_rib_front, 210.0f, 216.0f, y_crown, 218.0f, 226.0f, frame_col);
                AppendSlopedSlabX(m, rx - 4.5f, rx + 4.5f, y_crown, 218.0f, 226.0f, y_rib_rear, 202.0f, 208.0f, frame_col);
            }
        } else {
            AppendSlopedSlabX(m, -190.0f, 190.0f, y_rear, 204.0f, 214.0f, y_crown, 224.0f, 234.0f, roof_cap_col);
            AppendSlopedSlabX(m, -190.0f, 190.0f, y_crown, 224.0f, 234.0f, y_front, 214.0f, 224.0f, roof_col);
            for (float rx : {-160.0f, 160.0f}) {
                AppendSlopedSlabX(m, rx - 4.5f, rx + 4.5f, y_rib_rear, 202.0f, 208.0f, y_crown, 218.0f, 226.0f, frame_col);
                AppendSlopedSlabX(m, rx - 4.5f, rx + 4.5f, y_crown, 218.0f, 226.0f, y_rib_front, 210.0f, 216.0f, frame_col);
            }
        }
        // Non-coplanar road-facing yellow fascia, rear gutter, and flush under-canopy LED lamp
        AppendBox(m, {0.0f, side * 354.0f, 219.0f}, {382.0f, 4.0f, 9.0f}, tactile_col);
        AppendBox(m, {0.0f, side * 522.0f, 208.0f}, {382.0f, 6.0f, 8.0f}, frame_col);
        AppendBox(m, {0.0f, side * 438.0f, 222.0f}, {196.0f, 14.0f, 5.0f}, lamp_col);

        // 4. Grounded wooden slatted passenger bench (X in [-98, 54], clear of right route kiosk at X >= 76)
        for (float lx : {-80.0f, 36.0f}) {
            AppendBox(m, {lx, side * 468.0f, 39.0f}, {8.0f, 32.0f, 30.0f}, frame_col);
            AppendIndustryStrut(m, {lx, side * 480.0f, 52.0f}, {lx, side * 488.0f, 95.0f}, 3.5f, frame_col);
        }
        AppendBox(m, {-22.0f, side * 462.0f, 56.0f}, {152.0f, 12.0f, 5.5f}, wood_col);
        AppendBox(m, {-22.0f, side * 476.0f, 56.0f}, {152.0f, 12.0f, 5.5f}, wood_col);
        AppendBox(m, {-22.0f, side * 486.0f, 84.0f}, {152.0f, 5.5f, 16.0f}, wood_col);

        // 5. Backlit route map display case mounted flush against the right back glazing (|Y| in [487, 504])
        AppendBox(m, {106.0f, side * 495.5f, 132.0f}, {56.0f, 17.0f, 76.0f}, frame_col);
        AppendBox(m, {106.0f, side * 486.0f, 132.0f}, {46.0f, 3.0f, 64.0f}, board_col);
        AppendBox(m, {106.0f, side * 484.0f, 152.0f}, {42.0f, 2.0f, 10.0f}, roof_col);

        // 6. Tall transit bus stop sign totem at approach end + reflective curb bollard at departure end
        const float totem_x = side * 260.0f;
        const float bollard_x = -side * 260.0f;
        AppendCylinderZ(m, {totem_x, side * 342.0f, 24.0f}, 6.0f, 5.5f, 260.0f, 6, steel_trim);
        AppendBox(m, {totem_x, side * 342.0f, 258.0f}, {16.0f, 56.0f, 56.0f}, roof_col);
        AppendBox(m, {totem_x, side * 342.0f, 276.0f}, {18.0f, 48.0f, 12.0f}, tactile_col);
        AppendBox(m, {totem_x, side * 342.0f, 252.0f}, {18.0f, 28.0f, 26.0f}, board_col);
        AppendCylinderZ(m, {bollard_x, side * 342.0f, 24.0f}, 6.0f, 5.5f, 74.0f, 6, frame_col);
        AppendCylinderZ(m, {bollard_x, side * 342.0f, 80.0f}, 6.3f, 6.3f, 10.0f, 6, tactile_col);
    }

    return m;
}

MeshData ProceduralModels::BuildDriveThroughTruckStopMesh(MeshData* ground) {
    MeshData m;
    MeshData& surface = ground ? *ground : m;

    const Vec3f pad_col{0.66f, 0.66f, 0.63f};
    const Vec3f hazard_col{0.92f, 0.74f, 0.16f};
    const Vec3f dock_col{0.54f, 0.52f, 0.48f};
    const Vec3f plinth_col{0.44f, 0.43f, 0.41f};
    const Vec3f rubber_col{0.14f, 0.15f, 0.17f};
    const Vec3f wall_col{0.78f, 0.62f, 0.34f};
    const Vec3f wall_trim_col{0.62f, 0.48f, 0.26f};
    const Vec3f steel_col{0.24f, 0.29f, 0.35f};
    const Vec3f canopy_col{0.28f, 0.34f, 0.40f};
    const Vec3f shutter_col{0.46f, 0.49f, 0.52f};
    const Vec3f glass_col{0.44f, 0.66f, 0.82f};
    const Vec3f crate_col{0.66f, 0.47f, 0.25f};
    const Vec3f crate_trim_col{0.50f, 0.34f, 0.17f};
    const Vec3f drum_blue{0.22f, 0.46f, 0.68f};
    const Vec3f drum_rust{0.72f, 0.34f, 0.18f};
    const Vec3f lamp_col{0.96f, 0.92f, 0.74f};

    // 1. Twin roadside freight aprons flanking the open through-road corridor (Y in [-295, +295]
    //    stays 100% clear across X in [-800, +800] for two-way truck and tram traffic).
    AppendBox(surface, {0.0f, -470.0f, 13.0f}, {1040.0f, 340.0f, 26.0f}, pad_col);
    AppendBox(surface, {0.0f, -306.0f, 27.0f}, {1020.0f,  10.0f,  2.0f}, hazard_col);
    AppendBox(surface, {0.0f,  440.0f, 13.0f}, {1040.0f, 280.0f, 26.0f}, pad_col);
    AppendBox(surface, {0.0f,  306.0f, 27.0f}, {1020.0f,  10.0f,  2.0f}, hazard_col);

    // 2. Primary -Y freight loading dock (Y in [-632, -310], Z in [28, 118], supporting the full warehouse)
    //    with raised yellow coping, road-facing rubber dock bumpers (Y <= -301), dock levelers, and bollards.
    AppendBox(m, {0.0f, -471.0f, 73.0f}, {960.0f, 322.0f, 90.0f}, dock_col);
    AppendBox(m, {0.0f, -311.0f, 114.1f}, {962.0f, 9.0f, 10.2f}, hazard_col);
    for (float bx : {-270.0f, -130.0f, 90.0f, 230.0f}) {
        AppendBox(m, {bx, -305.5f, 86.0f}, {22.0f, 9.0f, 44.0f}, rubber_col);
    }
    AppendBox(m, {-200.0f, -325.0f, 119.5f}, {92.0f, 28.0f, 3.0f}, steel_col);
    AppendBox(m, { 160.0f, -325.0f, 119.5f}, {92.0f, 28.0f, 3.0f}, steel_col);
    for (float bx : {-470.0f, 470.0f}) {
        AppendCylinderZ(m, {bx, -305.0f, 28.0f}, 4.5f, 4.5f, 78.0f, 6, hazard_col);
    }

    // 3. Primary -Y freight warehouse (Y in [-628, -460], Z in [118, 294]) with concrete dado plinth,
    //    2 aligned rolling-shutter bays with rubber dock shelters, dispatch window, and rear clerestory windows.
    AppendBox(m, {0.0f, -544.0f, 206.0f}, {944.0f, 168.0f, 176.0f}, wall_col);
    AppendBox(m, {0.0f, -544.0f, 128.0f}, {948.0f, 172.0f,  20.0f}, plinth_col);
    for (float px : {-468.0f, -96.0f, 56.0f, 468.0f}) {
        AppendBox(m, {px, -458.0f, 212.0f}, {16.0f, 8.0f, 148.0f}, wall_trim_col);
    }
    for (float cx : {-200.0f, 160.0f}) {
        AppendBox(m, {cx, -629.0f, 260.0f}, {120.0f, 4.0f, 24.0f}, steel_col);
        AppendBox(m, {cx, -630.2f, 260.0f}, {108.0f, 2.5f, 16.0f}, glass_col);
    }
    for (float dx : {-200.0f, 160.0f}) {
        AppendBox(m, {dx - 64.0f, -456.0f, 182.5f}, {10.0f, 12.0f, 129.0f}, rubber_col);
        AppendBox(m, {dx + 64.0f, -456.0f, 182.5f}, {10.0f, 12.0f, 129.0f}, rubber_col);
        AppendBox(m, {dx, -456.0f, 252.0f}, {138.0f, 12.0f, 10.0f}, rubber_col);
        AppendBox(m, {dx, -458.0f, 182.0f}, {116.0f, 6.0f, 128.0f}, shutter_col);
        AppendBox(m, {dx, -454.5f, 178.0f}, {110.0f, 2.5f, 4.0f}, steel_col);
        AppendBox(m, {dx, -454.5f, 210.0f}, {110.0f, 2.5f, 4.0f}, steel_col);
        AppendBox(m, {dx, -455.0f, 261.0f}, {132.0f, 6.0f, 7.0f}, hazard_col);
    }
    // Dispatch clerk office window between bays
    AppendBox(m, {-20.0f, -458.5f, 198.0f}, {72.0f, 6.0f, 52.0f}, steel_col);
    AppendBox(m, {-20.0f, -456.0f, 198.0f}, {60.0f, 3.5f, 40.0f}, glass_col);

    // 4. Mono-pitch cantilevered steel loading canopy over -Y dock (stays strictly Y <= -300.5).
    for (float cx : {-440.0f, 440.0f}) {
        AppendBox(m, {cx, -336.0f, 200.0f}, {18.0f, 18.0f, 164.0f}, steel_col);
    }
    for (float cx : {-440.0f, -20.0f, 440.0f}) {
        AppendSlopedSlabX(m, cx - 6.0f, cx + 6.0f, -460.0f, 280.0f, 292.0f, -304.0f, 266.0f, 278.0f, steel_col);
    }
    AppendSlopedSlabX(m, -504.0f, 504.0f, -636.0f, 294.0f, 308.0f, -302.0f, 274.0f, 288.0f, canopy_col);
    for (float rx : {-420.0f, -140.0f, 140.0f, 420.0f}) {
        AppendSlopedSlabX(m, rx - 6.0f, rx + 6.0f, -632.0f, 307.0f, 313.0f, -306.0f, 287.0f, 293.0f, steel_col);
    }
    AppendBox(m, {0.0f, -300.5f, 281.0f}, {1010.0f, 3.5f, 10.0f}, hazard_col);
    AppendBox(m, {-200.0f, -360.0f, 278.0f}, {110.0f, 14.0f, 6.0f}, lamp_col);
    AppendBox(m, { 160.0f, -360.0f, 278.0f}, {110.0f, 14.0f, 6.0f}, lamp_col);
    for (float vx : {-200.0f, 160.0f}) {
        AppendCylinderZ(m, {vx, -560.0f, 302.0f}, 18.0f, 18.0f, 14.0f, 8, steel_col);
        AppendCylinderZ(m, {vx, -560.0f, 316.0f}, 23.0f, 13.0f, 7.0f, 8, canopy_col);
    }

    // 5. Grounded freight props on -Y dock (Z = 118): banded crates, non-overlapping drums, pallet jack.
    AppendBox(m, {-350.0f, -390.0f, 122.0f}, {80.0f, 64.0f, 8.0f}, crate_trim_col);
    AppendBox(m, {-350.0f, -390.0f, 158.0f}, {70.0f, 56.0f, 64.0f}, crate_col);
    AppendBox(m, {-350.0f, -390.0f, 188.0f}, {74.0f, 60.0f, 7.0f}, crate_trim_col);
    AppendBox(m, {-356.0f, -392.0f, 208.0f}, {46.0f, 40.0f, 33.0f}, crate_col);

    const std::array<std::pair<Vec2f, Vec3f>, 3> kDrums = {{
        {{-42.0f, -364.0f}, drum_blue},
        {{ -2.0f, -364.0f}, drum_rust},
        {{-22.0f, -396.0f}, drum_blue},
    }};
    for (const auto& d : kDrums) {
        AppendCylinderZ(m, {d.first.x, d.first.y, 118.0f}, 16.5f, 16.5f, 56.0f, 8, d.second);
        AppendCylinderZ(m, {d.first.x, d.first.y, 173.0f}, 17.5f, 17.5f, 4.0f, 8, steel_col);
    }

    AppendBox(m, {324.0f, -382.0f, 122.0f}, {38.0f, 8.0f, 5.0f}, hazard_col);
    AppendBox(m, {324.0f, -398.0f, 122.0f}, {38.0f, 8.0f, 5.0f}, hazard_col);
    AppendBox(m, {306.0f, -390.0f, 120.0f}, {10.0f, 20.0f, 4.0f}, rubber_col);
    AppendBox(m, {306.0f, -390.0f, 136.0f}, {10.0f, 22.0f, 28.0f}, hazard_col);
    AppendIndustryStrut(m, {304.0f, -390.0f, 148.0f}, {292.0f, -390.0f, 178.0f}, 2.2f, steel_col);

    // 6. Opposing +Y freight transfer platform (Y in [+310, +540], Z in [28, 118]) with road-facing
    //    bumpers, safety coping, dispatch gatehouse kiosk, stacked pallets/crates, and yard floodlight mast.
    AppendBox(m, {0.0f, 425.0f, 73.0f}, {920.0f, 230.0f, 90.0f}, dock_col);
    AppendBox(m, {0.0f, 311.0f, 114.1f}, {922.0f, 9.0f, 10.2f}, hazard_col);
    for (float bx : {-270.0f, -130.0f, 130.0f, 270.0f}) {
        AppendBox(m, {bx, 305.5f, 86.0f}, {22.0f, 9.0f, 44.0f}, rubber_col);
    }
    for (float bx : {-450.0f, 450.0f}) {
        AppendCylinderZ(m, {bx, 305.0f, 28.0f}, 4.5f, 4.5f, 78.0f, 6, hazard_col);
    }
    // Weighbridge / dispatch gatehouse (Z in [118, 256]) embedded cleanly into sloped shelter roof
    // (roof z_bot in [249.9, 253.7], z_top in [261.9, 265.7] across wall Y in [406, 526]).
    AppendBox(m, {0.0f, 466.0f, 187.0f}, {240.0f, 120.0f, 138.0f}, wall_col);
    AppendBox(m, {0.0f, 404.5f, 190.0f}, {132.0f, 6.0f, 52.0f}, steel_col);
    AppendBox(m, {0.0f, 402.0f, 190.0f}, {118.0f, 3.5f, 40.0f}, glass_col);
    AppendSlopedSlabX(m, -144.0f, 144.0f, 346.0f, 248.0f, 260.0f, 536.0f, 254.0f, 266.0f, canopy_col);
    AppendBox(m, {0.0f, 344.5f, 254.0f}, {290.0f, 3.5f, 8.0f}, hazard_col);
    // Stacked freight pallets & crates flanking the gatehouse + yard floodlight mast
    for (float cx : {-270.0f, 250.0f}) {
        AppendBox(m, {cx, 412.0f, 122.0f}, {86.0f, 70.0f, 8.0f}, crate_trim_col);
        AppendBox(m, {cx, 412.0f, 154.0f}, {76.0f, 60.0f, 56.0f}, (cx < 0.0f) ? crate_col : drum_blue);
    }
    AppendCylinderZ(m, {410.0f, 468.0f, 118.0f}, 8.0f, 6.0f, 186.0f, 6, steel_col);
    AppendBox(m, {410.0f, 456.0f, 304.0f}, {44.0f, 24.0f, 10.0f}, steel_col);
    AppendBox(m, {410.0f, 452.0f, 298.0f}, {36.0f, 16.0f, 4.0f}, lamp_col);

    return m;
}

}  // namespace ttd3d::presentation
