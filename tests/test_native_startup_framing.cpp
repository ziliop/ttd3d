#include "presentation_3d/NativeStartupFraming.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>

using namespace ttd3d::presentation;

namespace {
Ttd3dBridge::NativeEntityRecord Town(uint32_t id, int32_t x, int32_t y, uint32_t population, uint32_t houses)
{
	Ttd3dBridge::NativeEntityRecord record{};
	record.id = id;
	record.kind = static_cast<uint8_t>(Ttd3dBridge::EntityKind::Town);
	record.tile_x = x;
	record.tile_y = y;
	record.metric_a = population;
	record.metric_b = houses;
	return record;
}

Ttd3dBridge::TileRecord House(uint16_t x, uint16_t y, uint32_t town_id, uint8_t height = 4)
{
	Ttd3dBridge::TileRecord record{};
	record.x = x;
	record.y = y;
	record.tile_type = 3;
	record.parent_id = town_id;
	record.corner_north_height = height;
	record.corner_east_height = height + 1;
	record.corner_south_height = height + 2;
	record.corner_west_height = height + 1;
	return record;
}

Ttd3dBridge::TileRecord Road(uint16_t x, uint16_t y, uint32_t town_id, bool depot = false)
{
	Ttd3dBridge::TileRecord record{};
	record.x = x;
	record.y = y;
	record.tile_type = 2;
	record.feature_flags = depot ? 0x10u : 0u;
	record.parent_id = kStartupRoadHasTownFlag | town_id;
	return record;
}
} // namespace

TEST_CASE("native startup frame selects a populated town deterministically", "[presentation_3d][startup_framing]")
{
	const std::array entities = {
		Town(9, 100, 100, 5000, 48),
		Town(4, 900, 900, 5000, 48),
		Town(2, 400, 400, 100, 20),
		Town(1, -1, 500, 9000, 200),
	};
	const NativeStartupFrame frame = SelectNativeStartupFrame(entities, {}, 1024, 1024);
	REQUIRE(frame.valid);
	CHECK(frame.town_id == 4); // equal score: closest to map center.
	CHECK(frame.town_score == 17000);
	CHECK(frame.focus_x >= 0.0);
	CHECK(frame.focus_y >= 0.0);
	CHECK(frame.bounds.IsValid());

	const std::array tied = {Town(12, 510, 512, 700, 40), Town(3, 514, 512, 700, 40)};
	const NativeStartupFrame tied_frame = SelectNativeStartupFrame(tied, {}, 1024, 1024);
	REQUIRE(tied_frame.valid);
	CHECK(tied_frame.town_id == 3); // same center distance: lower native ID.

	const std::array empty = {Town(1, 20, 20, 0, 0)};
	CHECK_FALSE(SelectNativeStartupFrame(empty, {}, 1024, 1024).valid);
}

TEST_CASE("native startup bounds include town houses and native town roads", "[presentation_3d][startup_framing]")
{
	const std::array entities = {Town(7, 50, 50, 1200, 32), Town(8, 52, 50, 900, 24)};
	const std::array tiles = {
		House(45, 48, 7, 5),
		House(55, 53, 7, 8),
		House(51, 51, 8, 20),
		Road(44, 50, 7),
		Road(70, 50, 7, true), // distant depots do not count as town-road extent.
	};
	const NativeStartupFrame frame = SelectNativeStartupFrame(entities, tiles, 128, 128);
	REQUIRE(frame.valid);
	CHECK(frame.town_id == 7);
	CHECK(frame.bounds.min_x > 41.0);
	CHECK(frame.bounds.min_x < 42.0);
	CHECK(frame.bounds.max_x > 59.0);
	CHECK(frame.bounds.max_x < 60.0); // distant depot at x=70 is excluded.
	CHECK(frame.bounds.min_y > 41.0);
	CHECK(frame.bounds.min_y < 42.0);
	CHECK(frame.bounds.max_y > 59.0);
	CHECK(frame.bounds.max_y < 60.0);
	CHECK(frame.bounds.max_z_quarters == 40.0); // height 10 * four quarters.
}

TEST_CASE("native startup frame includes nearby parent facilities and stays within map bounds", "[presentation_3d][startup_framing]")
{
	Ttd3dBridge::NativeEntityRecord town = Town(5, 2, 3, 1200, 20);
	Ttd3dBridge::NativeEntityRecord station{};
	station.id = 50;
	station.parent_id = town.id;
	station.kind = static_cast<uint8_t>(Ttd3dBridge::EntityKind::Station);
	station.tile_x = 0;
	station.tile_y = 2;
	Ttd3dBridge::NativeEntityRecord distant_industry{};
	distant_industry.id = 51;
	distant_industry.parent_id = town.id;
	distant_industry.kind = static_cast<uint8_t>(Ttd3dBridge::EntityKind::Industry);
	distant_industry.tile_x = 100;
	distant_industry.tile_y = 100;
	const std::array entities = {town, station, distant_industry};
	const NativeStartupFrame frame = SelectNativeStartupFrame(entities, {}, 128, 128);
	REQUIRE(frame.valid);
	CHECK(frame.bounds.min_x == 0.0);
	CHECK(frame.bounds.min_y >= 0.0);
	CHECK(frame.bounds.max_x <= 128.0);
	CHECK(frame.bounds.max_y <= 128.0);
	CHECK(frame.focus_x < 20.0);
	CHECK(frame.focus_y < 20.0);
}

TEST_CASE("startup camera arm fits bounds and responds to viewport shape", "[presentation_3d][startup_framing]")
{
	const WorldBounds3d small{0, 0, 0, 1000, 1000, 500};
	const WorldBounds3d large{0, 0, 0, 5000, 4000, 1200};
	const double small_arm = ComputeStartupArmLength(small, -45, -38, 90, 16.0 / 9.0, 1500, 26000);
	const double large_arm = ComputeStartupArmLength(large, -45, -38, 90, 16.0 / 9.0, 1500, 26000);
	const WorldBounds3d tall{0, 0, 0, 1000, 1000, 4000};
	const double tall_wide_arm = ComputeStartupArmLength(tall, -45, -38, 90, 2.5, 1500, 26000);
	const double tall_portrait_arm = ComputeStartupArmLength(tall, -45, -38, 90, 0.7, 1500, 26000);
	REQUIRE(small_arm >= 1500);
	CHECK(large_arm > small_arm);
	CHECK(tall_wide_arm > tall_portrait_arm);
	CHECK(ComputeStartupArmLength({0, 0, 0, 100000, 100000, 100000}, -45, -38, 90, 1.7, 1500, 26000) == 26000);
	CHECK(ComputeStartupArmLength({0, 0, 0, 100000, 100000, 100000}, -45, -38, 90, 1.7, 1500, 20000000) < 20000000);
	CHECK(ComputeStartupArmLength({0, 0, 0, -1, -1, -1}, -45, -38, 90, 1.7, 1500, 26000) == 1500);
}
