#pragma once

#include "presentation_3d/PresentationTypes.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace ttd3d::presentation {

enum class NativePreviewKind : uint8_t {
    None = 0,
    SingleTile,
    RailPiece,
    RailLine,
    RoadLine,
    RailStation,
    DirectionalFacility,
    ShipDepot,
    Airport,
    BridgeSpan,
    AreaRect,
    ObjectFootprint,
};

enum class NativePreviewColorKind : uint8_t {
    Selection = 0,       // Cyan/blue: hovered/dragged selection (not yet natively validated)
    Remove,              // Red-orange: removal / dynamite mode
    Quote,               // Amber/gold: Shift held for native QueryCost quote
    ConfirmedValid,      // Green: natively confirmed valid
    ConfirmedInvalid,    // Bright red: out-of-bounds or natively confirmed invalid
};

struct NativePreviewTile {
    int32_t x = 0;
    int32_t y = 0;
    uint8_t track_bit = 0xFF;  // 0..5 for exact OpenTTD rail track highlight; 0xFF = full tile frame
};

struct NativePlacementPreviewInput {
    NativePreviewKind kind = NativePreviewKind::None;
    int32_t hover_x = 0;
    int32_t hover_y = 0;
    int32_t drag_start_x = 0;
    int32_t drag_start_y = 0;
    bool dragging = false;
    bool remove_mode = false;
    bool shift_quote = false;
    bool bidirectional = false;    // True for drive-through stops (bidirectional along axis)
    uint8_t depot_diag_dir = 2;    // OpenTTD DiagDirection: 0=-X(NE), 1=+Y(SE), 2=+X(SW), 3=-Y(NW)
    uint8_t rail_piece_track = 0;  // OpenTTD Track: 0=X, 1=Y, 2=Upper, 3=Lower, 4=Left, 5=Right
    float start_local_u = 0.5f;    // Sub-tile X fraction (0..1) inside drag start tile
    float start_local_v = 0.5f;    // Sub-tile Y fraction (0..1) inside drag start tile
    uint8_t preferred_diag_track = 0xFF; // Optional explicit track (2/3/4/5) when dragging a specific rail tool
    uint8_t road_axis = 0;         // 0=X, 1=Y
    uint8_t ship_depot_axis = 0;   // 0=X (2 tiles along X), 1=Y (2 tiles along Y)
    uint8_t airport_type = 0;      // OpenTTD AirportTypes
    uint8_t object_width = 1;
    uint8_t object_height = 1;
    uint32_t map_width = 256;
    uint32_t map_height = 256;
};

struct NativePlacementPreviewResult {
    std::vector<NativePreviewTile> tiles;
    std::vector<NativePreviewTile> catchment_tiles;
    int32_t catchment_radius = 0;
    bool has_direction_arrow = false;
    bool bidirectional_arrow = false;
    int32_t arrow_dx = 0;          // Connection edge unit X (-1, 0, +1)
    int32_t arrow_dy = 0;          // Connection edge unit Y (-1, 0, +1)
    float arrow_offset_x = 0.0f;   // Tile-fraction offset (-0.5..+0.5) from hover tile center
    float arrow_offset_y = 0.0f;   // Tile-fraction offset (-0.5..+0.5) from hover tile center
    bool in_bounds = true;
    NativePreviewColorKind color = NativePreviewColorKind::Selection;
};

constexpr void NativeAirportFootprint(uint8_t airport_type, uint8_t& out_w, uint8_t& out_h) noexcept {
    switch (airport_type) {
        case 0: out_w = 4; out_h = 3; break; // Small
        case 1: out_w = 6; out_h = 6; break; // City / Large
        case 2: out_w = 1; out_h = 1; break; // Heliport
        case 3: out_w = 6; out_h = 6; break; // Metropolitan
        case 4: out_w = 7; out_h = 7; break; // International
        case 5: out_w = 5; out_h = 4; break; // Commuter
        case 6: out_w = 2; out_h = 2; break; // Helidepot
        case 7: out_w = 9; out_h = 11; break; // Intercontinental
        case 8: out_w = 4; out_h = 2; break; // Helistation
        default: out_w = 4; out_h = 3; break;
    }
}

