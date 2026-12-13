#pragma once

namespace ttd3d::presentation {

struct NativeRegionPacing {
    void Reset() { submitted_regions = 0; fleet_submitted = false; }
    void RegionSubmitted() { if (submitted_regions < 9) ++submitted_regions; }
    void FleetSubmitted() { fleet_submitted = true; }
    bool FleetDue() const { return !fleet_submitted && submitted_regions >= 9; }
    float IntervalSeconds(bool active_world, bool overview_ready, bool fleet_ready) const
    {
        return active_world && overview_ready && !fleet_ready && !fleet_submitted ? 0.10f : 1.0f;
    }

private:
    unsigned int submitted_regions = 0;
    bool fleet_submitted = false;
};

} // namespace ttd3d::presentation
