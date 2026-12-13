#pragma once

#include <cstdint>

namespace ttd3d::presentation {

inline constexpr uint32_t kNativeQuoteOnlyFlag = 1u << 16;
inline constexpr uint32_t kNativeJoinAdjacentFlag = 1u << 17;
inline constexpr uint32_t kNativeRemoveRoadFlag = 1u << 18;
inline constexpr uint32_t kNativeDiagonalFlag = 1u << 19;

enum class NativeCloneOrderMode : uint8_t {
    Share = 0,
    Copy = 1,
    Unshare = 2,
};

struct NativeRailArg {
    uint8_t track = 0;
    uint8_t rail_type = 0;
    bool quote_only = false;
};

struct NativeRoadArg {
    uint8_t axis = 0;
    uint8_t road_type = 0;
    bool quote_only = false;
};

inline constexpr uint32_t kNativeRoadStopDriveThroughFlag = 1u << 3;

struct NativeBuildRoadStopArg {
    bool is_truck = false;
    uint8_t direction = 0;
    bool is_drive_through = false;
    uint8_t road_type = 0;
    bool quote_only = false;
};

constexpr uint32_t PackBuildRoadStopArg(bool is_truck, uint8_t direction, bool is_drive_through,
                                        uint8_t road_type, bool quote_only) noexcept {
    return (is_truck ? 1u : 0u) |
           ((static_cast<uint32_t>(direction) & 3u) << 1) |
           (is_drive_through ? kNativeRoadStopDriveThroughFlag : 0u) |
           (static_cast<uint32_t>(road_type) << 8) |
           (quote_only ? kNativeQuoteOnlyFlag : 0u);
}

constexpr bool TryUnpackBuildRoadStopArg(uint32_t packed, uint8_t max_road_types, bool road_type_is_tram,
                                         NativeBuildRoadStopArg& out) noexcept {
    const uint8_t road_type = static_cast<uint8_t>((packed >> 8) & 0xFFu);
    if (road_type >= max_road_types) {
        return false;
    }
    out.is_truck = (packed & 1u) != 0;
    out.direction = static_cast<uint8_t>((packed >> 1) & 3u);
    out.is_drive_through = ((packed & kNativeRoadStopDriveThroughFlag) != 0) || road_type_is_tram;
    out.road_type = road_type;
    out.quote_only = (packed & kNativeQuoteOnlyFlag) != 0;
    return true;
}

struct NativeRemoveRoadStopArg {
    bool is_truck = false;
    bool remove_road = false;
    bool quote_only = false;
};

struct NativeRoadWaypointArg {
    uint8_t axis = 0;
    bool adjacent = false;
    bool quote_only = false;
};

struct NativeCloneOrderArg {
    uint16_t source_vehicle_id = 0;
    NativeCloneOrderMode mode = NativeCloneOrderMode::Share;
};

struct NativeMassStartStopArg {
    bool do_start = false;
    bool vehicle_list_window = false;
    uint8_t vehicle_type = 0; // 0=Train, 1=Road, 2=Ship, 3=Aircraft
};

struct NativeObjectAreaArg {
    uint16_t object_type = 0;
    uint8_t view = 0;
    bool diagonal = false;
    bool quote_only = false;
};

constexpr bool IsValidRailTrack(uint8_t track) noexcept {
    return track < 6;
}

constexpr bool IsValidAxis(uint8_t axis) noexcept {
    return axis < 2;
}

constexpr bool IsValidVehicleType(uint8_t vehicle_type) noexcept {
    return vehicle_type < 4;
}

constexpr uint32_t PackNativeRailArg(uint8_t track, uint8_t rail_type, bool quote_only) noexcept {
    return static_cast<uint32_t>(track) |
           (static_cast<uint32_t>(rail_type) << 8) |
           (quote_only ? kNativeQuoteOnlyFlag : 0u);
}

constexpr bool TryUnpackNativeRailArg(uint32_t packed, uint8_t max_rail_types, NativeRailArg& out) noexcept {
    const uint8_t track = static_cast<uint8_t>(packed & 0xFFu);
    const uint8_t rail_type = static_cast<uint8_t>((packed >> 8) & 0xFFu);
    if (!IsValidRailTrack(track) || rail_type >= max_rail_types) {
        return false;
    }
    out.track = track;
    out.rail_type = rail_type;
    out.quote_only = (packed & kNativeQuoteOnlyFlag) != 0;
    return true;
}

constexpr uint32_t PackNativeRoadArg(uint8_t axis, uint8_t road_type, bool quote_only) noexcept {
    return static_cast<uint32_t>(axis) |
           (static_cast<uint32_t>(road_type) << 8) |
           (quote_only ? kNativeQuoteOnlyFlag : 0u);
}

constexpr bool TryUnpackNativeRoadArg(uint32_t packed, uint8_t max_road_types, NativeRoadArg& out) noexcept {
    const uint8_t axis = static_cast<uint8_t>(packed & 0xFFu);
    const uint8_t road_type = static_cast<uint8_t>((packed >> 8) & 0xFFu);
    if (!IsValidAxis(axis) || road_type >= max_road_types) {
        return false;
    }
    out.axis = axis;
    out.road_type = road_type;
    out.quote_only = (packed & kNativeQuoteOnlyFlag) != 0;
    return true;
}

constexpr uint32_t PackRemoveRoadStopArg(bool is_truck, bool remove_road, bool quote_only) noexcept {
    return (is_truck ? 1u : 0u) |
           (remove_road ? kNativeRemoveRoadFlag : 0u) |
           (quote_only ? kNativeQuoteOnlyFlag : 0u);
}

constexpr NativeRemoveRoadStopArg UnpackRemoveRoadStopArg(uint32_t packed) noexcept {
    return NativeRemoveRoadStopArg{
        (packed & 1u) != 0,
        (packed & kNativeRemoveRoadFlag) != 0,
        (packed & kNativeQuoteOnlyFlag) != 0,
    };
}

constexpr uint32_t PackRoadWaypointArg(uint8_t axis, bool adjacent, bool quote_only) noexcept {
    return static_cast<uint32_t>(axis & 1u) |
           (adjacent ? kNativeJoinAdjacentFlag : 0u) |
           (quote_only ? kNativeQuoteOnlyFlag : 0u);
}

constexpr bool TryUnpackRoadWaypointArg(uint32_t packed, NativeRoadWaypointArg& out) noexcept {
    const uint8_t axis = static_cast<uint8_t>(packed & 0xFFu);
    if (!IsValidAxis(axis)) {
        return false;
    }
    out.axis = axis;
    out.adjacent = (packed & kNativeJoinAdjacentFlag) != 0;
    out.quote_only = (packed & kNativeQuoteOnlyFlag) != 0;
    return true;
}

constexpr uint32_t PackCloneOrderArg(uint16_t source_vehicle_id, NativeCloneOrderMode mode) noexcept {
    return static_cast<uint32_t>(source_vehicle_id) |
           (static_cast<uint32_t>(static_cast<uint8_t>(mode)) << 16);
}

constexpr bool TryUnpackCloneOrderArg(uint32_t packed, NativeCloneOrderArg& out) noexcept {
    const uint32_t raw_mode = (packed >> 16) & 0xFFu;
    if (raw_mode > static_cast<uint32_t>(NativeCloneOrderMode::Unshare)) {
        return false;
    }
    out.source_vehicle_id = static_cast<uint16_t>(packed & 0xFFFFu);
    out.mode = static_cast<NativeCloneOrderMode>(raw_mode);
    return true;
}

constexpr uint32_t PackMassStartStopArg(bool do_start, bool vehicle_list_window, uint8_t vehicle_type) noexcept {
    return (do_start ? 1u : 0u) |
           (vehicle_list_window ? 2u : 0u) |
           (static_cast<uint32_t>(vehicle_type) << 8);
}

constexpr bool TryUnpackMassStartStopArg(uint32_t packed, NativeMassStartStopArg& out) noexcept {
    const uint8_t vehicle_type = static_cast<uint8_t>((packed >> 8) & 0xFFu);
    if (!IsValidVehicleType(vehicle_type)) {
        return false;
    }
    out.do_start = (packed & 1u) != 0;
    out.vehicle_list_window = (packed & 2u) != 0;
    out.vehicle_type = vehicle_type;
    return true;
}

constexpr uint32_t PackObjectAreaArg(uint16_t object_type, uint8_t view, bool diagonal, bool quote_only) noexcept {
    return static_cast<uint32_t>(object_type) |
           (static_cast<uint32_t>(view & 0x0Fu) << 20) |
           (diagonal ? kNativeDiagonalFlag : 0u) |
           (quote_only ? kNativeQuoteOnlyFlag : 0u);
}

constexpr NativeObjectAreaArg UnpackObjectAreaArg(uint32_t packed) noexcept {
    return NativeObjectAreaArg{
        static_cast<uint16_t>(packed & 0xFFFFu),
        static_cast<uint8_t>((packed >> 20) & 0x0Fu),
        (packed & kNativeDiagonalFlag) != 0,
        (packed & kNativeQuoteOnlyFlag) != 0,
    };
}

} // namespace ttd3d::presentation
