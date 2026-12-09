#include "presentation_3d/NativeTownAuthorityZone.hpp"
#include "ttd3d_bridge_protocol.h"

#include <catch2/catch_test_macros.hpp>

#include <array>

using ttd3d::presentation::AggregateAuthorityOverviewCellCoverage;
using ttd3d::presentation::AuthorityTileSample;
using ttd3d::presentation::DecodeAuthorityTile;
using ttd3d::presentation::DecodedAuthorityTile;
using ttd3d::presentation::EncodeAuthorityOverviewCoverage;
using ttd3d::presentation::IsInTownAuthorityZone;
using ttd3d::presentation::kInvalidNativeTownId;
using ttd3d::presentation::kRoadParentHasTownFlag;
using ttd3d::presentation::kRoadParentTownOwnedFlag;
using ttd3d::presentation::TownAuthorityTileKind;
using ttd3d::presentation::TownCenter;

TEST_CASE("native town authority zone follows OpenTTD ClosestTownFromTile semantics", "[presentation_3d][town][authority]")
{
	const std::array<TownCenter, 3> towns = {{{4, 10, 10}, {9, 18, 10}, {2, 10, 20}}};

	SECTION("owned house tiles belong to their owning town regardless of distance")
	{
		// Far outside Manhattan radius (distance 60 vs radius 3, and even with radius 0).
		REQUIRE(IsInTownAuthorityZone(4, 40, 40, TownAuthorityTileKind::House, 4, 3, towns));
		REQUIRE(IsInTownAuthorityZone(4, 40, 40, TownAuthorityTileKind::House, 4, 0, towns));
		// Backwards-compatible bool overload preserves house ownership behavior.
		REQUIRE(IsInTownAuthorityZone(4, 40, 40, true, 4, 3, towns));
		// House owned by town 9 at town 4's center still belongs only to town 9.
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 10, 10, TownAuthorityTileKind::House, 9, 100, towns));
		REQUIRE(IsInTownAuthorityZone(9, 10, 10, TownAuthorityTileKind::House, 9, 100, towns));
	}

	SECTION("town-owned roads belong to their owning town far outside authority radius")
	{
		// Distance 60 from town 4 with radius 3 (and even radius 0): ClosestTownFromTile falls through to Town::GetByTile.
		REQUIRE(IsInTownAuthorityZone(4, 40, 40, TownAuthorityTileKind::TownOwnedRoad, 4, 3, towns));
		REQUIRE(IsInTownAuthorityZone(4, 40, 40, TownAuthorityTileKind::TownOwnedRoad, 4, 0, towns));
		// A town-owned road right next to town 9 still belongs only to its owning town 4.
		REQUIRE(IsInTownAuthorityZone(4, 18, 10, TownAuthorityTileKind::TownOwnedRoad, 4, 3, towns));
		REQUIRE_FALSE(IsInTownAuthorityZone(9, 18, 10, TownAuthorityTileKind::TownOwnedRoad, 4, 100, towns));
	}

	SECTION("non-town-owned non-depot roads use stored town index with strict Manhattan radius")
	{
		// Stored town 4 inside radius (< 10), even though town 9 is physically closer at (17, 10).
		REQUIRE(IsInTownAuthorityZone(4, 17, 10, TownAuthorityTileKind::OtherRoad, 4, 10, towns));
		REQUIRE_FALSE(IsInTownAuthorityZone(9, 17, 10, TownAuthorityTileKind::OtherRoad, 4, 10, towns));
		// Strict cutoff: distance == radius (7 == 7) and > radius are excluded.
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 17, 10, TownAuthorityTileKind::OtherRoad, 4, 7, towns));
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 18, 10, TownAuthorityTileKind::OtherRoad, 4, 7, towns));
		// Invalid stored town ID belongs to no town.
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 10, 10, TownAuthorityTileKind::OtherRoad, UINT32_MAX, 20, towns));
	}

	SECTION("ordinary tiles and road depots require strict Manhattan radius and nearest-town ownership")
	{
		// Distance 3 < radius 4: inside.
		REQUIRE(IsInTownAuthorityZone(4, 12, 11, TownAuthorityTileKind::Ordinary, UINT32_MAX, 4, towns));
		// Distance 4 == radius 4: excluded (strict < threshold).
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 13, 11, TownAuthorityTileKind::Ordinary, UINT32_MAX, 4, towns));
		// Distance 5 > radius 4: excluded.
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 14, 11, TownAuthorityTileKind::Ordinary, UINT32_MAX, 4, towns));
		// Within radius 20 of town 4 (dist 7), but town 9 is closer (dist 1).
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 17, 10, TownAuthorityTileKind::Ordinary, UINT32_MAX, 20, towns));
		REQUIRE(IsInTownAuthorityZone(9, 17, 10, TownAuthorityTileKind::Ordinary, UINT32_MAX, 20, towns));
		// Road depot semantics (mapped to Ordinary) do not bypass the distance cutoff even if owned_town_id matches.
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 40, 40, TownAuthorityTileKind::Ordinary, 4, 20, towns));
	}

	SECTION("equal-distance ties follow the smaller native town ID")
	{
		// (14, 10) is distance 4 from town 4 (10,10) and distance 4 from town 9 (18,10): ID 4 < 9 wins.
		REQUIRE(IsInTownAuthorityZone(4, 14, 10, TownAuthorityTileKind::Ordinary, UINT32_MAX, 10, towns));
		REQUIRE_FALSE(IsInTownAuthorityZone(9, 14, 10, TownAuthorityTileKind::Ordinary, UINT32_MAX, 10, towns));
		// (10, 15) is distance 5 from town 4 (10,10) and distance 5 from town 2 (10,20): ID 2 < 4 wins.
		REQUIRE(IsInTownAuthorityZone(2, 10, 15, TownAuthorityTileKind::Ordinary, UINT32_MAX, 10, towns));
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 10, 15, TownAuthorityTileKind::Ordinary, UINT32_MAX, 10, towns));
	}

	SECTION("missing towns and disabled radius produce no ordinary overlay")
	{
		REQUIRE_FALSE(IsInTownAuthorityZone(99, 10, 10, TownAuthorityTileKind::Ordinary, UINT32_MAX, 20, towns));
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 10, 10, TownAuthorityTileKind::Ordinary, UINT32_MAX, 0, towns));
	}
}