constexpr void NativeDiagDirectionDelta(uint8_t diag_dir, int32_t& out_dx, int32_t& out_dy) noexcept {
    // OpenTTD DiagDirection in TTD3D world coordinates:
    // 0 (NE) = -X, 1 (SE) = +Y, 2 (SW) = +X, 3 (NW) = -Y
    switch (diag_dir & 3u) {
        case 0: out_dx = -1; out_dy = 0; break;
        case 1: out_dx = 0; out_dy = 1; break;
        case 2: out_dx = 1; out_dy = 0; break;
        case 3: out_dx = 0; out_dy = -1; break;
        default: out_dx = 1; out_dy = 0; break;
    }
}

/**
 * Resolves the effective OpenTTD road/tram Axis (0 = Axis::X, 1 = Axis::Y) for a
 * click or drag from (start_x, start_y) to (end_x, end_y):
 * - Dominant X drag (|dx| > |dy|) -> 0 (Axis::X)
 * - Dominant Y drag (|dy| > |dx|) -> 1 (Axis::Y)
 * - Single-tile click or exact diagonal tie -> preferred_axis & 1
 */
[[nodiscard]] constexpr uint8_t ResolveNativeRoadDragAxis(
    int32_t start_x, int32_t start_y, int32_t end_x, int32_t end_y, uint8_t preferred_axis) noexcept
{
    const int32_t dx = end_x >= start_x ? (end_x - start_x) : (start_x - end_x);
    const int32_t dy = end_y >= start_y ? (end_y - start_y) : (start_y - end_y);
    if (dx > dy) {
        return 0u;
    }
    if (dy > dx) {
        return 1u;
    }
    return static_cast<uint8_t>(preferred_axis & 1u);
}

struct NativeAutoRailDragResolution {
    uint8_t track = 0;            // OpenTTD Track: 0=X, 1=Y, 2=Upper, 3=Lower, 4=Left, 5=Right
    int32_t end_x = 0;
    int32_t end_y = 0;
    int32_t arrow_dx = 1;
    int32_t arrow_dy = 0;
};

/**
 * Resolves an AutoRail drag from (start_x, start_y) to (hover_x, hover_y) into an
 * exact OpenTTD Track and snapped end tile guaranteed to satisfy rail_cmd.cpp ValidateAutoDrag.
 * - Straight X (|dx| >= 2*|dy|): Track::X (0), snapped to dy = 0
 * - Straight Y (|dy| >= 2*|dx|): Track::Y (1), snapped to dx = 0
 * - Same-sign diagonal (+X,+Y or -X,-Y): Track::Left (4) / Track::Right (5)
 * - Opposite-sign diagonal (-X,+Y or +X,-Y): Track::Upper (2) / Track::Lower (3)
 */
