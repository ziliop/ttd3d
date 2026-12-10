#pragma once

#include "presentation_3d/PresentationTypes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace ttd3d::presentation {

enum class TownBuildingArchetype : uint8_t {
    DetachedHome = 0,
    Terrace = 1,
    Manor = 2,
    Shop = 3,
    WalkUpApartment = 4,
    GlazedLowRiseCommercial = 5,
};

inline constexpr size_t kTownBuildingArchetypeCount = 6u;

inline constexpr std::array<TownBuildingArchetype, kTownBuildingArchetypeCount> kAllTownBuildingArchetypes = {
    TownBuildingArchetype::DetachedHome,
    TownBuildingArchetype::Terrace,
    TownBuildingArchetype::Manor,
    TownBuildingArchetype::Shop,
    TownBuildingArchetype::WalkUpApartment,
    TownBuildingArchetype::GlazedLowRiseCommercial,
};

enum class NativeTownVisualKind : uint8_t {
    Building = 0,
    Stadium = 1,
    Church = 2,
    Statue = 3,
    Fountain = 4,
    Park = 5,
    OfficeTower = 6,
    TallFlats = 7,
};

struct TownBuildingBounds {
    Vec3f min_point{};
    Vec3f max_point{};

    [[nodiscard]] constexpr Vec3f Size() const noexcept {
        return max_point - min_point;
    }
};

struct TownSlopeFoundation {
    float center_z = 0.0f;
    float size_x = 0.0f;
    float size_y = 0.0f;
    float size_z = 0.0f;
    Vec3f color{};
};

struct TownFoundationTileCorners {
    std::array<float, 4> z{}; // north, east, south, west corner elevations
};

class TownBuildingModels {
public:
    /// Reference native OpenTTD tile size in Unreal centimeters (16 m).
    static constexpr float kReferenceTileSizeCm = 1600.0f;

    /// Deterministically maps an authoritative OpenTTD native HouseID to one of
    /// the six vanilla town-building archetypes. Vanilla OpenTTD 16.0-RC2 house
    /// IDs (0..109) are mapped semantically; higher or custom IDs fall back
    /// deterministically across all six archetypes.
    [[nodiscard]] static TownBuildingArchetype SelectArchetypeForNativeHouseId(uint32_t native_house_id) noexcept;

    /// Classifies an authoritative OpenTTD native house tile into its top-level
    /// 3D visual dispatch category (stadium, church, town statue, town fountain,
    /// town park, tall office tower, tall residential flats, or general building
    /// archetype).
    [[nodiscard]] static NativeTownVisualKind SelectNativeTownVisualKind(
        uint32_t native_house_id,
        bool is_stadium,
        bool is_church) noexcept;

    /// Computes OpenTTD's 2-bit per-tile visual variant hash
    /// (TileHash2Bit(tile_x * 16, tile_y * 16) in src/tile_map.h).
    [[nodiscard]] static uint8_t ComputeNativeTileVariant2Bit(
        uint32_t tile_x,
        uint32_t tile_y) noexcept;

    /// Returns true if an authoritative OpenTTD vanilla HouseID (0..109) has a
    /// non-zero building sprite in _town_draw_tile_data at the given
    /// construction stage (0..3) and 2-bit tile hash variant (0..3).
    /// Custom/NewGRF IDs (>= 110) deterministically return true.
    [[nodiscard]] static bool HasVisibleBuildingGeometryAtStage(
        uint32_t native_house_id,
        uint8_t construction_stage,
        uint8_t tile_variant_2bit) noexcept;

    /// Returns true if an authoritative OpenTTD vanilla HouseID (0..109) has a
    /// non-zero building sprite in at least one tile variant at the given
    /// construction stage (0..3). Returns false only when all 4 tile variants
    /// have building.sprite == 0. Custom/NewGRF IDs (>= 110) return true.
    [[nodiscard]] static bool HasVisibleBuildingGeometryAtStage(
        uint32_t native_house_id,
        uint8_t construction_stage) noexcept;

    /// Computes OpenTTD's leveled foundation elevation (GetTileMaxZ) from the
    /// four corner heights of a house tile.
    [[nodiscard]] static float ComputeLeveledFoundationZ(
        float z_north,
        float z_east,
        float z_south,
        float z_west) noexcept;

    /// Computes one connected presentation skirt beneath a native house's full
    /// footprint. Requires one corner record per footprint tile; incomplete
    /// native snapshots yield no skirt instead of truncated support geometry.
    [[nodiscard]] static TownSlopeFoundation ComputeSlopeFoundation(
        uint8_t footprint_bits,
        float house_level_z,
        std::span<const TownFoundationTileCorners> tile_corners,
        float tile_size_cm = kReferenceTileSizeCm) noexcept;

    /// Computes instance scale compatible with OpenTTD's native footprint bits
    /// (bit 0 = 2x X, bit 1 = 2x Y) and construction stage (0..3), preserving
    /// each archetype's authored vertical proportions and ground alignment.
    [[nodiscard]] static Vec3f ComputeInstanceScale(
        uint8_t footprint_bits,
        uint8_t construction_stage,
        float tile_size_cm = kReferenceTileSizeCm) noexcept;

    [[nodiscard]] static MeshData BuildMesh(TownBuildingArchetype archetype);
    /// Builds a thin overlay over exposed upward-facing surfaces of a vanilla
    /// town-building mesh, using vertex color so native snow regions can render
    /// roof and ledge accumulation without changing the authoritative tile.
    [[nodiscard]] static MeshData BuildSnowCover(const MeshData& building_mesh);
    [[nodiscard]] static MeshData BuildDetachedHomeMesh();
    [[nodiscard]] static MeshData BuildTerraceMesh();
    [[nodiscard]] static MeshData BuildManorMesh();
    [[nodiscard]] static MeshData BuildShopMesh();
    [[nodiscard]] static MeshData BuildWalkUpApartmentMesh();
    [[nodiscard]] static MeshData BuildGlazedLowRiseCommercialMesh();

    [[nodiscard]] static TownBuildingBounds ComputeBounds(const MeshData& mesh) noexcept;
};

}  // namespace ttd3d::presentation
