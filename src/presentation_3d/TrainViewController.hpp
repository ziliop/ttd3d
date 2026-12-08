#pragma once

#include "presentation_3d/PresentationTypes.hpp"
#include "sim_core/SimulationEngine.hpp"
#include "sim_core/TrackNetwork.hpp"

#include <vector>

namespace ttd3d::presentation {

class TrainViewController {
public:
    explicit TrainViewController(WorldScaleConfig config = {}) noexcept
        : config_(config) {}

    [[nodiscard]] const WorldScaleConfig& Config() const noexcept { return config_; }
    void SetConfig(const WorldScaleConfig& config) noexcept { config_ = config; }

    void UpdateFromSnapshot(
        const ttd3d::sim::RenderSnapshot& snapshot,
        const ttd3d::sim::TrackNetwork& network,
        std::vector<TrainVisualState>& out_trains) const;

private:
    WorldScaleConfig config_{};
};

}  // namespace ttd3d::presentation