[[nodiscard]] constexpr NativeAutoRailDragResolution ResolveNativeAutoRailDrag(
    int32_t start_x, int32_t start_y, int32_t hover_x, int32_t hover_y,
    float start_local_u = 0.5f, float start_local_v = 0.5f,
    uint8_t preferred_diag_track = 0xFF) noexcept
{
    const int32_t dx = hover_x - start_x;
    const int32_t dy = hover_y - start_y;
    const int32_t adx = dx >= 0 ? dx : -dx;
    const int32_t ady = dy >= 0 ? dy : -dy;
    const int32_t sx = dx > 0 ? 1 : (dx < 0 ? -1 : 0);
    const int32_t sy = dy > 0 ? 1 : (dy < 0 ? -1 : 0);

    if (adx == 0 && ady == 0) {
        return {0u, start_x, start_y, 1, 0};
    }
    if (adx >= ady * 2) {
        return {0u, hover_x, start_y, sx, 0};
    }
    if (ady >= adx * 2) {
        return {1u, start_x, hover_y, 0, sy};
    }

    const int32_t steps = adx < ady ? adx : ady;
    if ((dx > 0 && dy > 0) || (dx < 0 && dy < 0)) {
        // Same-sign diagonal: OpenTTD Track::Left (4) & Track::Right (5)
        if (adx > ady) {
            return {dx > 0 ? 4u : 5u, start_x + sx * (steps + 1), start_y + sy * steps, sx, sy};
        }
        if (ady > adx) {
            return {dx > 0 ? 5u : 4u, start_x + sx * steps, start_y + sy * (steps + 1), sx, sy};
        }
        uint8_t tie_track = (start_local_u - start_local_v) >= 0.0f ? 4u : 5u;
        if (preferred_diag_track == 4u || preferred_diag_track == 5u) tie_track = preferred_diag_track;
        return {tie_track, hover_x, hover_y, sx, sy};
    }

    // Opposite-sign diagonal (-X,+Y or +X,-Y): OpenTTD Track::Upper (2) & Track::Lower (3)
    if (adx > ady) {
        return {dx < 0 ? 2u : 3u, start_x + sx * (steps + 1), start_y + sy * steps, sx, sy};
    }
    if (ady > adx) {
        return {dx < 0 ? 3u : 2u, start_x + sx * steps, start_y + sy * (steps + 1), sx, sy};
    }
    uint8_t tie_track = (start_local_u + start_local_v) >= 1.0f ? 3u : 2u;
    if (preferred_diag_track == 2u || preferred_diag_track == 3u) tie_track = preferred_diag_track;
    return {tie_track, hover_x, hover_y, sx, sy};
}

