#pragma once

#include <cstdint>
#include <deque>

namespace ttd3d::presentation {

/** Bounded per-type click-shift queue.
 *  Edges are tagged viewport or HUD. A same-frame HUD edge is never
 *  matched for a viewport placement. Expired edges are discarded before
 *  matching so a deferred dispatch still finds the current viewport edge.
 *  Quote requests use the consumed viewport Shift bit.
 */
struct PlacementClickShift {
    static constexpr int kMax = 4;

    enum class Source { Viewport, Hud };

    void Push(bool is_release, uint64_t frame, bool shift, Source source = Source::Viewport)
    {
        auto& q = is_release ? releases : presses;
        if (static_cast<int>(q.size()) >= kMax) q.pop_front();
        q.push_back({frame, shift, source});
    }

    /** Consume the oldest non-expired viewport edge. Same-frame HUD edges
     *  are skipped so they cannot authorize a placement quote. */
    bool Consume(bool is_release, uint64_t now)
    {
        auto& q = is_release ? releases : presses;
        while (!q.empty() && now - q.front().frame > 1) q.pop_front();
        while (!q.empty() && q.front().source == Source::Hud) q.pop_front();
        if (q.empty()) return false;
        const auto edge = q.front();
        q.pop_front();
        return edge.shift;
    }

    /** True when the consumed viewport Shift should request a native quote. */
    bool ConsumeQuote(bool is_release, uint64_t now)
    {
        return Consume(is_release, now);
    }

    void Clear() { presses.clear(); releases.clear(); }

    struct Edge { uint64_t frame = 0; bool shift = false; Source source = Source::Viewport; };
    std::deque<Edge> presses;
    std::deque<Edge> releases;
};

} // namespace ttd3d::presentation
