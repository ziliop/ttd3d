#include "presentation_3d/NativeTownAuthorityZone.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>

using ttd3d::presentation::IsInTownAuthorityZone;
using ttd3d::presentation::TownCenter;

TEST_CASE("native town authority zone follows OpenTTD ownership and nearest-town rules", "[presentation_3d][town][authority]")
{
	const std::array<TownCenter, 3> towns = {{{4, 10, 10}, {9, 18, 10}, {2, 10, 20}}};

	SECTION("house tiles always use their authoritative owning town")
	{
		REQUIRE(IsInTownAuthorityZone(4, 40, 40, true, 4, 3, towns));
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 10, 10, true, 9, 100, towns));
	}

	SECTION("ordinary tiles require strict Manhattan radius and nearest-town ownership")
	{
		REQUIRE(IsInTownAuthorityZone(4, 12, 11, false, 0, 4, towns));
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 13, 11, false, 0, 4, towns));
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 17, 10, false, 0, 20, towns));
	}

	SECTION("equal-distance ties follow the smaller native town ID")
	{
		REQUIRE(IsInTownAuthorityZone(4, 14, 10, false, 0, 10, towns));
		REQUIRE_FALSE(IsInTownAuthorityZone(9, 14, 10, false, 0, 10, towns));
		REQUIRE(IsInTownAuthorityZone(2, 10, 15, false, 0, 10, towns));
	}

	SECTION("missing towns and disabled radius produce no ordinary overlay")
	{
		REQUIRE_FALSE(IsInTownAuthorityZone(99, 10, 10, false, 0, 20, towns));
		REQUIRE_FALSE(IsInTownAuthorityZone(4, 10, 10, false, 0, 0, towns));
	}
}