inline NativePlacementPreviewResult ComputeNativePlacementPreview(const NativePlacementPreviewInput& in) {
    NativePlacementPreviewResult out;
    if (in.kind == NativePreviewKind::None) {
        return out;
    }

    auto add_rect = [&](int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
        const int32_t min_x = std::min(x0, x1);
        const int32_t max_x = std::max(x0, x1);
        const int32_t min_y = std::min(y0, y1);
        const int32_t max_y = std::max(y0, y1);
        constexpr int32_t kMaxPreviewTiles = 1024;
        for (int32_t y = min_y; y <= max_y && static_cast<int32_t>(out.tiles.size()) < kMaxPreviewTiles; ++y) {
            for (int32_t x = min_x; x <= max_x && static_cast<int32_t>(out.tiles.size()) < kMaxPreviewTiles; ++x) {
                out.tiles.push_back({x, y});
            }
        }
    };

    switch (in.kind) {
        case NativePreviewKind::SingleTile:
            out.tiles.push_back({in.hover_x, in.hover_y});
            break;

        case NativePreviewKind::RailPiece:
            out.tiles.push_back({in.hover_x, in.hover_y, static_cast<uint8_t>(in.rail_piece_track < 6u ? in.rail_piece_track : 0u)});
            out.has_direction_arrow = false;
            break;

        case NativePreviewKind::DirectionalFacility:
            out.tiles.push_back({in.hover_x, in.hover_y});
            out.has_direction_arrow = true;
            out.bidirectional_arrow = in.bidirectional;
            NativeDiagDirectionDelta(in.depot_diag_dir, out.arrow_dx, out.arrow_dy);
            break;

        case NativePreviewKind::ShipDepot: {
            out.tiles.push_back({in.hover_x, in.hover_y});
            const int32_t step_x = in.ship_depot_axis == 0 ? 1 : 0;
            const int32_t step_y = in.ship_depot_axis == 0 ? 0 : 1;
            out.tiles.push_back({in.hover_x + step_x, in.hover_y + step_y});
            out.has_direction_arrow = true;
            out.arrow_dx = step_x;
            out.arrow_dy = step_y;
            break;
        }

        case NativePreviewKind::Airport: {
            uint8_t w = 4, h = 3;
            NativeAirportFootprint(in.airport_type, w, h);
            add_rect(in.hover_x, in.hover_y, in.hover_x + static_cast<int32_t>(w) - 1,
                     in.hover_y + static_cast<int32_t>(h) - 1);
            break;
        }

        case NativePreviewKind::ObjectFootprint: {
            const int32_t w = std::max<int32_t>(1, in.object_width);
            const int32_t h = std::max<int32_t>(1, in.object_height);
            add_rect(in.hover_x, in.hover_y, in.hover_x + w - 1, in.hover_y + h - 1);
            break;
        }

        case NativePreviewKind::RoadLine: {
            const uint8_t effective_axis = in.dragging
                ? ResolveNativeRoadDragAxis(in.drag_start_x, in.drag_start_y, in.hover_x, in.hover_y, in.road_axis)
                : static_cast<uint8_t>(in.road_axis & 1u);
            out.has_direction_arrow = true;
            out.arrow_dx = effective_axis == 0 ? 1 : 0;
            out.arrow_dy = effective_axis == 0 ? 0 : 1;
            if (!in.dragging) {
                out.tiles.push_back({in.hover_x, in.hover_y});
            } else {
                const int32_t end_x = effective_axis == 0 ? in.hover_x : in.drag_start_x;
                const int32_t end_y = effective_axis == 0 ? in.drag_start_y : in.hover_y;
                add_rect(in.drag_start_x, in.drag_start_y, end_x, end_y);
            }
            break;
        }

        case NativePreviewKind::RailLine: {
            if (!in.dragging) {
                // Single hover tile before drag starts: show full-tile cursor frame.
                out.tiles.push_back({in.hover_x, in.hover_y, 0xFF});
            } else {
                const auto resolved = ResolveNativeAutoRailDrag(
                    in.drag_start_x, in.drag_start_y, in.hover_x, in.hover_y,
                    in.start_local_u, in.start_local_v, in.preferred_diag_track);
                // Exact OpenTTD rail_cmd.cpp _trackdelta + ValidateAutoDrag tile-by-tile walk
                // so highlighted track ribbons match OpenTTD's built tracks 100%.
                static constexpr int32_t kTrackDeltaX[16] = {
                    -1,  0, -1,  0,  1,  0, 0, 0,
                     1,  0,  0,  1,  0, -1, 0, 0
                };
                static constexpr int32_t kTrackDeltaY[16] = {
                     0,  1,  0,  1,  0,  1, 0, 0,
                     0, -1, -1,  0, -1,  0, 0, 0
                };
                uint8_t td = resolved.track;
                const int32_t ddx = resolved.end_x - in.drag_start_x;
                const int32_t ddy = resolved.end_y - in.drag_start_y;
                const bool is_straight = (td == 0u || td == 1u);
                int32_t trdx = kTrackDeltaX[td];
                int32_t trdy = kTrackDeltaY[td];
                if (!is_straight) {
                    const uint8_t od = td ^ 1u;
                    trdx += kTrackDeltaX[od];
                    trdy += kTrackDeltaY[od];
                }
                if ((trdx <= 0 && ddx > 0) || (trdx >= 0 && ddx < 0) ||
                    (trdy <= 0 && ddy > 0) || (trdy >= 0 && ddy < 0)) {
                    td ^= 8u;
                }
                int32_t cx = in.drag_start_x;
                int32_t cy = in.drag_start_y;
                for (int32_t i = 0; i < 256; ++i) {
                    out.tiles.push_back({cx, cy, static_cast<uint8_t>(td & 7u)});
                    if (cx == resolved.end_x && cy == resolved.end_y) break;
                    cx += kTrackDeltaX[td];
                    cy += kTrackDeltaY[td];
                    if (!is_straight) td ^= 1u;
                }
            }
            break;
        }

        case NativePreviewKind::BridgeSpan: {
            if (!in.dragging) {
                out.tiles.push_back({in.hover_x, in.hover_y});
            } else {
                const int32_t dx = in.hover_x - in.drag_start_x;
                const int32_t dy = in.hover_y - in.drag_start_y;
                if (std::abs(dx) >= std::abs(dy)) {
                    add_rect(in.drag_start_x, in.drag_start_y, in.hover_x, in.drag_start_y);
                    out.has_direction_arrow = (dx != 0);
                    out.arrow_dx = dx > 0 ? 1 : (dx < 0 ? -1 : 0);
                    out.arrow_dy = 0;
                } else {
                    add_rect(in.drag_start_x, in.drag_start_y, in.drag_start_x, in.hover_y);
                    out.has_direction_arrow = (dy != 0);
                    out.arrow_dx = 0;
                    out.arrow_dy = dy > 0 ? 1 : (dy < 0 ? -1 : 0);
                }
                // OpenTTD bridges require a straight axis-aligned span of at least 2 tiles.
                if (out.tiles.size() < 2) {
                    out.in_bounds = false;
                }
            }
            break;
        }

        case NativePreviewKind::RailStation:
            if (!in.dragging) {
                out.tiles.push_back({in.hover_x, in.hover_y});
            } else {
                add_rect(in.drag_start_x, in.drag_start_y, in.hover_x, in.hover_y);
            }
            out.has_direction_arrow = true;
            out.bidirectional_arrow = true;
            out.arrow_dx = (in.ship_depot_axis & 1u) == 0u ? 1 : 0;
            out.arrow_dy = (in.ship_depot_axis & 1u) == 0u ? 0 : 1;
            break;

        case NativePreviewKind::AreaRect:
            if (!in.dragging) {
                out.tiles.push_back({in.hover_x, in.hover_y});
            } else {
                add_rect(in.drag_start_x, in.drag_start_y, in.hover_x, in.hover_y);
            }
            break;

        case NativePreviewKind::None:
            break;
    }

    for (const auto& t : out.tiles) {
        if (t.x < 0 || t.y < 0 ||
            static_cast<uint32_t>(t.x) >= in.map_width ||
            static_cast<uint32_t>(t.y) >= in.map_height) {
            out.in_bounds = false;
            break;
        }
    }

    if (!out.in_bounds) {
        out.color = NativePreviewColorKind::ConfirmedInvalid;
    } else if (in.shift_quote) {
        out.color = NativePreviewColorKind::Quote;
    } else if (in.remove_mode) {
        out.color = NativePreviewColorKind::Remove;
    } else {
        out.color = NativePreviewColorKind::Selection;
    }
    return out;
}

