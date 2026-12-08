#include "presentation_3d/TrainViewController.hpp"

#include <algorithm>
#include <cmath>

namespace ttd3d::presentation {

namespace {

[[nodiscard]] float EstimatePitchForSubTile(
    ttd3d::sim::SubTileCoord st,
    ttd3d::sim::Direction heading,
    const ttd3d::sim::TrackNetwork& network,
    const WorldScaleConfig& cfg) noexcept {
    const int32_t tile_x = st.x / ttd3d::sim::TILE_SIZE;
    const int32_t tile_y = st.y / ttd3d::sim::TILE_SIZE;

    for (const auto& edge : network.Edges()) {
        if (!edge.active || edge.heading != heading) {
            continue;
        }
        const int32_t min_x = std::min(edge.start_tile.x, edge.end_tile.x);
        const int32_t max_x = std::max(edge.start_tile.x, edge.end_tile.x);
        const int32_t min_y = std::min(edge.start_tile.y, edge.end_tile.y);
        const int32_t max_y = std::max(edge.start_tile.y, edge.end_tile.y);
        if (tile_x < min_x || tile_x > max_x || tile_y < min_y || tile_y > max_y) {
            continue;
        }
        if (edge.slope == ttd3d::sim::SlopeType::Flat) {
            return 0.0f;
        }
        const float run_cm = std::max(
            static_cast<float>(edge.subtile_steps) * cfg.subtile_size_cm,
            1.0f);
        const float rise_cm = (edge.slope == ttd3d::sim::SlopeType::Up)
            ? cfg.height_step_cm
            : -cfg.height_step_cm;
        return std::atan2(rise_cm, run_cm);
    }
    return 0.0f;
}

}  // namespace

void TrainViewController::UpdateFromSnapshot(
    const ttd3d::sim::RenderSnapshot& snapshot,
    const ttd3d::sim::TrackNetwork& network,
    std::vector<TrainVisualState>& out_trains) const {
    out_trains.clear();
    if (out_trains.capacity() < snapshot.trains.size()) {
        out_trains.reserve(snapshot.trains.size());
    }

    const float alpha = static_cast<float>(std::clamp(snapshot.alpha, 0.0, 1.0));

    for (const auto& src : snapshot.trains) {
        TrainVisualState dst{};
        dst.id = src.id;
        dst.owner = src.owner;
        dst.cur_speed = src.cur_speed;
        dst.soot_weathering = std::clamp(
            1.0f - static_cast<float>(src.reliability) / 100.0f,
            0.0f,
            1.0f);

        // Compute sub-tick forward advance in cm along each car's sampled heading.
        // Because each car carries its own sampled sub_tile & heading along the track,
        // interpolating along each car's local heading preserves curve tracking without corner-cutting.
        const float advance_cm =
            (static_cast<float>(src.cur_speed) * 3.0f / 4.0f)
            / static_cast<float>(ttd3d::sim::TILE_AXIAL_DISTANCE)
            * config_.subtile_size_cm
            * alpha;

        const float base_z_cm = config_.ballast_height_cm + config_.rail_height_cm;
        dst.cars.reserve(src.cars.size());

        for (size_t i = 0; i < src.cars.size(); ++i) {
            const auto& car = src.cars[i];
            const Vec2f dir_vec = DirectionToUnitVec2(car.heading);
            const float yaw_rad = DirectionToYawRad(car.heading);
            const float pitch_rad = EstimatePitchForSubTile(car.sub_tile, car.heading, network, config_);

            Vec3f pos = SubTileToWorld(car.sub_tile, base_z_cm, config_);
            pos.x += dir_vec.x * advance_cm;
            pos.y += dir_vec.y * advance_cm;

            CarVisualPose pose{};
            pose.car_index = static_cast<uint32_t>(i);
            pose.transform.position = pos;
            pose.transform.rotation = Quatf::FromYawPitch(yaw_rad, pitch_rad);
            pose.transform.scale = {1.0f, 1.0f, 1.0f};
            pose.soot_weathering = dst.soot_weathering;
            pose.distance_along_track = static_cast<float>(car.distance_along_track)
                + (static_cast<float>(src.cur_speed) * 3.0f / 4.0f) * alpha;

            dst.cars.push_back(pose);
        }

        out_trains.push_back(std::move(dst));
    }
}

}  // namespace ttd3d::presentation
