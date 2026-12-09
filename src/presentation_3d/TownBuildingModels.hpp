#pragma once

#include "presentation_3d/PresentationTypes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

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

    /// Computes OpenTTD's leveled foundation elevation (GetTileMaxZ) from the
    /// four corner heights of a house tile.
    [[nodiscard]] static float ComputeLeveledFoundationZ(
        float z_north,
        float z_east,
        float z_south,
        float z_west) noexcept;

    /// Computes instance scale compatible with OpenTTD's native footprint bits
    /// (bit 0 = 2x X, bit 1 = 2x Y) and construction stage (0..3), preserving
    /// each archetype's authored vertical proportions and ground alignment.
    [[nodiscard]] static Vec3f ComputeInstanceScale(
        uint8_t footprint_bits,
        uint8_t construction_stage,
        float tile_size_cm = kReferenceTileSizeCm) noexcept;

    [[nodiscard]] static MeshData BuildMesh(TownBuildingArchetype archetype);
    [[nodiscard]] static MeshData BuildDetachedHomeMesh();
    [[nodiscard]] static MeshData BuildTerraceMesh();
    [[nodiscard]] static MeshData BuildManorMesh();
    [[nodiscard]] static MeshData BuildShopMesh();
    [[nodiscard]] static MeshData BuildWalkUpApartmentMesh();
    [[nodiscard]] static MeshData BuildGlazedLowRiseCommercialMesh();

    [[nodiscard]] static TownBuildingBounds ComputeBounds(const MeshData& mesh) noexcept;
};

}  // namespace ttd3d::presentation