inline void AppendPreviewWoundTri(
    MeshData& m, const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& desired_n, const Vec3f& col)
{
    const Vec3f e1{c.x - a.x, c.y - a.y, c.z - a.z};
    const Vec3f e2{b.x - a.x, b.y - a.y, b.z - a.z};
    const Vec3f cross{
        e1.y * e2.z - e1.z * e2.y,
        e1.z * e2.x - e1.x * e2.z,
        e1.x * e2.y - e1.y * e2.x,
    };
    const float dot = cross.x * desired_n.x + cross.y * desired_n.y + cross.z * desired_n.z;
    const uint32_t base = static_cast<uint32_t>(m.positions.size());
    m.positions.push_back(a);
    if (dot >= 0.0f) {
        m.positions.push_back(b);
        m.positions.push_back(c);
    } else {
        m.positions.push_back(c);
        m.positions.push_back(b);
    }
    for (int i = 0; i < 3; ++i) {
        m.normals.push_back(desired_n);
        m.colors.push_back(col);
        m.uvs.push_back({0.5f, 0.5f});
    }
    m.indices.push_back(base + 0);
    m.indices.push_back(base + 1);
    m.indices.push_back(base + 2);
}

inline void AppendPreviewWoundQuad(
    MeshData& m, const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& d, const Vec3f& desired_n, const Vec3f& col)
{
    AppendPreviewWoundTri(m, a, b, c, desired_n, col);
    AppendPreviewWoundTri(m, a, c, d, desired_n, col);
}

/**
 * Returns stock OpenTTD's catchment radius for the given airport_type
 * (matching third_party/openttd/src/table/airport_defaults.h):
 *   Small=4, City=5, Heliport=4, Metropolitan=6, International=8,
 *   Commuter=4, Helidepot=4, Intercontinental=10, Helistation=4, OilRig=4.
 * When modified_catchment is false, OpenTTD uses a uniform radius of 4.
 */
