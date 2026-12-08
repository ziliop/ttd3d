#pragma once

#include "presentation_3d/PresentationTypes.hpp"
#include "sim_core/SimulationEngine.hpp"
#include "sim_core/TrackNetwork.hpp"
#include "sim_core/WorldMap.hpp"

#include <vector>

namespace ttd3d::presentation {

class TrackMeshBuilder {
public:
    void BuildTrackMesh(
        const ttd3d::sim::TrackNetwork& network,
        MeshData& out_mesh,
        const WorldScaleConfig& cfg = {}) const;

    void BuildTrackMesh(
        const ttd3d::sim::TrackNetwork& network,
        const ttd3d::sim::WorldMap& map,
        MeshData& out_mesh,
        const WorldScaleConfig& cfg = {}) const;

    void BuildRoadMesh(
        const std::vector<ttd3d::sim::RoadRenderInfo>& roads,
        const ttd3d::sim::WorldMap& map,
        MeshData& out_mesh,
        const WorldScaleConfig& cfg = {}) const;
};

}  // namespace ttd3d::presentation
