#include "presentation_3d/NativeStartupFraming.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <limits>
#include <vector>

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

Ttd3dBridge::NativeEntityRecord Facility(uint32_t id, uint32_t town_id, Ttd3dBridge::EntityKind kind, int32_t x, int32_t y)
{
	Ttd3dBridge::NativeEntityRecord record{};
	record.id = id;
	record.parent_id = town_id;
	record.kind = static_cast<uint8_t>(kind);
	record.tile_x = x;
	record.tile_y = y;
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

TEST_CASE("native startup frame prefers an observable settlement over a larger poorly represented town", "[presentation_3d][startup_framing]")
{
	const std::array entities = {
		Town(10, 128, 128, 4000, 40),
		Town(20, 60, 60, 1200, 20),
		Facility(200, 20, Ttd3dBridge::EntityKind::Station, 62, 60),
	};
	std::vector<Ttd3dBridge::TileRecord> tiles;
	for (uint16_t i = 0; i < 12; ++i) {
		tiles.push_back(House(static_cast<uint16_t>(56 + (i % 4)), static_cast<uint16_t>(58 + (i / 4)), 20));
	}
	for (uint16_t i = 0; i < 6; ++i) {
		tiles.push_back(Road(static_cast<uint16_t>(57 + i), 61, 20));
	}

	const NativeStartupFrame frame = SelectNativeStartupFrame(entities, tiles, 256, 256);
	REQUIRE(frame.valid);
	CHECK(frame.town_id == 20);
	CHECK(frame.town_score == 16100);
	CHECK(frame.focus_x > 50.0);
	CHECK(frame.focus_x < 70.0);
	CHECK(frame.focus_y > 50.0);
	CHECK(frame.focus_y < 70.0);
}

TEST_CASE("native startup evidence counts nearby facilities but ignores depots and distant facilities", "[presentation_3d][startup_framing]")
{
	const std::array entities = {
		Town(10, 32, 64, 1000, 20),
		Town(20, 96, 64, 1000, 20),
		Facility(101, 10, Ttd3dBridge::EntityKind::Industry, 120, 120),
		Facility(201, 20, Ttd3dBridge::EntityKind::Station, 98, 64),
	};
	const std::array tiles = {
		House(31, 64, 10),
		House(33, 64, 10),
		Road(32, 63, 10),
		Road(32, 65, 10),
		Road(34, 64, 10, true),
		Road(35, 64, 10, true),
		House(95, 64, 20),
		House(97, 64, 20),
		Road(96, 63, 20),
		Road(96, 65, 20),
	};

	const NativeStartupFrame frame = SelectNativeStartupFrame(entities, tiles, 128, 128);
	REQUIRE(frame.valid);
	CHECK(frame.town_id == 20);
	CHECK(frame.town_score == 10300);
}

TEST_CASE("native startup evidence bonus is bounded and preserves deterministic ties", "[presentation_3d][startup_framing]")
{
	const std::array bounded_entities = {
		Town(1, 50, 50, 10000, 100),
		Town(2, 180, 180, 500, 10),
	};
	std::vector<Ttd3dBridge::TileRecord> bounded_tiles;
	for (uint16_t i = 0; i < 10; ++i) {
		bounded_tiles.push_back(House(static_cast<uint16_t>(48 + i), 50, 1));
		bounded_tiles.push_back(Road(static_cast<uint16_t>(48 + i), 51, 1));
		bounded_tiles.push_back(House(static_cast<uint16_t>(178 + i), 180, 2));
	}
	for (uint16_t i = 0; i < 120; ++i) {
		bounded_tiles.push_back(Road(static_cast<uint16_t>(120 + (i % 60)), static_cast<uint16_t>(181 + (i / 60)), 2));
	}
	const NativeStartupFrame bounded_frame = SelectNativeStartupFrame(bounded_entities, bounded_tiles, 256, 256);
	REQUIRE(bounded_frame.valid);
	CHECK(bounded_frame.town_id == 1);

	const std::array tied_entities = {
		Town(15, 60, 64, 800, 16),
		Town(6, 68, 64, 800, 16),
		Facility(301, 15, Ttd3dBridge::EntityKind::Station, 61, 64),
		Facility(302, 6, Ttd3dBridge::EntityKind::Station, 69, 64),
	};
	const std::array tied_tiles = {
		House(60, 63, 15),
		Road(60, 65, 15),
		House(68, 63, 6),
		Road(68, 65, 6),
	};
	const NativeStartupFrame tied_frame = SelectNativeStartupFrame(tied_entities, tied_tiles, 128, 128);
	REQUIRE(tied_frame.valid);
	CHECK(tied_frame.town_id == 6);
	CHECK(tied_frame.town_score == 8450);
}

namespace {
struct TestVec3 { double x, y, z; };
TestVec3 Add(TestVec3 a, TestVec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
TestVec3 Scale(TestVec3 v, double s) { return {v.x * s, v.y * s, v.z * s}; }
double Dot(TestVec3 a, TestVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
struct TestCamera {
    TestVec3 camera, forward, right, up;
    double half_h, half_v;
};
TestCamera StartupTestCamera(const WorldBounds3d& b, double yaw, double pitch, double aspect)
{
    constexpr double radians = 3.14159265358979323846 / 180.0;
    yaw *= radians; pitch *= radians;
    const TestVec3 forward{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
    const TestVec3 right{-std::sin(yaw), std::cos(yaw), 0.0};
    const TestVec3 up{-std::sin(pitch) * std::cos(yaw), -std::sin(pitch) * std::sin(yaw), std::cos(pitch)};
    const TestVec3 center{(b.min_x + b.max_x) / 2, (b.min_y + b.max_y) / 2, (b.min_z + b.max_z) / 2};
    const double arm = ComputeStartupArmLength(b, yaw / radians, pitch / radians, 90.0, aspect, 1500, 26000, 0.82);
    return {Add(center, Scale(forward, -arm)), forward, right, up, 1.0, 1.0 / aspect};
}
int OffMapGroundSamples(const TestCamera& c, double width, double height)
{
    int off_map = 0;
    for (int y = 0; y < 41; ++y) for (int x = 0; x < 41; ++x) {
        const double sx = (2.0 * x / 40.0 - 1.0) * c.half_h;
        const double sy = (2.0 * y / 40.0 - 1.0) * c.half_v;
        const auto ray = Add(Add(c.forward, Scale(c.right, sx)), Scale(c.up, sy));
        if (ray.z >= 0) { ++off_map; continue; }
        const auto hit = Add(c.camera, Scale(ray, -c.camera.z / ray.z));
        if (hit.x < 0 || hit.y < 0 || hit.x > width || hit.y > height) ++off_map;
    }
    return off_map;
}
bool TownFitsPaddedViewport(const WorldBounds3d& b, const TestCamera& c)
{
    for (double x : {b.min_x, b.max_x}) for (double y : {b.min_y, b.max_y}) for (double z : {b.min_z, b.max_z}) {
        const auto d = Add(TestVec3{x, y, z}, Scale(c.camera, -1));
        const double depth = Dot(d, c.forward);
        if (depth <= 1 || std::abs(Dot(d, c.right)) > depth * c.half_h * 0.820001 ||
            std::abs(Dot(d, c.up)) > depth * c.half_v * 0.820001) return false;
    }
    return true;
}
}

TEST_CASE("startup pitch reduces visible off-map ground while fitting the town", "[presentation_3d][startup_framing]")
{
    constexpr double map_size = 256000.0;
    constexpr double clear_map_size = 2048000.0;
    const WorldBounds3d central{1018500, 1018500, 0, 1029500, 1029500, 1200};
    const WorldBounds3d edge{229500, 15500, 0, 240500, 26500, 1200};
    for (const double aspect : {4.0 / 3.0, 16.0 / 9.0, 2.4}) {
        CAPTURE(aspect);
        CHECK(OffMapGroundSamples(StartupTestCamera(central, -45, -38, aspect), clear_map_size, clear_map_size) == 0);
        CHECK(ChooseStartupPitch(central, clear_map_size, clear_map_size, -45, -38, 90, aspect, 1500, 26000) == -38);
        CHECK(ChooseStartupPitch(edge, map_size, map_size, -45, -70, 90, aspect, 1500, 26000) == -70);
        const auto before = StartupTestCamera(edge, -45, -38, aspect);
        const double chosen = ChooseStartupPitch(edge, map_size, map_size, -45, -38, 90, aspect, 1500, 26000);
        const auto after = StartupTestCamera(edge, -45, chosen, aspect);
        CHECK(chosen < -38);
        CHECK(chosen >= -65);
        CHECK(OffMapGroundSamples(after, map_size, map_size) < OffMapGroundSamples(before, map_size, map_size));
        CHECK(TownFitsPaddedViewport(edge, after));
    }
}

TEST_CASE("startup pitch addresses distant edge in a 4:3 centered view", "[presentation_3d][startup_framing]")
{
    constexpr double map_size = 256000.0;
    constexpr double aspect = 4.0 / 3.0;
    const WorldBounds3d central{122500, 122500, 0, 133500, 133500, 1200};
    const auto before = StartupTestCamera(central, -45, -38, aspect);
    const double pitch = ChooseStartupPitch(central, map_size, map_size, -45, -38, 90, aspect, 1500, 26000);
    const auto after = StartupTestCamera(central, -45, pitch, aspect);
    REQUIRE(OffMapGroundSamples(before, map_size, map_size) > 0);
    CHECK(pitch < -38);
    CHECK(pitch >= -65);
    CHECK(OffMapGroundSamples(after, map_size, map_size) < OffMapGroundSamples(before, map_size, map_size));
    CHECK(TownFitsPaddedViewport(central, after));
}

TEST_CASE("startup pitch preserves extreme positive pitch", "[presentation_3d][startup_framing]")
{
    const WorldBounds3d bounds{0, 0, 0, 1000, 1000, 500};
    const double pitch = std::numeric_limits<double>::max();
    CHECK(ChooseStartupPitch(bounds, 256000, 256000, -45, pitch, 90, 16.0 / 9.0, 1500, 26000) == pitch);
}