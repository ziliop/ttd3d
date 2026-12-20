#pragma once

#include "ttd3d_bridge_protocol.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace ttd3d::presentation {

inline constexpr uint32_t kStartupRoadHasTownFlag = 1u << 30;
inline constexpr uint32_t kStartupRoadTownIdMask = 0xFFFFu;

struct StartupBounds {
	double min_x = std::numeric_limits<double>::infinity();
	double min_y = std::numeric_limits<double>::infinity();
	double min_z_quarters = std::numeric_limits<double>::infinity();
	double max_x = -std::numeric_limits<double>::infinity();
	double max_y = -std::numeric_limits<double>::infinity();
	double max_z_quarters = -std::numeric_limits<double>::infinity();
	bool has_elevation = false;

	bool IsValid() const noexcept { return min_x <= max_x && min_y <= max_y; }
	void IncludeXY(double x, double y) noexcept
	{
		min_x = std::min(min_x, x);
		min_y = std::min(min_y, y);
		max_x = std::max(max_x, x);
		max_y = std::max(max_y, y);
	}
	void Include(double x, double y, double z_quarters) noexcept
	{
		IncludeXY(x, y);
		if (!has_elevation) {
			min_z_quarters = max_z_quarters = z_quarters;
			has_elevation = true;
		} else {
			min_z_quarters = std::min(min_z_quarters, z_quarters);
			max_z_quarters = std::max(max_z_quarters, z_quarters);
		}
	}
	void IncludeTile(const Ttd3dBridge::TileRecord &tile) noexcept
	{
		const double min_z = std::min({tile.corner_north_height, tile.corner_east_height,
			tile.corner_south_height, tile.corner_west_height});
		const double max_z = std::max({tile.corner_north_height, tile.corner_east_height,
			tile.corner_south_height, tile.corner_west_height});
		Include(tile.x, tile.y, min_z * 4.0);
		Include(static_cast<double>(tile.x) + 1.0, static_cast<double>(tile.y) + 1.0, max_z * 4.0);
	}
};

struct NativeStartupFrame {
	bool valid = false;
	uint32_t town_id = UINT32_MAX;
	uint64_t town_score = 0;
	double focus_x = 0.0;
	double focus_y = 0.0;
	StartupBounds bounds;
};

