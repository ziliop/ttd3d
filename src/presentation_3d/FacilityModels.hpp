#pragma once

#include "presentation_3d/PresentationTypes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace ttd3d::presentation {

/// Readable vanilla fallback 3D archetypes for OpenTTD airports and heliports.
/// NewGRF airports are mapped to the closest non-distorting fallback archetype
/// using authoritative AirportRecord dimensions and TileRecord rotation; this
/// does not attempt per-NewGRF exact sprite/tile geometry reconstruction.
enum class AirportArchetype : uint8_t {
    SmallAirfield = 0,       // Ref 4x3 (AT_SMALL=0 Country 4x3, AT_COMMUTER=5 Commuter 5x4)
    CityAirport = 1,         // Ref 6x6 (AT_LARGE=1 City 6x6, AT_METROPOLITAN=3 Metropolitan 6x6)
    InternationalHub = 2,    // Ref 7x7 (AT_INTERNATIONAL=4 International 7x7)
    IntercontinentalHub = 3, // Ref 9x11 (AT_INTERCON=7 Intercontinental 9x11)
    Heliport = 4,            // Ref 1x1 (AT_HELIPORT=2; no runway)
    Helidepot = 5,           // Ref 2x2 (AT_HELIDEPOT=6; no runway)
    Helistation = 6,         // Ref 4x2 (AT_HELISTATION=8; no runway)
    OilRig = 7,              // Ref 1x1 (AT_OILRIG=9 / StationType::Oilrig; offshore rig with derrick & helipad, no runway)
};

inline constexpr size_t kAirportArchetypeCount = 8u;

inline constexpr std::array<AirportArchetype, kAirportArchetypeCount> kAllAirportArchetypes = {
    AirportArchetype::SmallAirfield,
    AirportArchetype::CityAirport,
    AirportArchetype::InternationalHub,
    AirportArchetype::IntercontinentalHub,
    AirportArchetype::Heliport,
    AirportArchetype::Helidepot,
    AirportArchetype::Helistation,
    AirportArchetype::OilRig,
};

struct AirportArchetypeSpec {
    AirportArchetype archetype = AirportArchetype::SmallAirfield;
    uint8_t ref_size_x = 4;
    uint8_t ref_size_y = 3;
    bool has_runway = true;
};

struct TileSpan2D {
    uint8_t size_x = 1;
    uint8_t size_y = 1;
};

struct TileOffset2D {
    int32_t dx = 0;
    int32_t dy = 0;
};

struct FacilityBounds {
    Vec3f min_point{};
    Vec3f max_point{};

    [[nodiscard]] constexpr Vec3f Size() const noexcept {
        return max_point - min_point;
    }
};

struct AirportObservedBounds {
    int32_t min_tile_x = 0;
    int32_t min_tile_y = 0;
    int32_t max_tile_x = 0;
    int32_t max_tile_y = 0;
    float ground_z_cm = 0.0f;
};

struct AirportPlacementInput {
    uint8_t native_airport_type = 0;   // TileRecord::raw_type (OpenTTD AirportTypes)
    uint8_t native_rotation = 0;       // TileRecord::reserved (OpenTTD Direction: N=0, E=2, S=4, W=6)
    uint8_t catalog_size_x = 0;        // AirportRecord::size_x (0 if catalog entry missing)
    uint8_t catalog_size_y = 0;        // AirportRecord::size_y (0 if catalog entry missing)
    AirportObservedBounds observed{};  // Bounding box of observed airport tiles for this station
    bool has_station_entity_tile = false;
    int32_t station_entity_tile_x = 0; // NativeEntityRecord::tile_x (station->xy)
    int32_t station_entity_tile_y = 0; // NativeEntityRecord::tile_y (station->xy)
    float tile_size_cm = 1600.0f;
};

struct AirportPlacement {
    AirportArchetype archetype = AirportArchetype::SmallAirfield;
    int32_t anchor_tile_x = 0;
    int32_t anchor_tile_y = 0;
    TileSpan2D unrotated_tiles{4, 3};  // OpenTTD AirportSpec (size_x, size_y) in Direction::N
    TileSpan2D placed_tiles{4, 3};     // Map tile extent after E/W rotation swap
    Vec3f world_center{};              // Unreal world center of placed_tiles at ground_z_cm
    float yaw_deg = 0.0f;              // Unreal Z-yaw (N=0, E=270, S=180, W=90)
    Vec3f scale{1.0f, 1.0f, 1.0f};     // Undistorted local XY scale (scale.x == scale.y) + bounded Z scale
};

struct DockPlacementInput {
    int32_t tile_x = 0;
    int32_t tile_y = 0;
    uint8_t slope = 0;                 // TileRecord::slope (inclined for land part, 0 for water part)
    uint8_t native_direction = 0;      // TileRecord::reserved (DiagDirection 0..3 on land part)
    uint8_t corner_north_height = 0;
    uint8_t corner_east_height = 0;
    uint8_t corner_south_height = 0;
    uint8_t corner_west_height = 0;
    float tile_size_cm = 1600.0f;
    float height_step_cm = 200.0f;
};

struct DockPlacement {
    bool should_render = false;        // True only for the sloped land anchor tile (skips flat water part)
    uint8_t diag_direction = 0;        // OpenTTD DiagDirection: NE=0, SE=1, SW=2, NW=3
    int32_t water_tile_x = 0;          // Adjacent water tile X (land_x + dx)
    int32_t water_tile_y = 0;          // Adjacent water tile Y (land_y + dy)
    Vec3f world_origin{};              // Land tile XY center at water-level Z (min corner height)
    float yaw_deg = 0.0f;              // Unreal Z-yaw (NE=180, SE=90, SW=0, NW=270)
    Vec3f scale{1.0f, 1.0f, 1.0f};
};

