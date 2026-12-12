#include "presentation_3d/NativeHeightmapOptions.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace ttd3d::presentation;

TEST_CASE("Native heightmap selectors clamp to OpenTTD bounds", "[native][heightmap]")
{
	REQUIRE(ClampNativeHeightmapMapSizeBits(5) == 6);
	REQUIRE(ClampNativeHeightmapMapSizeBits(6) == 6);
	REQUIRE(ClampNativeHeightmapMapSizeBits(9) == 9);
	REQUIRE(ClampNativeHeightmapMapSizeBits(12) == 12);
	REQUIRE(ClampNativeHeightmapMapSizeBits(13) == 12);
	REQUIRE(ClampNativeHeightmapPeak(0) == 1);
	REQUIRE(ClampNativeHeightmapPeak(1) == 1);
	REQUIRE(ClampNativeHeightmapPeak(30) == 30);
	REQUIRE(ClampNativeHeightmapPeak(255) == 255);
	REQUIRE(ClampNativeHeightmapPeak(256) == 255);
}

TEST_CASE("Native heightmap options accept both rotations and reject invalid requests", "[native][heightmap]")
{
	REQUIRE(IsValidNativeHeightmapOptions(6, 6, 1, NativeHeightmapCounterClockwise));
	REQUIRE(IsValidNativeHeightmapOptions(12, 12, 255, NativeHeightmapClockwise));
	REQUIRE_FALSE(IsValidNativeHeightmapOptions(5, 7, 30, NativeHeightmapCounterClockwise));
	REQUIRE_FALSE(IsValidNativeHeightmapOptions(6, 13, 30, NativeHeightmapClockwise));
	REQUIRE_FALSE(IsValidNativeHeightmapOptions(6, 7, 0, NativeHeightmapClockwise));
	REQUIRE_FALSE(IsValidNativeHeightmapOptions(6, 7, 31, NativeHeightmapClockwise, 30));
	REQUIRE_FALSE(IsValidNativeHeightmapOptions(6, 7, 30, 2));
}