inline NativeStartupFrame SelectNativeStartupFrame(
	std::span<const Ttd3dBridge::NativeEntityRecord> entities,
	std::span<const Ttd3dBridge::TileRecord> tiles,
	uint32_t map_width, uint32_t map_height) noexcept
{
	if (map_width == 0 || map_height == 0) return {};

	struct TownCandidate {
		const Ttd3dBridge::NativeEntityRecord *entity = nullptr;
		uint64_t base_score = 0;
		double center_distance = std::numeric_limits<double>::infinity();
		double center_x = 0.0;
		double center_y = 0.0;
		double nearby_radius = 0.0;
		uint32_t observed_houses = 0;
		uint32_t observed_roads = 0;
		uint32_t observed_facilities = 0;
		StartupBounds bounds;
	};

	const double map_center_x = static_cast<double>(map_width) * 0.5;
	const double map_center_y = static_cast<double>(map_height) * 0.5;
	std::vector<TownCandidate> candidates;
	for (const Ttd3dBridge::NativeEntityRecord &entity : entities) {
		if (entity.kind != static_cast<uint8_t>(Ttd3dBridge::EntityKind::Town) ||
			entity.tile_x < 0 || entity.tile_y < 0 ||
			entity.tile_x >= static_cast<int32_t>(map_width) || entity.tile_y >= static_cast<int32_t>(map_height) ||
			(entity.metric_a == 0 && entity.metric_b == 0)) continue;

		TownCandidate candidate;
		candidate.entity = &entity;
		candidate.base_score = static_cast<uint64_t>(entity.metric_a) + static_cast<uint64_t>(entity.metric_b) * 250u;
		candidate.center_distance = std::pow(static_cast<double>(entity.tile_x) - map_center_x, 2.0) +
			std::pow(static_cast<double>(entity.tile_y) - map_center_y, 2.0);
		candidate.center_x = static_cast<double>(entity.tile_x) + 0.5;
		candidate.center_y = static_cast<double>(entity.tile_y) + 0.5;
		const double estimated_radius = std::max(3.0, std::sqrt(static_cast<double>(std::max(entity.metric_b, 1u))) * 0.85 + 2.0);
		candidate.nearby_radius = estimated_radius * 3.0;
		candidate.bounds.min_x = candidate.center_x - estimated_radius;
		candidate.bounds.min_y = candidate.center_y - estimated_radius;
		candidate.bounds.max_x = candidate.center_x + estimated_radius;
		candidate.bounds.max_y = candidate.center_y + estimated_radius;
		candidates.push_back(candidate);
	}
	if (candidates.empty()) return {};

	std::stable_sort(candidates.begin(), candidates.end(), [](const TownCandidate &lhs, const TownCandidate &rhs) noexcept {
		return lhs.entity->id < rhs.entity->id;
	});

	const auto find_town_begin = [&](uint32_t town_id) noexcept {
		return std::lower_bound(candidates.begin(), candidates.end(), town_id,
			[](const TownCandidate &candidate, uint32_t id) noexcept {
				return candidate.entity->id < id;
			});
	};

	for (const Ttd3dBridge::TileRecord &tile : tiles) {
		if (tile.x >= map_width || tile.y >= map_height) continue;
		const bool is_house = tile.tile_type == 3;
		const bool is_town_road = tile.tile_type == 2 && (tile.feature_flags & 0x10u) == 0 &&
			(tile.parent_id & kStartupRoadHasTownFlag) != 0;
		if (!is_house && !is_town_road) continue;
		const uint32_t town_id = is_house ? tile.parent_id : (tile.parent_id & kStartupRoadTownIdMask);
		for (auto it = find_town_begin(town_id); it != candidates.end() && it->entity->id == town_id; ++it) {
			if (is_house) {
				++it->observed_houses;
			} else {
				++it->observed_roads;
			}
			it->bounds.IncludeTile(tile);
		}
	}

	// Include stations and industries whose native parent is a candidate town, while
	// excluding distant facilities that merely use the same town as a label.
	for (const Ttd3dBridge::NativeEntityRecord &entity : entities) {
		if ((entity.kind != static_cast<uint8_t>(Ttd3dBridge::EntityKind::Station) &&
			entity.kind != static_cast<uint8_t>(Ttd3dBridge::EntityKind::Industry)) ||
			entity.tile_x < 0 || entity.tile_y < 0 ||
			entity.tile_x >= static_cast<int32_t>(map_width) || entity.tile_y >= static_cast<int32_t>(map_height)) continue;
		for (auto it = find_town_begin(entity.parent_id); it != candidates.end() && it->entity->id == entity.parent_id; ++it) {
			const double dx = static_cast<double>(entity.tile_x) + 0.5 - it->center_x;
			const double dy = static_cast<double>(entity.tile_y) + 0.5 - it->center_y;
			if (std::abs(dx) > it->nearby_radius || std::abs(dy) > it->nearby_radius) continue;
			++it->observed_facilities;
			it->bounds.IncludeXY(entity.tile_x, entity.tile_y);
			it->bounds.IncludeXY(static_cast<double>(entity.tile_x) + 1.0, static_cast<double>(entity.tile_y) + 1.0);
		}
	}

	constexpr uint64_t kMaxEvidenceHouses = 48u;
	constexpr uint64_t kMaxEvidenceRoads = 48u;
	constexpr uint64_t kMaxEvidenceFacilities = 6u;
	constexpr uint64_t kHouseEvidenceWeight = 500u;
	constexpr uint64_t kRoadEvidenceWeight = 150u;
	constexpr uint64_t kFacilityEvidenceWeight = 1000u;
	constexpr uint64_t kObservableSettlementBonus = 2000u;

	const TownCandidate *best_candidate = nullptr;
	uint64_t best_score = 0;
	for (const TownCandidate &candidate : candidates) {
		const uint64_t capped_houses = std::min<uint64_t>(static_cast<uint64_t>(candidate.observed_houses), kMaxEvidenceHouses);
		const uint64_t capped_roads = std::min<uint64_t>(static_cast<uint64_t>(candidate.observed_roads), kMaxEvidenceRoads);
		const uint64_t capped_facilities = std::min<uint64_t>(static_cast<uint64_t>(candidate.observed_facilities), kMaxEvidenceFacilities);
		uint64_t evidence_bonus = capped_houses * kHouseEvidenceWeight +
			capped_roads * kRoadEvidenceWeight +
			capped_facilities * kFacilityEvidenceWeight;
		if (capped_houses > 0 && capped_roads > 0) {
			evidence_bonus += kObservableSettlementBonus;
		}
		const uint64_t score = candidate.base_score + evidence_bonus;
		if (best_candidate == nullptr || score > best_score ||
			(score == best_score && candidate.center_distance < best_candidate->center_distance) ||
			(score == best_score && candidate.center_distance == best_candidate->center_distance &&
				candidate.entity->id < best_candidate->entity->id)) {
			best_candidate = &candidate;
			best_score = score;
		}
	}

	StartupBounds bounds = best_candidate->bounds;
	constexpr double margin_tiles = 2.0;
	bounds.min_x = std::max(0.0, bounds.min_x - margin_tiles);
	bounds.min_y = std::max(0.0, bounds.min_y - margin_tiles);
	bounds.max_x = std::min(static_cast<double>(map_width), bounds.max_x + margin_tiles);
	bounds.max_y = std::min(static_cast<double>(map_height), bounds.max_y + margin_tiles);
	return {true, best_candidate->entity->id, best_score,
		(bounds.min_x + bounds.max_x) * 0.5, (bounds.min_y + bounds.max_y) * 0.5, bounds};
}

