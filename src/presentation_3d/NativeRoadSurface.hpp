#pragma once

#include "presentation_3d/PresentationTypes.hpp"

#include <cstdint>

namespace ttd3d::presentation {

/**
 * Authoritative OpenTTD 16.0-RC2 RoadBit masks (third_party/openttd/src/road_type.h).
 *
 * Coordinate mapping in TtdGameWorldActor:
 *   Tile corners:
 *     North = (x,     y    ) -> local (u=0, v=0)
 *     West  = (x + 1, y    ) -> local (u=1, v=0)
 *     South = (x + 1, y + 1) -> local (u=1, v=1)
 *     East  = (x,     y + 1) -> local (u=0, v=1)
 *
 *   DiagDirection neighbor offsets (third_party/openttd/src/map.cpp):
 *     NW (bit 0, 0x01): ( 0, -1) -> -Y edge (v = 0.0, u = 0.5), corners North & West
 *     SW (bit 1, 0x02): (+1,  0) -> +X edge (u = 1.0, v = 0.5), corners West  & South
 *     SE (bit 2, 0x04): ( 0, +1) -> +Y edge (v = 1.0, u = 0.5), corners East  & South
 *     NE (bit 3, 0x08): (-1,  0) -> -X edge (u = 0.0, v = 0.5), corners North & East
 */
inline constexpr uint8_t kNativeRoadBitNW = 1u << 0u;  // 0x01, -Y edge
inline constexpr uint8_t kNativeRoadBitSW = 1u << 1u;  // 0x02, +X edge
inline constexpr uint8_t kNativeRoadBitSE = 1u << 2u;  // 0x04, +Y edge
inline constexpr uint8_t kNativeRoadBitNE = 1u << 3u;  // 0x08, -X edge
inline constexpr uint8_t kNativeRoadBitsY = kNativeRoadBitNW | kNativeRoadBitSE;  // 0x05
inline constexpr uint8_t kNativeRoadBitsX = kNativeRoadBitSW | kNativeRoadBitNE;  // 0x0A
inline constexpr uint8_t kNativeRoadBitsAll = 0x0Fu;

inline constexpr uint8_t kNativeInvalidRoadType = 63u;  // OpenTTD INVALID_ROADTYPE

// TileRecord::feature_flags bits published by third_party/openttd/src/ttd3d_bridge.cpp.
inline constexpr uint8_t kNativeRoadFeatureTram = 0x02u;
inline constexpr uint8_t kNativeRoadFeatureCrossing = 0x04u;
inline constexpr uint8_t kNativeRoadFeatureDepot = 0x10u;
inline constexpr uint8_t kNativeSurfaceSnow = 0x20u;
inline constexpr uint8_t kNativeSurfaceDesert = 0x40u;

// Road geometry dimensions in Unreal centimeters (1600 cm tile).
inline constexpr float kNativeRoadHalfWidthCm = 250.0f;       // 500 cm asphalt carriageway
inline constexpr float kNativeRoadCurbWidthCm = 42.0f;        // Raised stone curb top/bevel
inline constexpr float kNativeRoadCurbHeightCm = 8.0f;        // Height above asphalt top
inline constexpr float kNativeRoadFilletRadiusCm = 96.0f;     // Inner junction corner fillet
inline constexpr float kNativeRoadEdgeInsetCm = 18.0f;        // Shoulder stripe inset from asphalt edge
inline constexpr float kNativeRoadEdgeLineWidthCm = 12.0f;    // Shoulder stripe width
inline constexpr float kNativeRoadCenterDashWidthCm = 14.0f;  // Centerline dash width
inline constexpr float kNativeRoadEdgeLineZOffsetCm = 1.6f;   // Above asphalt top
inline constexpr float kNativeRoadCenterDashZOffsetCm = 2.0f; // Above asphalt top
inline constexpr float kNativeTramBedHalfWidthCm = 165.0f;    // Tram-only stone trackbed half-width
inline constexpr float kNativeTramRailGaugeHalfCm = 58.0f;    // Tram rail half-gauge
inline constexpr float kNativeTramRailWidthCm = 18.0f;        // Tram rail strip width
inline constexpr float kNativeTramRailZOffsetCm = 18.0f;      // Above road base Z (below +20 rail top)
inline constexpr float kNativeCrossingDeckExtraZCm = 9.5f;    // Above base Z (+52.5 cm: above +51 sleepers, below +63 rails)

struct NativeRoadTileInput {
    int32_t tile_x = 0;
    int32_t tile_y = 0;
    float tile_size_cm = 1600.0f;
    float base_z_offset_cm = 43.0f;  // rail_height_cm + ballast_height_cm

