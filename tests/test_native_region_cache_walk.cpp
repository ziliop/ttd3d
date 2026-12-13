#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeRegionPacing.hpp"

#include <cstdlib>
#include <set>
#include <vector>
#include <utility>

using ttd3d::presentation::NativeRegionPacing;

namespace {

constexpr int kCols = 8;
constexpr int kRows = 4;
using Key = std::pair<int, int>;

struct AbsoluteCache {
    std::set<Key> keys;

    bool IsCached(int x, int y) const { return keys.count({x, y}) != 0; }

    // Insert the accepted reply and evict anything more than one chunk
    // from the current focus on either axis.
    void Accept(int x, int y, int focus_x, int focus_y)
    {
        keys.insert({x, y});
        for (auto it = keys.begin(); it != keys.end(); ) {
            if (std::abs(it->first - focus_x) > 1 || std::abs(it->second - focus_y) > 1)
                it = keys.erase(it);
            else
                ++it;
        }
    }
};

} // namespace

TEST_CASE("walk across an 8x4 grid and back revisits evicted focus", "[region][pacing]")
{
    NativeRegionPacing pacing;
    AbsoluteCache cache;
    auto cached = [&](int x, int y) { return cache.IsCached(x, y); };

    // Walk focus from (0,1) to (6,1) and back to (0,1) without resetting.
    std::vector<int> path_x;
    for (int x = 0; x <= 6; ++x) path_x.push_back(x);
    // Jump back past the prefetch radius so a previously visited focus is absent.
    for (int x = 3; x >= 0; --x) path_x.push_back(x);

    std::set<Key> visited;
    bool saw_evicted_focus = false;
    int regions = 0;
    int limit = 9;
    int attempts = 0;
    for (int focus_x : path_x) {
        const int focus_y = 1;
        // A few steps per focus position, with occasional rejections.
        for (int step = 0; step < 4; ++step) {
            auto req = pacing.Next(focus_x, focus_y, kCols, kRows, cached);
            if (req.fleet) {
                pacing.FleetSubmitted();
                limit = 2;
                regions = 0;
                continue;
            }
            CHECK(req.x >= 0);
            CHECK(req.x < kCols);
            CHECK(req.y >= 0);
            CHECK(req.y < kRows);

            // Reject every 5th region submission: pacing must not advance.
            ++attempts;
            if (attempts % 5 == 0) {
                auto retry = pacing.Next(focus_x, focus_y, kCols, kRows, cached);
                CHECK(retry.x == req.x);
                CHECK(retry.y == req.y);
                CHECK_FALSE(retry.fleet);
            }
            ++regions;
            REQUIRE(regions <= limit);

            const bool was_focus = (req.x == focus_x && req.y == focus_y);
            const bool was_cached = cache.IsCached(req.x, req.y);
            if (!cached(focus_x, focus_y)) REQUIRE(was_focus);
            if (was_focus && !was_cached && visited.count({req.x, req.y})) saw_evicted_focus = true;
            visited.insert({req.x, req.y});
            pacing.RegionSubmitted();
            cache.Accept(req.x, req.y, focus_x, focus_y);
        }
    }
    CHECK(saw_evicted_focus);

    // Settle at (3,1): clipped neighborhood within a bounded number of steps.
    const int settle_x = 3;
    const int settle_y = 1;
    for (int i = 0; i < 14; ++i) {
        auto req = pacing.Next(settle_x, settle_y, kCols, kRows, cached);
        if (req.fleet) {
            pacing.FleetSubmitted();
            continue;
        }
        pacing.RegionSubmitted();
        cache.Accept(req.x, req.y, settle_x, settle_y);
    }
    // Expected clipped neighborhood: all in-bounds cells within 1 of focus.
    for (int y = settle_y - 1; y <= settle_y + 1; ++y) {
        for (int x = settle_x - 1; x <= settle_x + 1; ++x) {
            if (x >= 0 && x < kCols && y >= 0 && y < kRows)
                CHECK(cache.IsCached(x, y));
        }
    }
    // Nothing farther than one chunk remains.
    for (const auto& key : cache.keys) {
        CHECK(std::abs(key.first - settle_x) <= 1);
        CHECK(std::abs(key.second - settle_y) <= 1);
    }
}

TEST_CASE("reset during a partially populated cycle", "[region][pacing]")
{
    NativeRegionPacing pacing;
    AbsoluteCache cache;
    auto cached = [&](int x, int y) { return cache.IsCached(x, y); };

    pacing.RegionSubmitted();
    cache.Accept(1, 1, 1, 1);
    pacing.RegionSubmitted();
    cache.Accept(0, 0, 1, 1);
    CHECK_FALSE(pacing.FleetDue());

    // The actor clears the region cache with the pacing state on map changes.
    cache.keys.clear();
    pacing.Reset();
    CHECK_FALSE(pacing.FleetDue());
    auto req = pacing.Next(1, 1, kCols, kRows, cached);
    CHECK_FALSE(req.fleet);
    CHECK(req.x == 1);
    CHECK(req.y == 1);
}
