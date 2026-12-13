#pragma once

namespace ttd3d::presentation {

struct NativeRegionPacing {
    void Reset() { submitted_regions = 0; fleet_submitted = false; }
    void RegionSubmitted() { if (!FleetDue()) ++submitted_regions; }
    void FleetSubmitted() { submitted_regions = 0; fleet_submitted = true; }
    bool FleetDue() const { return submitted_regions >= (fleet_submitted ? 2u : 9u); }
    // Refill gaps across fleet cycles. Once the neighborhood is complete,
    // alternate focus refreshes and fleet snapshots at the normal cadence.
    struct Request { bool fleet; int x; int y; bool refill; };

    template<typename IsCached>
    Request Next(int x, int y, int columns, int rows, IsCached cached) const
    {
        if (columns <= 0 || rows <= 0) return {false, 0, 0, false};
        const bool due = FleetDue();
        if (!cached(x, y)) return {due, x, y, true};
        for (int row = y - 1; row <= y + 1; ++row) {
            if (row < 0 || row >= rows) continue;
            for (int col = x - 1; col <= x + 1; ++col) {
                if (col >= 0 && col < columns && !cached(col, row)) return {due, col, row, true};
            }
        }
        return {submitted_regions != 0, x, y, false};
    }

    float IntervalSeconds(bool active_world, bool overview_ready, bool fleet_ready, bool refill = false) const
    {
        const bool startup = !fleet_ready && !fleet_submitted;
        return active_world && overview_ready && (startup || refill) ? 0.10f : 1.0f;
    }

private:
    unsigned int submitted_regions = 0;
    bool fleet_submitted = false;
};

} // namespace ttd3d::presentation
