#pragma once

#include "presentation_3d/PresentationTypes.hpp"
#include "sim_core/SimulationEngine.hpp"

#include <vector>

namespace ttd3d::presentation {

struct StationPropConfig {
    WorldScaleConfig world_scale{};
    uint32_t units_per_prop = 10;
    uint32_t max_props_per_cargo = 24;
    float platform_length_cm = 1200.0f;
    float platform_width_cm = 400.0f;
    float platform_z_cm = 60.0f;
    float prop_spacing_cm = 120.0f;
};

class StationPropRenderer {
public:
    explicit StationPropRenderer(StationPropConfig config = {}) noexcept
        : config_(config) {}

    [[nodiscard]] const StationPropConfig& Config() const noexcept { return config_; }
    void SetConfig(const StationPropConfig& config) noexcept { config_ = config; }

    [[nodiscard]] static PropVisualCategory CategoryForCargo(
        ttd3d::sim::CargoTypeId cargo_type) noexcept;

    void BuildPropInstances(
        const ttd3d::sim::RenderSnapshot& snapshot,
        std::vector<PropInstanceData>& out_instances) const;

private:
    StationPropConfig config_{};
};

}  // namespace ttd3d::presentation