[[nodiscard]] constexpr int32_t NativeAirportCatchmentRadius(
    uint8_t airport_type, bool modified_catchment = true) noexcept {
    if (!modified_catchment) {
        return 4;
    }
    switch (airport_type) {
        case 1: return 5;  // City / Large
        case 3: return 6;  // Metropolitan
        case 4: return 8;  // International
        case 7: return 10; // Intercontinental
        default: return 4; // Small, Heliport, Commuter, Helidepot, Helistation, OilRig
    }
}

/**
 * Populates catchment_tiles with the OpenTTD rectangular catchment area around
 * the station footprint in out.tiles (expanded by radius tiles on all 4 sides,
 * clamped to map bounds, excluding the station footprint tiles themselves).
 */
inline void PopulateNativeCatchmentTiles(
    NativePlacementPreviewResult& out, int32_t radius, uint32_t map_width, uint32_t map_height)
{
    out.catchment_tiles.clear();
    out.catchment_radius = radius;
    if (radius <= 0 || out.tiles.empty() || map_width == 0 || map_height == 0) {
        return;
    }
    int32_t min_x = out.tiles.front().x;
    int32_t max_x = out.tiles.front().x;
    int32_t min_y = out.tiles.front().y;
    int32_t max_y = out.tiles.front().y;
    for (const auto& t : out.tiles) {
        min_x = std::min(min_x, t.x);
        max_x = std::max(max_x, t.x);
        min_y = std::min(min_y, t.y);
        max_y = std::max(max_y, t.y);
    }
    const int32_t c_min_x = std::max<int32_t>(0, min_x - radius);
    const int32_t c_max_x = std::min<int32_t>(static_cast<int32_t>(map_width) - 1, max_x + radius);
    const int32_t c_min_y = std::max<int32_t>(0, min_y - radius);
    const int32_t c_max_y = std::min<int32_t>(static_cast<int32_t>(map_height) - 1, max_y + radius);
    for (int32_t y = c_min_y; y <= c_max_y; ++y) {
        for (int32_t x = c_min_x; x <= c_max_x; ++x) {
            bool in_footprint = false;
            for (const auto& ft : out.tiles) {
                if (ft.x == x && ft.y == y) {
                    in_footprint = true;
                    break;
                }
            }
            if (!in_footprint) {
                out.catchment_tiles.push_back({x, y});
            }
        }
    }
}

/**
 * Appends a subtle green/cyan 3D catchment tile frame slightly below the main
 * station footprint overlay so catchment coverage reads clearly without clutter.
 */
inline void AppendPreviewCatchmentTile(
    MeshData& m, float center_x, float center_y, float base_z, float tile_size_cm, const Vec3f& col)
{
    const float half = tile_size_cm * 0.46f;
    const float thick = tile_size_cm * 0.045f;
    const float z = base_z + 24.0f;
    const Vec3f up{0.0f, 0.0f, 1.0f};
    // Four thin perimeter strips around the catchment tile
    AppendPreviewWoundQuad(m,
        {center_x - half, center_y - half, z},
        {center_x + half, center_y - half, z},
        {center_x + half, center_y - half + thick, z},
        {center_x - half, center_y - half + thick, z}, up, col);
    AppendPreviewWoundQuad(m,
        {center_x - half, center_y + half - thick, z},
        {center_x + half, center_y + half - thick, z},
        {center_x + half, center_y + half, z},
        {center_x - half, center_y + half, z}, up, col);
    AppendPreviewWoundQuad(m,
        {center_x - half, center_y - half + thick, z},
        {center_x - half + thick, center_y - half + thick, z},
        {center_x - half + thick, center_y + half - thick, z},
        {center_x - half, center_y + half - thick, z}, up, col);
    AppendPreviewWoundQuad(m,
        {center_x + half - thick, center_y - half + thick, z},
        {center_x + half, center_y - half + thick, z},
        {center_x + half, center_y + half - thick, z},
        {center_x + half - thick, center_y + half - thick, z}, up, col);
}

/**
 * Builds a Shipping-safe 100x100x100 cm unit box mesh ([-50..+50]) for tile
 * hover pads and multi-tile footprint overlays without Engine BasicShapes.
 */
