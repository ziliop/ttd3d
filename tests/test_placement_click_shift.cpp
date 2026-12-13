#include <catch2/catch_test_macros.hpp>
#include "presentation_3d/PlacementClickShift.hpp"

using ttd3d::presentation::PlacementClickShift;
using Source = PlacementClickShift::Source;

TEST_CASE("shifted then plain press keeps both", "[placement][shift]")
{
    PlacementClickShift q;
    q.Push(false, 10, true);
    q.Push(false, 10, false);
    CHECK(q.Consume(false, 10));
    CHECK_FALSE(q.Consume(false, 10));
    CHECK_FALSE(q.Consume(false, 10));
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
    CHECK_FALSE(q.Consume(false, 5));
}

TEST_CASE("queue is bounded and clear drops UI leftovers", "[placement][shift]")
{
    PlacementClickShift q;
    for (int i = 0; i < 6; ++i) q.Push(false, 20, i == 0);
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

TEST_CASE("same-frame HUD edge does not authorize a viewport quote", "[placement][shift][hud]")
{
    PlacementClickShift q;
    q.Push(false, 20, true, Source::Hud);       // HUD click, same frame
    q.Push(false, 20, true, Source::Viewport);  // viewport placement
    CHECK(q.ConsumeQuote(false, 20));           // matches the viewport edge
    CHECK_FALSE(q.ConsumeQuote(false, 20));     // HUD edge was skipped
}

TEST_CASE("deferred dispatch still matches the viewport edge", "[placement][shift][defer]")
{
    PlacementClickShift q;
    q.Push(false, 30, true, Source::Viewport);
    // Dispatch one frame later is still within the window.
    CHECK(q.ConsumeQuote(false, 31));
    // Two frames later is expired.
    q.Push(false, 30, true, Source::Viewport);
    CHECK_FALSE(q.ConsumeQuote(false, 32));
}

TEST_CASE("plain viewport after HUD stays plain", "[placement][shift][hud]")
{
    PlacementClickShift q;
    q.Push(false, 40, true, Source::Hud);
    q.Push(false, 40, false, Source::Viewport);
    CHECK_FALSE(q.ConsumeQuote(false, 40));
}
