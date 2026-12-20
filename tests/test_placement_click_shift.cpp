#include <catch2/catch_test_macros.hpp>
#include "presentation_3d/PlacementClickShift.hpp"

using ttd3d::presentation::PlacementClickShift;

TEST_CASE("shifted then plain press keeps both", "[placement][shift]")
{
    PlacementClickShift q;
    q.Push(false, 10, true);   // shifted press
    q.Push(false, 10, false);  // plain press before dispatch
    CHECK(q.Consume(false, 10));      // first click was shifted
    CHECK_FALSE(q.Consume(false, 10)); // second click was plain
    CHECK_FALSE(q.Consume(false, 10)); // nothing left
}

TEST_CASE("release is independent of press", "[placement][shift]")
{
    PlacementClickShift q;
    q.Push(false, 5, true);
    q.Push(true, 5, false);
    CHECK(q.Consume(false, 5));
    CHECK_FALSE(q.Consume(true, 5));
}

TEST_CASE("stale edge does not authorize", "[placement][shift]")
{
    PlacementClickShift q;
    q.Push(false, 1, true);
    CHECK_FALSE(q.Consume(false, 5)); // more than one frame later
}

TEST_CASE("queue is bounded and clear drops UI leftovers", "[placement][shift]")
{
    PlacementClickShift q;
    for (int i = 0; i < 6; ++i) q.Push(false, 20, i == 0);
    // oldest shifted edge was dropped; remaining are plain
    CHECK_FALSE(q.Consume(false, 20));
    q.Clear();
    CHECK_FALSE(q.Consume(false, 20));
}

TEST_CASE("expired UI edges cannot hide the current viewport Shift", "[placement][shift]")
{
    PlacementClickShift q;
    for (bool release : {false, true}) {
        q.Push(release, 10, false);
        q.Push(release, 11, true);
        q.Push(release, 15, true);
        CHECK(q.Consume(release, 15));
        CHECK_FALSE(q.Consume(release, 15));
    }
}
