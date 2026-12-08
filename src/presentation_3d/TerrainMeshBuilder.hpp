#pragma once

#include "presentation_3d/PresentationTypes.hpp"
#include "sim_core/WorldMap.hpp"

namespace ttd3d::presentation {

class TerrainMeshBuilder {
public:
    void BuildTerrainMesh(
        const ttd3d::sim::WorldMap& map,
        MeshData& out_mesh,
        const WorldScaleConfig& cfg = {}) const;
};

}  // namespace ttd3d::presentation