TEST_CASE("native authority overview per-cell coverage preserves percentage aggregation", "[presentation_3d][town][authority]")
{
	const std::array<TownCenter, 3> towns = {{{4, 10, 10}, {9, 18, 10}, {2, 10, 20}}};

	SECTION("coverage encoding matches OpenTTD RoundDivSU scaling and minimum non-zero clamp")
	{
		REQUIRE(EncodeAuthorityOverviewCoverage(0, 16) == 0);
		REQUIRE(EncodeAuthorityOverviewCoverage(1, 0) == 0);
		REQUIRE(EncodeAuthorityOverviewCoverage(1, 1000) == 1);
		REQUIRE(EncodeAuthorityOverviewCoverage(1, 4) == 64);
		REQUIRE(EncodeAuthorityOverviewCoverage(1, 2) == 128);
		REQUIRE(EncodeAuthorityOverviewCoverage(3, 4) == 191);
		REQUIRE(EncodeAuthorityOverviewCoverage(4, 4) == 255);
	}

	SECTION("far-outside cell with town-owned road or house retains partial coverage")
	{
		// All 4 tiles are far outside radius 5 of town 4 (Manhattan distance >= 60).
		const std::array<AuthorityTileSample, 4> far_cell = {{
			{40, 40, TownAuthorityTileKind::TownOwnedRoad, 4},
			{41, 40, TownAuthorityTileKind::Ordinary, UINT32_MAX},
			{40, 41, TownAuthorityTileKind::Ordinary, UINT32_MAX},
			{41, 41, TownAuthorityTileKind::House, 4},
		}};
		// 2 of 4 tiles belong to town 4 -> RoundDivSU(2 * 255, 4) = 128.
		REQUIRE(AggregateAuthorityOverviewCellCoverage(4, 5, towns, far_cell) == 128);
		REQUIRE(AggregateAuthorityOverviewCellCoverage(9, 5, towns, far_cell) == 0);

		// Single far town-owned road tile in a 4-tile cell -> RoundDivSU(1 * 255, 4) = 64.
		const std::array<AuthorityTileSample, 4> single_road_cell = {{
			{50, 50, TownAuthorityTileKind::TownOwnedRoad, 4},
			{51, 50, TownAuthorityTileKind::Ordinary, UINT32_MAX},
			{50, 51, TownAuthorityTileKind::Ordinary, UINT32_MAX},
			{51, 51, TownAuthorityTileKind::Ordinary, UINT32_MAX},
		}};
		REQUIRE(AggregateAuthorityOverviewCellCoverage(4, 5, towns, single_road_cell) == 64);
	}

	SECTION("boundary cell reflects strict radius cutoff and tie-breaking per tile")
	{
		// Radius 5 around town 4 (10,10) with town 9 at (18,10):
		// (13,10): dist 3 to 4, dist 5 to 9 -> town 4
		// (14,10): dist 4 to 4, dist 4 to 9 -> tie, ID 4 < 9 -> town 4
		// (15,10): dist 5 to 4 (== radius), dist 3 to 9 -> town 9
		// (16,10): dist 6 to 4 (> radius), dist 2 to 9 -> town 9
		const std::array<AuthorityTileSample, 4> boundary_cell = {{
			{13, 10, TownAuthorityTileKind::Ordinary, UINT32_MAX},
			{14, 10, TownAuthorityTileKind::Ordinary, UINT32_MAX},
			{15, 10, TownAuthorityTileKind::Ordinary, UINT32_MAX},
			{16, 10, TownAuthorityTileKind::Ordinary, UINT32_MAX},
		}};
		REQUIRE(AggregateAuthorityOverviewCellCoverage(4, 5, towns, boundary_cell) == 128);
		REQUIRE(AggregateAuthorityOverviewCellCoverage(9, 5, towns, boundary_cell) == 128);
	}
}