struct WorldBounds3d {
	double min_x = 0.0;
	double min_y = 0.0;
	double min_z = 0.0;
	double max_x = 0.0;
	double max_y = 0.0;
	double max_z = 0.0;
};

/** Fit a perspective camera whose arm rotates around the target and looks at its center. */
inline double ComputeStartupArmLength(const WorldBounds3d &bounds,
	double yaw_degrees, double pitch_degrees, double horizontal_fov_degrees,
	double aspect_ratio, double min_arm, double max_arm, double fill_fraction = 0.84) noexcept
{
	if (!(bounds.min_x <= bounds.max_x && bounds.min_y <= bounds.max_y && bounds.min_z <= bounds.max_z) ||
		!(min_arm > 0.0) || !(max_arm >= min_arm)) return min_arm;
	const double aspect = std::max(aspect_ratio, 0.2);
	const double hfov = std::clamp(horizontal_fov_degrees, 10.0, 150.0) * (3.14159265358979323846 / 180.0);
	const double vfov = 2.0 * std::atan(std::tan(hfov * 0.5) / aspect);
	const double half_h = std::tan(hfov * 0.5) * std::clamp(fill_fraction, 0.2, 0.98);
	const double half_v = std::tan(vfov * 0.5) * std::clamp(fill_fraction, 0.2, 0.98);
	const double yaw = yaw_degrees * (3.14159265358979323846 / 180.0);
	const double pitch = pitch_degrees * (3.14159265358979323846 / 180.0);
	const std::array<double, 3> forward = {std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
	const std::array<double, 3> right = {-std::sin(yaw), std::cos(yaw), 0.0};
	const std::array<double, 3> up = {-std::sin(pitch) * std::cos(yaw), -std::sin(pitch) * std::sin(yaw), std::cos(pitch)};
	const double center_x = (bounds.min_x + bounds.max_x) * 0.5;
	const double center_y = (bounds.min_y + bounds.max_y) * 0.5;
	const double center_z = (bounds.min_z + bounds.max_z) * 0.5;
	const std::array<double, 3> center = {center_x, center_y, center_z};
	const std::array<std::array<double, 3>, 8> corners = {{
		{{bounds.min_x, bounds.min_y, bounds.min_z}}, {{bounds.min_x, bounds.min_y, bounds.max_z}},
		{{bounds.min_x, bounds.max_y, bounds.min_z}}, {{bounds.min_x, bounds.max_y, bounds.max_z}},
		{{bounds.max_x, bounds.min_y, bounds.min_z}}, {{bounds.max_x, bounds.min_y, bounds.max_z}},
		{{bounds.max_x, bounds.max_y, bounds.min_z}}, {{bounds.max_x, bounds.max_y, bounds.max_z}},
	}};
	const auto fits = [&](double arm) noexcept {
		const std::array<double, 3> camera = {center[0] - forward[0] * arm,
			center[1] - forward[1] * arm, center[2] - forward[2] * arm};
		for (const auto &corner : corners) {
			const std::array<double, 3> relative = {corner[0] - camera[0], corner[1] - camera[1], corner[2] - camera[2]};
			const double depth = relative[0] * forward[0] + relative[1] * forward[1] + relative[2] * forward[2];
			if (depth <= 1.0) return false;
			const double screen_x = std::abs(relative[0] * right[0] + relative[1] * right[1] + relative[2] * right[2]) / depth;
			const double screen_y = std::abs(relative[0] * up[0] + relative[1] * up[1] + relative[2] * up[2]) / depth;
			if (screen_x > half_h || screen_y > half_v) return false;
		}
		return true;
	};
	if (fits(min_arm)) return min_arm;
	if (!fits(max_arm)) return max_arm;
	double low = min_arm;
	double high = max_arm;
	for (int iteration = 0; iteration < 48; ++iteration) {
		const double middle = (low + high) * 0.5;
		if (fits(middle)) high = middle;
		else low = middle;
	}
	return high;
}


// Prefer the current view, steepening only when it reduces sky or off-map pixels.
inline double ChooseStartupPitch(const WorldBounds3d &bounds, double map_width, double map_height,
    double yaw, double pitch, double horizontal_fov, double aspect, double min_arm, double max_arm) noexcept
{
    if (!std::isfinite(bounds.min_x) || !std::isfinite(bounds.min_y) || !std::isfinite(bounds.min_z) ||
        !std::isfinite(bounds.max_x) || !std::isfinite(bounds.max_y) || !std::isfinite(bounds.max_z) ||
        bounds.min_x > bounds.max_x || bounds.min_y > bounds.max_y || bounds.min_z > bounds.max_z ||
        !std::isfinite(map_width) || !std::isfinite(map_height) || map_width <= 0.0 || map_height <= 0.0 ||
        !std::isfinite(yaw) || !std::isfinite(pitch) || pitch >= 0.0 || pitch < -90.0 || !std::isfinite(horizontal_fov) ||
        horizontal_fov < 10.0 || horizontal_fov > 150.0 || !std::isfinite(aspect) || aspect < 0.2 ||
        !std::isfinite(min_arm) || !std::isfinite(max_arm) || min_arm <= 0.0 || max_arm < min_arm)
        return pitch;

    constexpr double radians = 3.14159265358979323846 / 180.0;
    const double yaw_rad = yaw * radians;
    const double cos_yaw = std::cos(yaw_rad), sin_yaw = std::sin(yaw_rad);
    const double tan_h = std::tan(horizontal_fov * radians * 0.5);
    const double tan_v = tan_h / aspect;
    const double cx = bounds.min_x * 0.5 + bounds.max_x * 0.5;
    const double cy = bounds.min_y * 0.5 + bounds.max_y * 0.5;
    const double cz = bounds.min_z * 0.5 + bounds.max_z * 0.5;
    const auto count_outside = [&](double candidate) noexcept {
        const double arm = ComputeStartupArmLength(bounds, yaw, candidate, horizontal_fov, aspect, min_arm, max_arm, 0.82);
        const double p = candidate * radians;
        const double cp = std::cos(p), sp = std::sin(p);
        const double camera_x = cx - cp * cos_yaw * arm;
        const double camera_y = cy - cp * sin_yaw * arm;
        const double camera_z = cz - sp * arm;
        int outside = 0;
        for (int y = -8; y <= 8; ++y) {
            for (int x = -8; x <= 8; ++x) {
                const double h = (x / 8.0) * tan_h;
                const double v = (y / 8.0) * tan_v;
                const double dx = cp * cos_yaw - h * sin_yaw - v * sp * cos_yaw;
                const double dy = cp * sin_yaw + h * cos_yaw - v * sp * sin_yaw;
                const double dz = sp + v * cp;
                if (dz >= -1e-12 || camera_z <= 0.0) { ++outside; continue; }
                const double distance = -camera_z / dz;
                const double gx = camera_x + distance * dx, gy = camera_y + distance * dy;
                if (!std::isfinite(gx) || !std::isfinite(gy) || gx < 0.0 || gx > map_width || gy < 0.0 || gy > map_height)
                    ++outside;
            }
        }
        return outside;
    };
    double best = pitch;
    int best_outside = count_outside(pitch);
    if (best_outside == 0 || pitch <= -65.0) return best;
    double candidate = pitch;
    while (candidate > -65.0) {
        candidate = std::max(-65.0, candidate - 3.0);
        const int outside = count_outside(candidate);
        if (outside < best_outside) { best = candidate; best_outside = outside; }
        if (best_outside == 0) break;
    }
    return best;
}

} // namespace ttd3d::presentation
