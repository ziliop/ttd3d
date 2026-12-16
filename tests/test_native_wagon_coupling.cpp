#include <catch2/catch_test_macros.hpp>

#include "../third_party/openttd/src/ttd3d_wagon_coupling.h"

TEST_CASE("Wagon coupling uses the created ID only with exactly one locomotive", "[openttd][wagon]")
{
    // ID 3 may have been reused while an older wagon has a higher ID.
    TTD3DBridge::WagonCouplingSelection selection{3};
    REQUIRE(selection.wagon == 3);
    REQUIRE_FALSE(selection.ShouldMove());
    selection.AddFront(40);
    REQUIRE(selection.ShouldMove());
    REQUIRE(selection.front == 40);
    REQUIRE(selection.wagon == 3);
    selection.AddFront(50);
    REQUIRE_FALSE(selection.ShouldMove());
    REQUIRE(selection.wagon == 3);
}