TEST_CASE("bridge road parent_id decoding enforces ROAD_PARENT_HAS_TOWN_FLAG validity sentinel", "[presentation_3d][town][authority]")
{
	STATIC_REQUIRE(kRoadParentHasTownFlag == Ttd3dBridge::ROAD_PARENT_HAS_TOWN_FLAG);
	STATIC_REQUIRE(kRoadParentTownOwnedFlag == Ttd3dBridge::ROAD_PARENT_TOWN_OWNED_FLAG);
	STATIC_REQUIRE(ttd3d::presentation::kRoadParentTownIdMask == Ttd3dBridge::ROAD_PARENT_TOWN_ID_MASK);

	const std::array<TownCenter, 2> towns = {{{0, 10, 10}, {4, 18, 10}}};

	SECTION("valid flagged road records distinguish town-owned roads and other non-depot roads")
	{
		const uint32_t town_road_pid = Ttd3dBridge::ROAD_PARENT_HAS_TOWN_FLAG | Ttd3dBridge::ROAD_PARENT_TOWN_OWNED_FLAG | 4u;
		const DecodedAuthorityTile town_road = DecodeAuthorityTile(2, 0x00, town_road_pid);
		REQUIRE(town_road.kind == TownAuthorityTileKind::TownOwnedRoad);
		REQUIRE(town_road.owned_town_id == 4u);
		REQUIRE(IsInTownAuthorityZone(4, 80, 80, town_road.kind, town_road.owned_town_id, 5, towns));

		// Level crossings (feature_flags bit 0x04) are non-depot road tiles and preserve town-owned road metadata.
		const DecodedAuthorityTile crossing = DecodeAuthorityTile(2, 0x04, town_road_pid);
		REQUIRE(crossing.kind == TownAuthorityTileKind::TownOwnedRoad);
		REQUIRE(crossing.owned_town_id == 4u);

		const uint32_t company_road_pid = Ttd3dBridge::ROAD_PARENT_HAS_TOWN_FLAG | 4u;
		const DecodedAuthorityTile company_road = DecodeAuthorityTile(2, 0x00, company_road_pid);
		REQUIRE(company_road.kind == TownAuthorityTileKind::OtherRoad);
		REQUIRE(company_road.owned_town_id == 4u);
		REQUIRE(IsInTownAuthorityZone(4, 19, 10, company_road.kind, company_road.owned_town_id, 5, towns));
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 80, 80, company_road.kind, company_road.owned_town_id, 5, towns));
	}

	SECTION("default zero, sentinel UINT32_MAX, unflagged, invalid town ID, and road depot records fall back to Ordinary")
	{
		// Zero-initialized/default TileRecord::parent_id == 0 must NOT be misclassified as OtherRoad for town 0.
		const DecodedAuthorityTile zero_default = DecodeAuthorityTile(2, 0x00, 0u);
		REQUIRE(zero_default.kind == TownAuthorityTileKind::Ordinary);
		REQUIRE(zero_default.owned_town_id == UINT32_MAX);
		// At (17, 10), town 4 is closer than town 0; if zero_default were misclassified as OtherRoad(town 0), town 0 would wrongly claim it.
		REQUIRE_FALSE(IsInTownAuthorityZone(0, 17, 10, zero_default.kind, zero_default.owned_town_id, 20, towns));
		REQUIRE(IsInTownAuthorityZone(4, 17, 10, zero_default.kind, zero_default.owned_town_id, 20, towns));

		// Sentinel UINT32_MAX (all bits set, including bit 30/31) must fall back to Ordinary.
		const DecodedAuthorityTile sentinel = DecodeAuthorityTile(2, 0x00, UINT32_MAX);
		REQUIRE(sentinel.kind == TownAuthorityTileKind::Ordinary);
		REQUIRE(sentinel.owned_town_id == UINT32_MAX);

		// Raw town ID or town-owned bit without ROAD_PARENT_HAS_TOWN_FLAG must fall back to Ordinary.
		const DecodedAuthorityTile unflagged_raw = DecodeAuthorityTile(2, 0x00, 4u);
		REQUIRE(unflagged_raw.kind == TownAuthorityTileKind::Ordinary);
		REQUIRE(unflagged_raw.owned_town_id == UINT32_MAX);

		const DecodedAuthorityTile owned_without_valid = DecodeAuthorityTile(2, 0x00, Ttd3dBridge::ROAD_PARENT_TOWN_OWNED_FLAG | 4u);
		REQUIRE(owned_without_valid.kind == TownAuthorityTileKind::Ordinary);
		REQUIRE(owned_without_valid.owned_town_id == UINT32_MAX);

		// Invalid OpenTTD TownID::Invalid() (0xFFFF) with valid flag must fall back to Ordinary.
		const DecodedAuthorityTile invalid_town = DecodeAuthorityTile(2, 0x00, Ttd3dBridge::ROAD_PARENT_HAS_TOWN_FLAG | kInvalidNativeTownId);
		REQUIRE(invalid_town.kind == TownAuthorityTileKind::Ordinary);
		REQUIRE(invalid_town.owned_town_id == UINT32_MAX);

		// Road depots (feature_flags bit 0x10) always fall back to Ordinary even if parent_id carries road flags.
		const uint32_t depot_pid = Ttd3dBridge::ROAD_PARENT_HAS_TOWN_FLAG | Ttd3dBridge::ROAD_PARENT_TOWN_OWNED_FLAG | 4u;
		const DecodedAuthorityTile depot = DecodeAuthorityTile(2, 0x10, depot_pid);
		REQUIRE(depot.kind == TownAuthorityTileKind::Ordinary);
		REQUIRE(depot.owned_town_id == UINT32_MAX);
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 80, 80, depot.kind, depot.owned_town_id, 5, towns));
	}
}