class FacilityModels {
public:
    static constexpr float kReferenceTileSizeCm = 1600.0f;
    static constexpr float kReferenceHeightStepCm = 200.0f;
    static constexpr uint8_t kOpenTtdAirportTypeOilRig = 9u;     // OpenTTD AT_OILRIG
    static constexpr uint8_t kOpenTtdStationTypeAirport = 1u;    // OpenTTD StationType::Airport
    static constexpr uint8_t kOpenTtdStationTypeOilRig = 4u;     // OpenTTD StationType::Oilrig
    static constexpr uint8_t kOpenTtdStationTypeDock = 5u;       // OpenTTD StationType::Dock
    static constexpr uint8_t kOpenTtdIndustryTypeOilRig = 5u;    // OpenTTD IT_OIL_RIG

    /// Returns static archetype reference dimensions and runway flag.
    [[nodiscard]] static AirportArchetypeSpec GetAirportArchetypeSpec(AirportArchetype archetype) noexcept;

    /// Returns OpenTTD 16.0-RC2 vanilla unrotated (size_x, size_y) for types 0..9,
    /// or {0, 0} for unknown/NewGRF types (>= 10).
    [[nodiscard]] static TileSpan2D VanillaAirportUnrotatedTiles(uint8_t native_airport_type) noexcept;

    /// Matches OpenTTD 16.0-RC2 station_cmd.cpp / newgrf_airport.cpp:
    /// dimensions swap iff rotation is Direction::E (2) or Direction::W (6).
    [[nodiscard]] static bool DoesAirportRotationSwapDimensions(uint8_t native_rotation) noexcept;

    /// Maps OpenTTD airport rotation (Direction N=0, E=2, S=4, W=6) to Unreal Z-yaw
    /// matching Airport::GetRotatedTileFromOffset and RotateAirportMovingData:
    /// N=0 -> 0 deg, E=2 -> 270 deg, S=4 -> 180 deg, W=6 -> 90 deg.
    [[nodiscard]] static float AirportRotationToUnrealYawDeg(uint8_t native_rotation) noexcept;

    /// Returns placed (map-aligned) tile extent for unrotated dimensions and rotation.
    [[nodiscard]] static TileSpan2D ComputePlacedAirportTiles(
        TileSpan2D unrotated_tiles,
        uint8_t native_rotation) noexcept;

    /// Resolves unrotated (size_x, size_y) from AirportRecord catalog, vanilla table,
    /// or observed tile bounding box fallback.
    [[nodiscard]] static TileSpan2D ResolveAirportUnrotatedTiles(const AirportPlacementInput& input) noexcept;

    /// Selects a readable fallback archetype from authoritative native type and unrotated footprint.
    [[nodiscard]] static AirportArchetype SelectAirportArchetype(
        uint8_t native_airport_type,
        TileSpan2D unrotated_tiles) noexcept;

    /// Computes uniform XY (aspect-preserving, non-overflowing) and bounded Z instance scale.
    [[nodiscard]] static Vec3f ComputeAirportInstanceScale(
        AirportArchetype archetype,
        TileSpan2D unrotated_tiles,
        float tile_size_cm = kReferenceTileSizeCm) noexcept;

    /// Computes complete airport anchor, placed footprint, world center, yaw, archetype, and scale.
    [[nodiscard]] static AirportPlacement ComputeAirportPlacement(const AirportPlacementInput& input) noexcept;

    /// Returns true iff OpenTTD TileRecord::slope is one of the four inclined coastal slopes
    /// accepted by CmdBuildDock (SLOPE_SW=0x03, SLOPE_SE=0x06, SLOPE_NW=0x09, SLOPE_NE=0x0C).
    [[nodiscard]] static bool IsDockLandTileSlope(uint8_t slope) noexcept;

    /// Returns OpenTTD TileOffsByDiagDir offset from dock land tile to dock water tile:
    /// NE(0)=(-1,0), SE(1)=(0,+1), SW(2)=(+1,0), NW(3)=(0,-1).
    [[nodiscard]] static TileOffset2D DockDirectionTileOffset(uint8_t diag_direction) noexcept;

    /// Maps OpenTTD DiagDirection (waterward direction of a dock) to Unreal Z-yaw for a
    /// dock mesh authored with its landward abutment in -X and waterward pier in +X:
    /// NE(0)->180 deg (-X), SE(1)->90 deg (+Y), SW(2)->0 deg (+X), NW(3)->270 deg (-Y).
    [[nodiscard]] static float DockDirectionToUnrealYawDeg(uint8_t diag_direction) noexcept;

    /// Computes dock render eligibility (land anchor tile only), world origin at water-level Z,
    /// adjacent water tile coordinates, yaw, and scale.
    [[nodiscard]] static DockPlacement ComputeDockPlacement(const DockPlacementInput& input) noexcept;

    /// Builds deterministic, UE5-wound procedural meshes for docks and airport archetypes.
    [[nodiscard]] static MeshData BuildDockMesh();
    [[nodiscard]] static MeshData BuildAirportMesh(AirportArchetype archetype);

    [[nodiscard]] static FacilityBounds ComputeBounds(const MeshData& mesh) noexcept;
};

}  // namespace ttd3d::presentation
