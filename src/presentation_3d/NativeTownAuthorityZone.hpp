#pragma once

#include <cstdint>
#include <span>

namespace ttd3d::presentation {

struct TownCenter {
	uint32_t id = 0;
	int32_t x = 0;
	int32_t y = 0;
};

/** Match OpenTTD's town authority highlight: owned house tiles always belong to their town;
 * other tiles belong to the closest town when their Manhattan distance is below the native radius.
 */
inline bool IsInTownAuthorityZone(uint32_t town_id, int32_t tile_x, int32_t tile_y,
	bool is_house, uint32_t house_town_id, int32_t authority_distance,
	std::span<const TownCenter> towns) noexcept
{
	if (is_house) return house_town_id == town_id;
	if (authority_distance <= 0) return false;

	const TownCenter *selected = nullptr;
	for (const TownCenter &town : towns) {
		if (town.id == town_id) {
			selected = &town;
			break;
		}
	}
	if (selected == nullptr) return false;

	const auto distance = [tile_x, tile_y](const TownCenter &town) {
		const int64_t dx = static_cast<int64_t>(tile_x) - town.x;
		const int64_t dy = static_cast<int64_t>(tile_y) - town.y;
		return (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
	};
	const int64_t selected_distance = distance(*selected);
	if (selected_distance >= authority_distance) return false;

	for (const TownCenter &town : towns) {
		if (town.id == town_id) continue;
		const int64_t candidate_distance = distance(town);
		/* Kdtree::FindNearest resolves ties using the town ID's less-than order. */
		if (candidate_distance < selected_distance ||
			(candidate_distance == selected_distance && town.id < town_id)) return false;
	}
	return true;
}

} // namespace ttd3d::presentation
