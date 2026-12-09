#pragma once

#include "presentation_3d/PresentationTypes.hpp"

#include <cstdint>

namespace ttd3d::presentation {

class ProceduralModels {
public:
    [[nodiscard]] static MeshData BuildLocomotiveMesh(uint8_t model_id = 0);
    [[nodiscard]] static MeshData BuildWagonMesh(uint8_t cargo_slot = 1);
    [[nodiscard]] static MeshData BuildDepotMesh();
    [[nodiscard]] static MeshData BuildStationMesh();
    [[nodiscard]] static MeshData BuildWaypointMarkerMesh();
    [[nodiscard]] static MeshData BuildDockMesh();
    [[nodiscard]] static MeshData BuildAirportMesh();
    [[nodiscard]] static MeshData BuildSignalPostMesh(bool green_aspect);
    [[nodiscard]] static MeshData BuildSemaphoreSignalMesh(bool green_aspect);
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
    [[nodiscard]] static MeshData BuildRoadDepotMesh();
    [[nodiscard]] static MeshData BuildHQMesh();
    [[nodiscard]] static MeshData BuildMapObjectMesh(uint16_t native_type);
    [[nodiscard]] static MeshData BuildStadiumMesh();
    [[nodiscard]] static MeshData BuildOfficeTowerMesh();
    [[nodiscard]] static MeshData BuildChurchMesh();
    [[nodiscard]] static MeshData BuildShedPlotMesh();
    [[nodiscard]] static MeshData BuildTownFountainMesh();
    [[nodiscard]] static MeshData BuildTownParkMesh();
    [[nodiscard]] static MeshData BuildTallFlatsMesh();
    [[nodiscard]] static MeshData BuildBroadleafTreeMesh(uint32_t variant = 0);
    [[nodiscard]] static MeshData BuildDyingTreeMesh(uint32_t variant = 0);
    [[nodiscard]] static MeshData BuildDeadTreeMesh(uint32_t variant = 0);
    [[nodiscard]] static MeshData BuildBusStopMesh();
    [[nodiscard]] static MeshData BuildTruckStopMesh();
};

}  // namespace ttd3d::presentation
