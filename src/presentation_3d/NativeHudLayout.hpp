#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "ttd3d_bridge_protocol.h"

namespace ttd3d::presentation {

struct NativeHudRect {
    float left = 0.0f;
    float top = 0.0f;
    float width = 0.0f;
    float height = 0.0f;

    float right() const { return left + width; }
    float bottom() const { return top + height; }
};

inline bool RectsOverlap(const NativeHudRect& a, const NativeHudRect& b) {
    return a.left < b.right() && a.right() > b.left && a.top < b.bottom() && a.bottom() > b.top;
}

struct NativeHudLayoutMetrics {
    bool compact = false;
    float margin = 12.0f;
    float top_bar_height = 44.0f;
    float bottom_status_height = 68.0f;

    float left_panel_top = 64.0f;
    float left_panel_max_width = 360.0f;
    float left_panel_max_height = 540.0f;
    float palette_scroll_max_height = 300.0f;

    float right_dock_top = 64.0f;
    float right_dock_max_width = 420.0f;
    float right_dock_max_height = 540.0f;

    float depot_panel_max_width = 430.0f;
    float depot_panel_max_height = 460.0f;
    float depot_vehicles_max_height = 120.0f;
    float depot_engines_max_height = 200.0f;
    float fleet_list_max_height = 160.0f;
    float aircraft_panel_max_width = 410.0f;
    float top_bar_max_width = 800.0f;

    NativeHudRect top_bar_rect() const {
        return {margin, margin * 0.67f, top_bar_max_width, top_bar_height};
    }

    NativeHudRect left_panel_rect() const {
        return {margin, left_panel_top, left_panel_max_width, left_panel_max_height};
    }

    NativeHudRect aircraft_panel_rect() const {
        return {margin, left_panel_top, aircraft_panel_max_width, left_panel_max_height};
    }

    NativeHudRect right_dock_rect(float viewport_width) const {
        const float w = std::min(right_dock_max_width, std::max(260.0f, viewport_width - margin * 2.0f));
        return {std::max(margin, viewport_width - margin - w), right_dock_top, w, right_dock_max_height};
    }

