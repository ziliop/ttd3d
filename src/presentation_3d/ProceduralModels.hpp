#pragma once

#include "presentation_3d/PresentationTypes.hpp"

#include <cstdint>

namespace ttd3d::presentation {

enum class NativeTreeFamily : uint8_t {
    TemperateDeciduous = 0,
    Broadleaf = 1,
    Dying = 2,
    Dead = 3,
    Conifer = 4,
    Palm = 5,
    Cactus = 6,
};

class ProceduralModels {
public:
    static constexpr uint32_t kNativeTreeFamilyCount = 7u;
    static constexpr uint32_t kTreeVariantCount = 3u;

    [[nodiscard]] static NativeTreeFamily SelectNativeTreeFamily(
        uint32_t tree_type,
        uint32_t growth_stage,
        bool is_desert_surface,
        bool is_rainforest_surface) noexcept;
    [[nodiscard]] static uint32_t SelectNativeTreeVariant(
        uint32_t tree_type,
        int32_t tile_x,
        int32_t tile_y,
        uint32_t tree_index) noexcept;
    [[nodiscard]] static MeshData BuildNativeTreeMesh(
        NativeTreeFamily family,
        uint32_t variant = 0);

    [[nodiscard]] static MeshData BuildLocomotiveMesh(uint8_t model_id = 0);
    [[nodiscard]] static MeshData BuildWagonMesh(uint8_t cargo_slot = 1);
    [[nodiscard]] static MeshData BuildDepotMesh();
    [[nodiscard]] static MeshData BuildStationMesh(MeshData* ground = nullptr);
    [[nodiscard]] static MeshData BuildWaypointMarkerMesh();
    [[nodiscard]] static MeshData BuildDockMesh();
    [[nodiscard]] static MeshData BuildAirportMesh();
    [[nodiscard]] static MeshData BuildSignalPostMesh(bool green_aspect);
    [[nodiscard]] static MeshData BuildPathSignalPostMesh(bool green_aspect);
    [[nodiscard]] static MeshData BuildSemaphoreSignalMesh(bool green_aspect);
    [[nodiscard]] static MeshData BuildBuoyMesh();
    [[nodiscard]] static MeshData BuildLevelCrossingMesh();
    [[nodiscard]] static MeshData BuildTownHouseMesh(uint32_t variant = 0);
    [[nodiscard]] static MeshData BuildIndustryMesh(uint8_t cargo_slot = 1);
    [[nodiscard]] static MeshData BuildTreeMesh(uint32_t variant = 0);
    [[nodiscard]] static MeshData BuildConiferTreeMesh(uint32_t variant = 0);
    [[nodiscard]] static MeshData BuildPalmTreeMesh(uint32_t variant = 0);
    [[nodiscard]] static MeshData BuildCactusTreeMesh(uint32_t variant = 0);
    [[nodiscard]] static MeshData BuildBusMesh();
    [[nodiscard]] static MeshData BuildTruckMesh(uint8_t cargo_slot = 1);
    [[nodiscard]] static MeshData BuildShipMesh();
    [[nodiscard]] static MeshData BuildAircraftMesh();
    [[nodiscard]] static MeshData BuildRoadDepotMesh(MeshData* ground = nullptr);
    [[nodiscard]] static MeshData BuildHQMesh(MeshData* ground = nullptr);
    [[nodiscard]] static MeshData BuildMapObjectMesh(uint16_t native_type, MeshData* ground = nullptr);
    [[nodiscard]] static MeshData BuildStadiumMesh(MeshData* ground = nullptr);
    [[nodiscard]] static MeshData BuildOfficeTowerMesh();
    [[nodiscard]] static MeshData BuildChurchMesh();
    [[nodiscard]] static MeshData BuildShedPlotMesh();
    [[nodiscard]] static MeshData BuildTownFountainMesh();
    [[nodiscard]] static MeshData BuildTownParkMesh();
    [[nodiscard]] static MeshData BuildTallFlatsMesh();
    [[nodiscard]] static MeshData BuildBroadleafTreeMesh(uint32_t variant = 0);
    [[nodiscard]] static MeshData BuildDyingTreeMesh(uint32_t variant = 0);
    [[nodiscard]] static MeshData BuildDeadTreeMesh(uint32_t variant = 0);
    [[nodiscard]] static MeshData BuildBusStopMesh(MeshData* ground = nullptr);
    [[nodiscard]] static MeshData BuildTruckStopMesh(MeshData* ground = nullptr);
    [[nodiscard]] static MeshData BuildDriveThroughBusStopMesh(MeshData* ground = nullptr);
    [[nodiscard]] static MeshData BuildDriveThroughTruckStopMesh(MeshData* ground = nullptr);
};

}  // namespace ttd3d::presentation
