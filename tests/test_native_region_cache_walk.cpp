#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeRegionPacing.hpp"

#include <array>
#include <set>
#include <utility>

using ttd3d::presentation::NativeRegionPacing;

namespace {

struct Cache3x3 {
    static constexpr int kCols = 3;
    static constexpr int kRows = 3;
    std::array<bool, 9> present{};

    bool IsCached(int x, int y) const
    {
        if (x < 0 || y < 0 || x >= kCols || y >= kRows) return false;
        return present[static_cast<size_t>(y * kCols + x)];
    }
    void Mark(int x, int y)
    {
        if (x >= 0 && y >= 0 && x < kCols && y < kRows)
            present[static_cast<size_t>(y * kCols + x)] = true;
    }
    void Evict(int x, int y)
    {
        if (x >= 0 && y >= 0 && x < kCols && y < kRows)
            present[static_cast<size_t>(y * kCols + x)] = false;
    }
    int Count() const
    {
        int n = 0;
        for (bool p : present) if (p) ++n;
        return n;
    }
};

using Key = std::pair<int, int>;

} // namespace

TEST_CASE("focus precedes neighbors and fleet is bounded", "[region][pacing]")
{
    NativeRegionPacing pacing;
    Cache3x3 cache;
    auto cached = [&](int x, int y) { return cache.IsCached(x, y); };

    // Empty cache: focus is requested first
    auto first = pacing.Next(1, 1, 3, 3, cached);
    CHECK_FALSE(first.fleet);
    CHECK(first.x == 1);
    CHECK(first.y == 1);

    // Rejected submission does not advance pacing
    auto again = pacing.Next(1, 1, 3, 3, cached);
    CHECK(again.x == 1);
    CHECK(again.y == 1);
    CHECK_FALSE(pacing.FleetDue());

    pacing.RegionSubmitted();
    cache.Mark(1, 1);

    // Neighbors fill before fleet
    std::set<Key> neighbors;
    for (int i = 0; i < 8; ++i) {
        auto req = pacing.Next(1, 1, 3, 3, cached);
        CHECK_FALSE(req.fleet);
        CHECK(req.x >= 0);
        CHECK(req.x < 3);
        CHECK(req.y >= 0);
        CHECK(req.y < 3);
        neighbors.insert({req.x, req.y});
        pacing.RegionSubmitted();
        cache.Mark(req.x, req.y);
    }
    CHECK(neighbors.size() == 8);
    CHECK(cache.Count() == 9);

    // After 9 regions, fleet is due (first cycle)
    auto fleet = pacing.Next(1, 1, 3, 3, cached);
    CHECK(fleet.fleet);
    pacing.FleetSubmitted();
    CHECK_FALSE(pacing.FleetDue());
}

TEST_CASE("direction reversal and evicted revisit", "[region][pacing]")
{
    NativeRegionPacing pacing;
    Cache3x3 cache;
    auto cached = [&](int x, int y) { return cache.IsCached(x, y); };

    // Populate focus at (0,1) then move right
    pacing.RegionSubmitted();
    cache.Mark(0, 1);
    auto right = pacing.Next(1, 1, 3, 3, cached);
    CHECK_FALSE(right.fleet);
    // Reverse: focus (0,1) is still cached, so a missing neighbor is chosen
    // Evict the focus and reverse back onto it
    cache.Evict(0, 1);
    pacing.Reset();
    auto back = pacing.Next(0, 1, 3, 3, cached);
    CHECK_FALSE(back.fleet);
    CHECK(back.x == 0);
    CHECK(back.y == 1); // uncached focus takes precedence
}

TEST_CASE("stationary convergence after movement", "[region][pacing]")
{
    NativeRegionPacing pacing;
    Cache3x3 cache;
    auto cached = [&](int x, int y) { return cache.IsCached(x, y); };

    // Fill everything around (1,1)
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 3; ++x) {
            if (!cache.IsCached(x, y)) {
                pacing.RegionSubmitted();
                cache.Mark(x, y);
            }
        }
    pacing.FleetSubmitted();

    // Stationary: cache is full, so Next asks for fleet (gap is bounded)
    auto req = pacing.Next(1, 1, 3, 3, cached);
    CHECK(req.fleet);
}

TEST_CASE("reset during a partially populated cycle", "[region][pacing]")
{
    NativeRegionPacing pacing;
    Cache3x3 cache;
    auto cached = [&](int x, int y) { return cache.IsCached(x, y); };

    pacing.RegionSubmitted();
    cache.Mark(1, 1);
    pacing.RegionSubmitted();
    cache.Mark(0, 0);
    CHECK_FALSE(pacing.FleetDue());

    pacing.Reset();
    // After reset the focus is requested again even if cached (new cycle)
    auto req = pacing.Next(1, 1, 3, 3, cached);
    CHECK_FALSE(req.fleet);
    CHECK(req.x == 1);
    CHECK(req.y == 1);
    CHECK_FALSE(pacing.FleetDue());
}

TEST_CASE("bounds are respected on an asymmetric edge", "[region][pacing]")
{
    NativeRegionPacing pacing;
    Cache3x3 cache;
    auto cached = [&](int x, int y) { return cache.IsCached(x, y); };

    // Focus at corner (0,0): only in-bounds uncached cells are returned
    auto req = pacing.Next(0, 0, 3, 2, cached); // 3 cols, 2 rows
    CHECK_FALSE(req.fleet);
    CHECK(req.x == 0);
    CHECK(req.y == 0);
    pacing.RegionSubmitted();
    cache.Mark(0, 0);

    std::set<Key> seen;
    for (int i = 0; i < 5; ++i) {
        auto n = pacing.Next(0, 0, 3, 2, cached);
        if (n.fleet) break;
        CHECK(n.x >= 0);
        CHECK(n.x < 3);
        CHECK(n.y >= 0);
        CHECK(n.y < 2);
        seen.insert({n.x, n.y});
        pacing.RegionSubmitted();
        cache.Mark(n.x, n.y);
    }
    // No out-of-bounds coordinates were produced
    for (auto [x, y] : seen) {
        CHECK(x >= 0);
        CHECK(y >= 0);
        CHECK(x < 3);
        CHECK(y < 2);
    }
}