inline MeshData BuildPreviewPadMesh() {
    MeshData m;
    const Vec3f white{1.0f, 1.0f, 1.0f};
    auto add_quad = [&](const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& d, const Vec3f& n) {
        AppendPreviewWoundQuad(m, a, b, c, d, n, white);
    };
    constexpr float h = 50.0f;
    add_quad({-h, -h,  h}, { h, -h,  h}, { h,  h,  h}, {-h,  h,  h}, { 0,  0,  1}); // +Z
    add_quad({-h,  h, -h}, { h,  h, -h}, { h, -h, -h}, {-h, -h, -h}, { 0,  0, -1}); // -Z
    add_quad({ h, -h, -h}, { h,  h, -h}, { h,  h,  h}, { h, -h,  h}, { 1,  0,  0}); // +X
    add_quad({-h,  h, -h}, {-h, -h, -h}, {-h, -h,  h}, {-h,  h,  h}, {-1,  0,  0}); // -X
    add_quad({-h,  h, -h}, { h,  h, -h}, { h,  h,  h}, {-h,  h,  h}, { 0,  1,  0}); // +Y
    add_quad({ h, -h, -h}, {-h, -h, -h}, {-h, -h,  h}, { h, -h,  h}, { 0, -1,  0}); // -Y
    return m;
}

/**
 * Builds a Shipping-safe directional cone mesh pointing +Z (base Z=-50, tip Z=+50,
 * radius 48 cm) so FRotator(-90, Yaw, 0) points cleanly along the connection edge.
 */
inline MeshData BuildPreviewArrowMesh() {
    MeshData m;
    const Vec3f white{1.0f, 1.0f, 1.0f};
    constexpr int kSegs = 12;
    constexpr float kRadius = 48.0f;
    constexpr float kBaseZ = -50.0f;
    constexpr float kTipZ = 50.0f;
    constexpr float kTwoPi = 6.28318530717958647692f;

    const Vec3f tip{0.0f, 0.0f, kTipZ};
    const Vec3f base_center{0.0f, 0.0f, kBaseZ};
    for (int i = 0; i < kSegs; ++i) {
        const float a0 = (static_cast<float>(i) / kSegs) * kTwoPi;
        const float a1 = (static_cast<float>(i + 1) / kSegs) * kTwoPi;
        const Vec3f p0{std::cos(a0) * kRadius, std::sin(a0) * kRadius, kBaseZ};
        const Vec3f p1{std::cos(a1) * kRadius, std::sin(a1) * kRadius, kBaseZ};
        const float mid = (a0 + a1) * 0.5f;
        const Vec3f side_n{std::cos(mid) * 0.9f, std::sin(mid) * 0.9f, 0.435f};

        AppendPreviewWoundTri(m, p0, p1, tip, side_n, white);
        AppendPreviewWoundTri(m, base_center, p1, p0, {0.0f, 0.0f, -1.0f}, white);
    }
    return m;
}

inline Vec3f NativePreviewColorToRgb(NativePreviewColorKind kind) noexcept {
    switch (kind) {
        case NativePreviewColorKind::Remove:           return {1.00f, 0.22f, 0.12f};
        case NativePreviewColorKind::Quote:            return {1.00f, 0.82f, 0.12f};
        case NativePreviewColorKind::ConfirmedValid:   return {0.15f, 0.98f, 0.40f};
        case NativePreviewColorKind::ConfirmedInvalid: return {1.00f, 0.10f, 0.10f};
        case NativePreviewColorKind::Selection:
        default:                                       return {0.10f, 0.88f, 1.00f};
    }
}

/**
 * Appends a crisp, raised 3D tile selection frame (4 thick perimeter bars +
 * corner posts) centered at (cx, cy, cz) so it is unmistakably visible on
 * slopes, grass, water, and at all zoom distances with vertex-color shading.
 */
