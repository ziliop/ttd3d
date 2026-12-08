#include "presentation_3d/StationPropRenderer.hpp"

#include <algorithm>

namespace ttd3d::presentation {

PropVisualCategory StationPropRenderer::CategoryForCargo(
    ttd3d::sim::CargoTypeId cargo_type) noexcept {
    switch (cargo_type.value) {
        case 0:  return PropVisualCategory::Passengers;
        case 1:
        case 6:
        case 8:  return PropVisualCategory::BulkPile;
        case 3:  return PropVisualCategory::LiquidTank;
        case 4:  return PropVisualCategory::Livestock;
        case 10: return PropVisualCategory::Valuables;
        default: return PropVisualCategory::Crate;
    }
}

void StationPropRenderer::BuildPropInstances(
    const ttd3d::sim::RenderSnapshot& snapshot,
    std::vector<PropInstanceData>& out_instances) const {
    out_instances.clear();

    const uint32_t per_prop = std::max(config_.units_per_prop, 1u);
    const uint32_t max_per_cargo = std::max(config_.max_props_per_cargo, 1u);
    const uint32_t cols = std::max(
        1u,
        static_cast<uint32_t>(config_.platform_length_cm / std::max(config_.prop_spacing_cm, 1.0f)));
    const float max_capacity_ref = static_cast<float>(per_prop * max_per_cargo);

    for (const auto& station : snapshot.stations) {
        const float origin_x =
            (static_cast<float>(station.tile.x) + 0.5f) * config_.world_scale.tile_size_cm
            - config_.platform_length_cm * 0.5f;
        const float origin_y =
            (static_cast<float>(station.tile.y) + 0.5f) * config_.world_scale.tile_size_cm
            - config_.platform_width_cm * 0.5f;

        uint32_t slot_cursor = 0;
        for (size_t c = 0; c < station.waiting_cargo.size(); ++c) {
            const uint32_t waiting = station.waiting_cargo[c];
            if (waiting == 0u) {
                continue;
            }

            const uint32_t count = std::clamp(
                (waiting + per_prop - 1u) / per_prop,
                1u,
                max_per_cargo);
            const float fill_ratio = std::clamp(
                static_cast<float>(waiting) / max_capacity_ref,
                0.0f,
                1.0f);
            const ttd3d::sim::CargoTypeId cargo_id{static_cast<uint8_t>(c)};
            const PropVisualCategory category = CategoryForCargo(cargo_id);

            for (uint32_t i = 0; i < count; ++i) {
                const uint32_t col = slot_cursor % cols;
                const uint32_t row = slot_cursor / cols;
                ++slot_cursor;

                PropInstanceData inst{};
                inst.station_id = station.id;
                inst.cargo_type = cargo_id;
                inst.category = category;
                inst.fill_ratio = fill_ratio;
                inst.transform.position = {
                    origin_x + (static_cast<float>(col) + 0.5f) * config_.prop_spacing_cm,
                    origin_y + (static_cast<float>(row) + 0.5f) * config_.prop_spacing_cm,
                    config_.platform_z_cm,
                };
                inst.transform.rotation = Quatf{};
                const float scale_xy = 0.85f + 0.30f * fill_ratio;
                inst.transform.scale = {scale_xy, scale_xy, scale_xy};

                out_instances.push_back(inst);
            }
        }
    }
}

}  // namespace ttd3d::presentation
