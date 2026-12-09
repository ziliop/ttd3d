#pragma once

#include <algorithm>
#include <cstdint>
#include <span>

namespace ttd3d::presentation {

struct TownCenter {
	uint32_t id = 0;
	int32_t x = 0;
	int32_t y = 0;
};

enum class TownAuthorityTileKind : uint8_t {
	/** Ordinary tiles and road depots: CalcClosestTownFromTile (strict Manhattan radius + nearest town). */
	Ordinary = 0,
	/** House tiles: Town::GetByTile without a distance cutoff. */
	House = 1,
	/** Town-owned road tiles (normal road / level crossing with HasTownOwnedRoad): Town::GetByTile without a distance cutoff. */
	TownOwnedRoad = 2,
	/** Non-town-owned, non-depot road tiles: GetTownIndex with strict Manhattan radius cutoff. */
	OtherRoad = 3,
};

struct AuthorityTileSample {
	int32_t x = 0;
	int32_t y = 0;
	TownAuthorityTileKind kind = TownAuthorityTileKind::Ordinary;
	uint32_t owned_town_id = UINT32_MAX;
};

inline constexpr uint32_t kRoadParentHasTownFlag = 1u << 30;
inline constexpr uint32_t kRoadParentTownOwnedFlag = 1u << 31;
inline constexpr uint32_t kRoadParentTownIdMask = 0xFFFFu;
inline constexpr uint32_t kInvalidNativeTownId = 0xFFFFu;

struct DecodedAuthorityTile {
	TownAuthorityTileKind kind = TownAuthorityTileKind::Ordinary;
	uint32_t owned_town_id = UINT32_MAX;
};

/** Decode bridge TileRecord tile_type, feature_flags, and parent_id into OpenTTD ClosestTownFromTile semantics.
 * Default/zero-initialized (0), sentinel (UINT32_MAX), road depots, or road records missing kRoadParentHasTownFlag
 * fall back to Ordinary rather than misattributing to town 0.
 */
inline DecodedAuthorityTile DecodeAuthorityTile(uint8_t tile_type, uint8_t feature_flags, uint32_t parent_id) noexcept
{
	if (tile_type == 3) {
		return {TownAuthorityTileKind::House, parent_id};
	}
	if (tile_type == 2 && (feature_flags & 0x10u) == 0 &&
		parent_id != UINT32_MAX && (parent_id & kRoadParentHasTownFlag) != 0) {
		const uint32_t town_id = parent_id & kRoadParentTownIdMask;
		if (town_id != kInvalidNativeTownId) {
			const TownAuthorityTileKind kind = (parent_id & kRoadParentTownOwnedFlag) != 0
				? TownAuthorityTileKind::TownOwnedRoad
				: TownAuthorityTileKind::OtherRoad;
			return {kind, town_id};
		}
	}
	return {TownAuthorityTileKind::Ordinary, UINT32_MAX};
}

/** Match OpenTTD ClosestTownFromTile (town_cmd.cpp:4016-4046):
 * - House tiles and town-owned roads belong to their owning town regardless of distance.
 * - Other non-depot roads belong to their stored town index when Manhattan distance is strictly below authority_distance.
 * - Ordinary tiles and road depots belong to the nearest town (ties resolved by lower town ID) when Manhattan distance is strictly below authority_distance.
 */
inline bool IsInTownAuthorityZone(uint32_t town_id, int32_t tile_x, int32_t tile_y,
	TownAuthorityTileKind tile_kind, uint32_t owned_town_id, int32_t authority_distance,
	std::span<const TownCenter> towns) noexcept
{
	if (tile_kind == TownAuthorityTileKind::House || tile_kind == TownAuthorityTileKind::TownOwnedRoad) {
		return owned_town_id == town_id;
	}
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

	if (tile_kind == TownAuthorityTileKind::OtherRoad) {
		return owned_town_id == town_id;
	}

	for (const TownCenter &town : towns) {
		if (town.id == town_id) continue;
		const int64_t candidate_distance = distance(town);
		/* Kdtree::FindNearest resolves ties using the town ID's less-than order. */
		if (candidate_distance < selected_distance ||
			(candidate_distance == selected_distance && town.id < town_id)) return false;
	}
	return true;
}

/** Backwards-compatible overload for callers distinguishing only house vs ordinary tiles. */
inline bool IsInTownAuthorityZone(uint32_t town_id, int32_t tile_x, int32_t tile_y,
	bool is_house, uint32_t house_town_id, int32_t authority_distance,
	std::span<const TownCenter> towns) noexcept
{
	return IsInTownAuthorityZone(town_id, tile_x, tile_y,
		is_house ? TownAuthorityTileKind::House : TownAuthorityTileKind::Ordinary,
		house_town_id, authority_distance, towns);
}

/** Match PublishMapOverview's per-cell 0..255 Local Authority coverage encoding (OpenTTD RoundDivSU). */
inline uint8_t EncodeAuthorityOverviewCoverage(uint32_t authority_zone_tile_count, uint32_t cell_tile_count) noexcept
{
	if (authority_zone_tile_count == 0 || cell_tile_count == 0) return 0;
	const uint32_t clamped_count = std::min(authority_zone_tile_count, cell_tile_count);
	const uint64_t numerator = static_cast<uint64_t>(clamped_count) * 255u;
	const uint32_t rounded = static_cast<uint32_t>((numerator + (cell_tile_count / 2u)) / cell_tile_count);
	return static_cast<uint8_t>(std::max<uint32_t>(1u, std::min<uint32_t>(255u, rounded)));
}

/** Aggregate overview cell Local Authority coverage across tile samples using native ClosestTownFromTile rules. */
inline uint8_t AggregateAuthorityOverviewCellCoverage(uint32_t town_id, int32_t authority_distance,
	std::span<const TownCenter> towns, std::span<const AuthorityTileSample> cell_tiles) noexcept
{
	uint32_t covered_count = 0;
	for (const AuthorityTileSample &tile : cell_tiles) {
		if (IsInTownAuthorityZone(town_id, tile.x, tile.y, tile.kind, tile.owned_town_id, authority_distance, towns)) {
			++covered_count;
		}
	}
	return EncodeAuthorityOverviewCoverage(covered_count, static_cast<uint32_t>(cell_tiles.size()));
}

} // namespace ttd3d::presentation