    NativeHudRect bottom_status_rect(float viewport_width, float viewport_height) const {
        return {
            margin,
            std::max(0.0f, viewport_height - margin - bottom_status_height),
            std::max(0.0f, viewport_width - margin * 2.0f),
            bottom_status_height
        };
    }
};

inline NativeHudLayoutMetrics ComputeNativeHudLayout(float viewport_width, float viewport_height) {
    const float w = std::max(800.0f, viewport_width);
    const float h = std::max(600.0f, viewport_height);

    NativeHudLayoutMetrics m{};
    m.compact = (w <= 1280.0f) || (h <= 768.0f);
    m.margin = m.compact ? 8.0f : 12.0f;
    // The native toolbar can wrap at compact widths. Reserve a second row so
    // construction and fleet overlays never cover the wrapped controls.
    m.top_bar_height = m.compact ? 84.0f : 44.0f;
    m.bottom_status_height = m.compact ? 96.0f : 100.0f;

    const float gap = m.compact ? 8.0f : 12.0f;
    m.left_panel_top = m.margin + m.top_bar_height + gap;
    m.right_dock_top = m.left_panel_top;

    const float available_vertical = std::max(220.0f, h - m.left_panel_top - m.bottom_status_height - m.margin - gap);
    m.left_panel_max_height = available_vertical;
    m.right_dock_max_height = available_vertical;

    // Reserve header + tabs + rotate/remove/cancel controls (~150px) inside the construction palette.
    m.palette_scroll_max_height = std::max(140.0f, m.left_panel_max_height - 165.0f);

    // Guarantee at least 16px horizontal clearance between left panel and right dock.
    const float min_center_gap = 16.0f;
    const float usable_width = std::max(400.0f, w - m.margin * 2.0f - min_center_gap);
    const float desired_left = m.compact ? 330.0f : 380.0f;
    const float desired_right = m.compact ? 410.0f : 480.0f;

    if (desired_left + desired_right <= usable_width) {
        m.left_panel_max_width = desired_left;
        m.right_dock_max_width = desired_right;
    } else {
        const float ratio = usable_width / (desired_left + desired_right);
        m.left_panel_max_width = std::floor(desired_left * ratio);
        m.right_dock_max_width = std::floor(desired_right * ratio);
    }

    m.depot_panel_max_width = m.right_dock_max_width;
    m.depot_panel_max_height = std::min(m.right_dock_max_height, m.compact ? 460.0f : 560.0f);
    m.depot_vehicles_max_height = std::max(72.0f, std::floor(m.depot_panel_max_height * 0.24f));
    m.depot_engines_max_height = std::max(120.0f, std::floor(m.depot_panel_max_height * 0.42f));
    m.fleet_list_max_height = std::clamp(std::floor(available_vertical * 0.28f), 96.0f, 220.0f);
    m.aircraft_panel_max_width = std::min(
        m.compact ? 460.0f : 560.0f,
        std::max(m.left_panel_max_width, std::floor(usable_width - m.right_dock_max_width)));
    m.top_bar_max_width = std::max(320.0f, w - m.margin * 2.0f);
    return m;
}

enum class NativeDepotDockFocus : uint8_t {
    Auto = 0,
    Depot = 1,
    Fleet = 2
};

/// Resolves which right-dock panel has foreground focus when Depot and Fleet could otherwise
/// stack vertically and clip below the viewport at 1280x720 or smaller.
inline NativeDepotDockFocus ResolveNativeDepotDockFocus(
    bool has_depot,
    bool has_right_fleet,
    NativeDepotDockFocus preferred) {
    if (has_depot && has_right_fleet) {
        return preferred == NativeDepotDockFocus::Fleet
            ? NativeDepotDockFocus::Fleet
            : NativeDepotDockFocus::Depot;
    }
    if (has_depot) return NativeDepotDockFocus::Depot;
    if (has_right_fleet) return NativeDepotDockFocus::Fleet;
    return NativeDepotDockFocus::Auto;
}

inline bool ShouldShowRightDockDepot(
    bool has_depot,
    bool has_right_fleet,
    NativeDepotDockFocus preferred) {
    return ResolveNativeDepotDockFocus(has_depot, has_right_fleet, preferred) == NativeDepotDockFocus::Depot;
}

inline bool ShouldShowRightDockFleet(
    bool has_depot,
    bool has_right_fleet,
    NativeDepotDockFocus preferred) {
    return ResolveNativeDepotDockFocus(has_depot, has_right_fleet, preferred) == NativeDepotDockFocus::Fleet;
}

inline bool IsTileMatchingSelectedDepot(const Ttd3dBridge::TileRecord& tile, uint8_t vehicle_type) {
    switch (vehicle_type) {
        case 0: // Train depot
            return (tile.feature_flags & 0x08) != 0;
        case 1: // Road / Tram depot
            return (tile.feature_flags & 0x10) != 0;
        case 2: // Ship depot
            return tile.tile_type == 6 && (tile.reserved & 0x07) == 3;
        case 3: // Aircraft hangar (airport station tile)
            return tile.tile_type == 5 && tile.station_type == 1;
        default:
            return false;
    }
}

inline bool IsRoadTypeTram(const Ttd3dBridge::RoadTypeRecord* road_types, size_t count, uint8_t road_type_id) {
    if (!road_types || count == 0) return false;
    for (size_t i = 0; i < count; ++i) {
        if (road_types[i].type == road_type_id) {
            return (road_types[i].flags & 0x04) != 0;
        }
    }
    return false;
}

inline bool IsEngineCompatibleWithDepot(
    const Ttd3dBridge::EngineRecord& engine,
    uint8_t depot_vehicle_type,
    bool has_selected_depot,
    bool depot_is_tram,
    const Ttd3dBridge::RoadTypeRecord* road_types,
    size_t road_type_count,
    int32_t train_sub_filter) {
    if (depot_vehicle_type == 0) {
        const bool is_wagon = (engine.flags & 0x01) != 0;
        if (train_sub_filter == 1) return !is_wagon; // Engines only
        if (train_sub_filter == 2) return is_wagon;  // Wagons only
        return true;
    }
    if (depot_vehicle_type == 1) {
        if (!has_selected_depot) return true;
        const bool engine_is_tram = IsRoadTypeTram(road_types, road_type_count, engine.reserved[1]);
        return engine_is_tram == depot_is_tram;
    }
    return true;
}

inline bool HasValidNativeFleetSelection(const Ttd3dBridge::VehicleRecord* vehicles, size_t vehicle_count,
    const Ttd3dBridge::VehicleDetailRecord* details, size_t detail_count, int32_t selected_id,
    uint8_t type, uint8_t company, bool has_company) {
    if (!has_company || selected_id < 0 || type > 3 || !vehicles || !details) return false;
    const uint32_t id = static_cast<uint32_t>(selected_id);
    const auto* vehicle = std::find_if(vehicles, vehicles + vehicle_count,
        [id](const auto& v) { return v.id == id; });
    if (vehicle == vehicles + vehicle_count || vehicle->vehicle_type != type || vehicle->owner != company) return false;
    if (type == 0 && (vehicle->role_flags & 0x01) == 0) return false;
    return std::any_of(details, details + detail_count, [id](const auto& detail) { return detail.id == id; });
}

inline bool CanSellNativeTrainPart(const Ttd3dBridge::VehicleRecord* vehicle,
    const Ttd3dBridge::VehicleDetailRecord* head, uint8_t company, bool has_company) {
    if (!has_company || !vehicle || vehicle->vehicle_type != 0 || vehicle->owner != company) return false;
    if ((vehicle->role_flags & 0x08) != 0) return true;
    return head && head->id == vehicle->consist_head_id && (head->state_flags & 0x10) != 0;
}

inline bool IsVehicleInSelectedDepot(
    const Ttd3dBridge::VehicleRecord& vehicle,
    const Ttd3dBridge::VehicleDetailRecord* detail,
    uint8_t depot_vehicle_type,
    int32_t depot_tile_x,
    int32_t depot_tile_y,
    uint8_t local_company,
    bool has_company) {
    if (!has_company || vehicle.owner != local_company) return false;
    if (vehicle.vehicle_type != depot_vehicle_type) return false;
    // Skip non-front articulated parts and attached wagons; keep front engines & free wagons.
    if (depot_vehicle_type == 0) {
        const bool is_front = (vehicle.role_flags & 0x01) != 0;
        const bool is_free_wagon = (vehicle.role_flags & 0x08) != 0;
        if (!is_front && !is_free_wagon) return false;
    } else if ((vehicle.role_flags & 0x02) != 0) {
        return false;
    }

    const bool stopped_in_depot = detail != nullptr && (detail->state_flags & 0x10) != 0;
    const int32_t veh_tile_x = vehicle.x / static_cast<int32_t>(Ttd3dBridge::WORLD_UNITS_PER_TILE);
    const int32_t veh_tile_y = vehicle.y / static_cast<int32_t>(Ttd3dBridge::WORLD_UNITS_PER_TILE);
    const int32_t dist = std::abs(veh_tile_x - depot_tile_x) + std::abs(veh_tile_y - depot_tile_y);
    const int32_t max_radius = (depot_vehicle_type == 3) ? 8 : (depot_vehicle_type == 2 ? 2 : 1);

    return stopped_in_depot && dist <= max_radius;
}

inline const char* FormatDepotKindLabel(uint8_t depot_vehicle_type, bool depot_is_tram) {
    switch (depot_vehicle_type) {
        case 0: return "Train Depot";
        case 1: return depot_is_tram ? "Tram Depot" : "Road Depot";
        case 2: return "Ship Depot";
        case 3: return "Aircraft Hangar";
        default: return "Depot";
    }
}

enum class NativeStatusHintKind : uint8_t {
    Inspect = 0,
    Build = 1,
    Remove = 2,
    OrderPick = 3,
    BuyVehicle = 4
};

inline const char* FormatNativeModeHint(NativeStatusHintKind kind, bool has_selected_depot) {
    switch (kind) {
        case NativeStatusHintKind::Build:
            return "Click or drag on the map to build | Hold Shift to quote cost | Shift+X rotates | Right-click/Esc cancels";
        case NativeStatusHintKind::Remove:
            return "Remove mode active: click/drag to remove | Hold Shift to quote | R toggles Remove | Right-click/Esc cancels";
        case NativeStatusHintKind::OrderPick:
            return "Order mode active: click 2+ stations/stops on the map to append orders | Click Start or Cancel when done";
        case NativeStatusHintKind::BuyVehicle:
            return has_selected_depot
                ? "Depot selected: click a compatible vehicle in the Depot panel to buy | Click Close or Esc when done"
                : "Select a vehicle engine in the Buy panel, then click your depot on the map (or click a depot directly)";
        case NativeStatusHintKind::Inspect:
        default:
            return "Click any Station, Depot, Airport, or Vehicle to inspect, or use the top toolbar to build.";
    }
}

inline bool IsDepotRenameSupported(uint8_t depot_vehicle_type, uint32_t tile_entity_id) {
    // Rail (0), Road/Tram (1), and Ship (2) depots use DepotID (uint16_t); Airports (3) use Station rename.
    return depot_vehicle_type <= 2 && tile_entity_id <= UINT16_MAX;
}

inline bool CanCloneOrShareOrders(int32_t dest_vehicle_id, int32_t source_vehicle_id, uint8_t clone_mode) {
    if (dest_vehicle_id < 0) return false;
    if (clone_mode == 2) return true; // Unshare operates on dest vehicle alone.
    if (clone_mode == 0 || clone_mode == 1) {
        return source_vehicle_id >= 0 && source_vehicle_id != dest_vehicle_id;
    }
    return false;
}

inline uint32_t NativeReliabilityToPercent(uint16_t raw_reliability) {
    // Matches OpenTTD ToPercent16: (raw * 101) >> 16, clamped to [0, 100].
    const uint32_t pct = (static_cast<uint32_t>(raw_reliability) * 101u) >> 16u;
    return pct > 100u ? 100u : pct;
}

} // namespace ttd3d::presentation
