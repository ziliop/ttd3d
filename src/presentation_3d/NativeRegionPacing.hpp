#pragma once

namespace ttd3d::presentation {

struct NativeRegionPacing {
    void Reset() { submitted_regions = 0; fleet_submitted = false; }
    void RegionSubmitted() { if (!FleetDue()) ++submitted_regions; }
    void FleetSubmitted() { submitted_regions = 0; fleet_submitted = true; }
    bool FleetDue() const { return submitted_regions >= (fleet_submitted ? 2u : 9u); }
    // A new cycle refreshes the camera chunk even when cached. On a camera
    // jump, fill the new focus before its neighbors, respecting the fleet cap.
    struct Request { bool fleet; int x; int y; };

    template<typename IsCached>
    Request Next(int x, int y, int columns, int rows, IsCached cached) const
    {
        if (FleetDue()) return {true, 0, 0};
        if (submitted_regions == 0 || !cached(x, y)) return {false, x, y};
        for (int row = y - 1; row <= y + 1; ++row) {
            if (row < 0 || row >= rows) continue;
            for (int col = x - 1; col <= x + 1; ++col) {
                if (col >= 0 && col < columns && !cached(col, row)) return {false, col, row};
            }
        }
        return {true, 0, 0};
    }

    float IntervalSeconds(bool active_world, bool overview_ready, bool fleet_ready) const
    {
        return active_world && overview_ready && !fleet_ready && !fleet_submitted ? 0.10f : 1.0f;
    }

private:
    unsigned int submitted_regions = 0;
    bool fleet_submitted = false;
};

} // namespace ttd3d::presentation
