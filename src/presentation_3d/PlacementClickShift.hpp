#pragma once

#include <cstdint>
#include <deque>

namespace ttd3d::presentation {

/** Bounded per-type click-shift queue.
 *  A shifted press followed by a plain press keeps both.
 *  Each consume takes the oldest matching edge once.
 *  Edges older than one frame are ignored (no stale UI click).
 */
struct PlacementClickShift {
    static constexpr int kMax = 4;

    void Push(bool is_release, uint64_t frame, bool shift)
    {
        auto& q = is_release ? releases : presses;
        if (static_cast<int>(q.size()) >= kMax) q.pop_front();
        q.push_back({frame, shift});
    }

    bool Consume(bool is_release, uint64_t now)
    {
        auto& q = is_release ? releases : presses;
        while (!q.empty() && now - q.front().frame > 1) q.pop_front();
        if (q.empty()) return false;
        const auto edge = q.front();
        q.pop_front();
        return edge.shift;
    }

    void Clear() { presses.clear(); releases.clear(); }

    struct Edge { uint64_t frame = 0; bool shift = false; };
    std::deque<Edge> presses;
    std::deque<Edge> releases;
};

} // namespace ttd3d::presentation