    // Corner terrain heights in Unreal centimeters.
    float z_north = 0.0f;  // (0, 0)
    float z_east = 0.0f;   // (0, 1)
    float z_south = 0.0f;  // (1, 1)
    float z_west = 0.0f;   // (1, 0)

    uint8_t road_bits = 0u;        // TileRecord::road_bits (union of road and tram bits)
    uint8_t tram_bits = 0u;        // TileRecord::signal_reserved & 0x0F when kNativeRoadFeatureTram set
    uint8_t rail_track_bits = 0u;  // TileRecord::rail_track_bits (non-zero on level crossings)
    uint8_t road_type = 0u;        // TileRecord::road_type (kNativeInvalidRoadType for tram-only)
    uint8_t feature_flags = 0u;    // TileRecord::feature_flags
    bool is_town_owned = false;    // (TileRecord::parent_id & ROAD_PARENT_TOWN_OWNED_FLAG) != 0
};

struct NativeRoadEdgePoint {
    Vec2f local_uv{};
    Vec2f dir_xy{};
    float ground_z = 0.0f;
};

/**
 * Samples the exact piecewise-linear terrain surface height used by NativeTerrainMesh,
 * which triangulates each tile along the North(0,0)-South(1,1) diagonal:
 *   u >= v -> triangle North(0,0)-West(1,0)-South(1,1)
 *   v >= u -> triangle North(0,0)-South(1,1)-East(0,1)
 *
 * Guarantees exact continuity across all four tile boundaries (u=0, u=1, v=0, v=1)
 * and zero penetration below the terrain ridge on non-coplanar slopes.
 */
[[nodiscard]] constexpr float SampleNativeTileTerrainZ(
    float u,
    float v,
    float z_north,
    float z_east,
    float z_south,
    float z_west) noexcept {
    if (u >= v) {
        return z_north + u * (z_west - z_north) + v * (z_south - z_west);
    }
    return z_north + v * (z_east - z_north) + u * (z_south - z_east);
}

/**
 * Returns the authoritative tile-edge midpoint, outward unit direction, and ground Z
 * for an OpenTTD RoadBit index (0=NW, 1=SW, 2=SE, 3=NE).
 */
[[nodiscard]] constexpr NativeRoadEdgePoint ResolveNativeRoadBitEdge(
    uint8_t bit_index,
    float z_north,
    float z_east,
    float z_south,
    float z_west) noexcept {
    switch (bit_index & 3u) {
        case 0u:  // RoadBit::NW -> -Y edge between North(0,0) and West(1,0)
            return {{0.5f, 0.0f}, {0.0f, -1.0f}, 0.5f * (z_north + z_west)};
        case 1u:  // RoadBit::SW -> +X edge between West(1,0) and South(1,1)
            return {{1.0f, 0.5f}, {1.0f, 0.0f}, 0.5f * (z_west + z_south)};
        case 2u:  // RoadBit::SE -> +Y edge between East(0,1) and South(1,1)
            return {{0.5f, 1.0f}, {0.0f, 1.0f}, 0.5f * (z_east + z_south)};
        default:  // RoadBit::NE -> -X edge between North(0,0) and East(0,1)
            return {{0.0f, 0.5f}, {-1.0f, 0.0f}, 0.5f * (z_north + z_east)};
    }
}

[[nodiscard]] constexpr bool IsNativeRoadStraightY(uint8_t bits) noexcept {
    return (bits & kNativeRoadBitsAll) == kNativeRoadBitsY;
}

[[nodiscard]] constexpr bool IsNativeRoadStraightX(uint8_t bits) noexcept {
    return (bits & kNativeRoadBitsAll) == kNativeRoadBitsX;
}

[[nodiscard]] constexpr bool IsNativeRoadLevelCrossing(const NativeRoadTileInput& tile) noexcept {
    return (tile.feature_flags & kNativeRoadFeatureCrossing) != 0u ||
           (tile.rail_track_bits != 0u && (tile.road_bits & kNativeRoadBitsAll) != 0u);
}

[[nodiscard]] constexpr bool HasNativePavedRoadSurface(const NativeRoadTileInput& tile) noexcept {
    return tile.road_type != kNativeInvalidRoadType;
}

/**
 * Appends 3D road surface geometry (continuous asphalt deck, junction corner fillets,
 * raised stone curbs, restrained shoulder/center markings, level-crossing apron/stop bars,
 * or tram-only trackbed) into out_road_mesh, and any tram rails into out_tram_rail_mesh.
 *
 * Uses Unreal's front-face triangle winding convention matching AppendNativeTriangle.
 */
void AppendNativeRoadTileSurface(
    const NativeRoadTileInput& tile,
    MeshData& out_road_mesh,
    MeshData* out_tram_rail_mesh = nullptr);

}  // namespace ttd3d::presentation
