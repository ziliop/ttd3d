#pragma once

#include <algorithm>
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
    uint8_t depot_diag_dir = 2;    // OpenTTD DiagDirection: 0=-X(NE), 1=+Y(SE), 2=+X(SW), 3=-Y(NW)
    uint8_t rail_piece_track = 0;  // OpenTTD Track: 0=X, 1=Y, 2=Upper, 3=Lower, 4=Left, 5=Right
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
    bool has_direction_arrow = false;
    int32_t arrow_dx = 0;          // Connection edge unit X (-1, 0, +1)
    int32_t arrow_dy = 0;          // Connection edge unit Y (-1, 0, +1)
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
            out.tiles.push_back({in.hover_x, in.hover_y});
            out.has_direction_arrow = true;
            switch (in.rail_piece_track) {
                case 0: out.arrow_dx = 1; out.arrow_dy = 0; break;   // Track::X
                case 1: out.arrow_dx = 0; out.arrow_dy = 1; break;   // Track::Y
                case 2: out.arrow_dx = 1; out.arrow_dy = -1; break;  // Track::Upper
                case 3: out.arrow_dx = 1; out.arrow_dy = 1; break;   // Track::Lower
                case 4: out.arrow_dx = -1; out.arrow_dy = 1; break;  // Track::Left
                case 5: out.arrow_dx = 1; out.arrow_dy = -1; break;  // Track::Right
                default: out.arrow_dx = 1; out.arrow_dy = 0; break;
            }
            break;

        case NativePreviewKind::DirectionalFacility:
            out.tiles.push_back({in.hover_x, in.hover_y});
            out.has_direction_arrow = true;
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
            out.has_direction_arrow = true;
            out.arrow_dx = in.road_axis == 0 ? 1 : 0;
            out.arrow_dy = in.road_axis == 0 ? 0 : 1;
            if (!in.dragging) {
                out.tiles.push_back({in.hover_x, in.hover_y});
            } else {
                const int32_t end_x = in.road_axis == 0 ? in.hover_x : in.drag_start_x;
                const int32_t end_y = in.road_axis == 0 ? in.drag_start_y : in.hover_y;
                add_rect(in.drag_start_x, in.drag_start_y, end_x, end_y);
            }
            break;
        }

        case NativePreviewKind::RailLine: {
            if (!in.dragging) {
                out.tiles.push_back({in.hover_x, in.hover_y});
            } else {
                const int32_t dx = in.hover_x - in.drag_start_x;
                const int32_t dy = in.hover_y - in.drag_start_y;
                const int32_t steps = std::max(std::abs(dx), std::abs(dy));
                const int32_t sx = dx > 0 ? 1 : (dx < 0 ? -1 : 0);
                const int32_t sy = dy > 0 ? 1 : (dy < 0 ? -1 : 0);
                if (steps == 0) {
                    out.tiles.push_back({in.drag_start_x, in.drag_start_y});
                } else if (dx == 0 || dy == 0) {
                    add_rect(in.drag_start_x, in.drag_start_y, in.hover_x, in.hover_y);
                } else {
                    // Diagonal AutoRail drag: step along both axes (clamped to max preview count).
                    const int32_t count = std::min(steps, 128);
                    int32_t cx = in.drag_start_x;
                    int32_t cy = in.drag_start_y;
                    out.tiles.push_back({cx, cy});
                    for (int32_t i = 0; i < count; ++i) {
                        if (std::abs(in.hover_x - cx) >= std::abs(in.hover_y - cy)) {
                            cx += sx;
                        } else {
                            cy += sy;
                        }
                        out.tiles.push_back({cx, cy});
                    }
                }
            }
            break;
        }

        case NativePreviewKind::RailStation:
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

} // namespace ttd3d::presentation