inline void AppendPreviewTileFrame(MeshData& m, float cx, float cy, float cz, float tile_size_cm, const Vec3f& col) {
    auto add_box = [&](float x0, float y0, float z0, float x1, float y1, float z1, const Vec3f& c) {
        auto add_quad = [&](const Vec3f& a, const Vec3f& b, const Vec3f& cc, const Vec3f& d, const Vec3f& n) {
            AppendPreviewWoundQuad(m, a, b, cc, d, n, c);
        };
        add_quad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, { 0,  0,  1});
        add_quad({x0, y1, z0}, {x1, y1, z0}, {x1, y0, z0}, {x0, y0, z0}, { 0,  0, -1});
        add_quad({x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}, { 1,  0,  0});
        add_quad({x0, y1, z0}, {x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {-1,  0,  0});
        add_quad({x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}, { 0,  1,  0});
        add_quad({x1, y0, z0}, {x0, y0, z0}, {x0, y0, z1}, {x1, y0, z1}, { 0, -1,  0});
    };

    const float half = tile_size_cm * 0.46f;
    const float bar = tile_size_cm * 0.09f;
    const float z0 = cz + 36.0f;
    const float z1 = cz + 84.0f;
    // Four perimeter bars forming a hollow bright frame.
    add_box(cx - half, cy - half, z0, cx + half, cy - half + bar, z1, col);
    add_box(cx - half, cy + half - bar, z0, cx + half, cy + half, z1, col);
    add_box(cx - half, cy - half + bar, z0, cx - half + bar, cy + half - bar, z1, col);
    add_box(cx + half - bar, cy - half + bar, z0, cx + half, cy + half - bar, z1, col);
}

/**
 * Appends a bold yellow-gold 3D directional arrow (shaft + triangular head)
 * at (cx, cy, cz + 120cm) pointing along (dx, dy) toward the connection edge.
 */
inline void AppendPreviewDirectionArrow(MeshData& m, float cx, float cy, float cz, float dx, float dy) {
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-4f) return;
    const float fx = dx / len;
    const float fy = dy / len;
    const float rx = -fy;
    const float ry = fx;
    const Vec3f arrow_col{1.0f, 0.90f, 0.10f};
    const float z0 = cz + 110.0f;
    const float z1 = cz + 170.0f;

    auto pt = [&](float along, float across, float z) -> Vec3f {
        return {cx + fx * along + rx * across, cy + fy * along + ry * across, z};
    };
    auto add_tri = [&](const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& n) {
        AppendPreviewWoundTri(m, a, b, c, n, arrow_col);
    };
    auto add_quad = [&](const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& d, const Vec3f& n) {
        add_tri(a, b, c, n);
        add_tri(a, c, d, n);
    };

    // Shaft: from -160 to +280 along forward, width 150cm.
    add_quad(pt(-160.0f, -75.0f, z1), pt(280.0f, -75.0f, z1), pt(280.0f, 75.0f, z1), pt(-160.0f, 75.0f, z1), {0, 0, 1});
    add_quad(pt(-160.0f,  75.0f, z0), pt(280.0f,  75.0f, z0), pt(280.0f, -75.0f, z0), pt(-160.0f, -75.0f, z0), {0, 0, -1});
    // Arrowhead triangle: base at +240 (width 420cm), tip at +620.
    add_tri(pt(240.0f, -210.0f, z1), pt(620.0f, 0.0f, z1), pt(240.0f, 210.0f, z1), {0, 0, 1});
    add_tri(pt(240.0f,  210.0f, z0), pt(620.0f, 0.0f, z0), pt(240.0f, -210.0f, z0), {0, 0, -1});
    // Side walls of arrowhead so it reads solidly from low camera angles.
    add_quad(pt(240.0f, -210.0f, z0), pt(620.0f, 0.0f, z0), pt(620.0f, 0.0f, z1), pt(240.0f, -210.0f, z1), {rx, ry, 0});
    add_quad(pt(620.0f, 0.0f, z0), pt(240.0f, 210.0f, z0), pt(240.0f, 210.0f, z1), pt(620.0f, 0.0f, z1), {-rx, -ry, 0});
}

} // namespace ttd3d::presentation
