#include <catch2/catch_test_macros.hpp>

#include "ttd3d_bridge_protocol.h"
#include "../third_party/openttd/src/ttd3d_vehicle_service_request.h"

TEST_CASE("Only a custom mode selection can clamp the current service value",
          "[openttd][vehicle_service]") {
    using TTD3DBridge::IsVehicleServiceModeSwitch;
    CHECK(IsVehicleServiceModeSwitch(150, true, true, 150, false, false));
    CHECK(IsVehicleServiceModeSwitch(0, true, false, 0, false, false));
    CHECK(IsVehicleServiceModeSwitch(45, true, false, 45, true, true));
    CHECK(IsVehicleServiceModeSwitch(130, true, true, 130, true, false));
    CHECK_FALSE(IsVehicleServiceModeSwitch(91, true, true, 150, false, false));
    CHECK_FALSE(IsVehicleServiceModeSwitch(91, true, true, 91, true, true));
    CHECK_FALSE(IsVehicleServiceModeSwitch(45, false, false, 45, true, true));
}

TEST_CASE("An unrelated stock service reply cannot claim the bridge request",
          "[openttd][vehicle_service]") {
    // Distinct native summaries are opaque to the correlation logic.
    constexpr uint32_t bridge_summary = 100;
    constexpr uint32_t classic_summary = 101;
    constexpr TTD3DBridge::PendingNetworkVehicleService pending{42, 9, 18, 72, 2, 45, true, true};
    constexpr TTD3DBridge::PendingNetworkVehicleService empty{};
    CHECK_FALSE(empty.MatchesCommand(bridge_summary, bridge_summary, 72, 2, 45, true, true));
    CHECK_FALSE(pending.MatchesCommand(bridge_summary, classic_summary, 72, 2, 45, true, true));
    CHECK_FALSE(pending.MatchesCommand(bridge_summary, 0, 72, 2, 45, true, true));
    CHECK_FALSE(pending.MatchesCommand(bridge_summary, bridge_summary, 73, 2, 45, true, true));
    CHECK_FALSE(pending.MatchesCommand(bridge_summary, bridge_summary, 72, 3, 45, true, true));
    CHECK_FALSE(pending.MatchesCommand(bridge_summary, bridge_summary, 72, 2, 46, true, true));
    CHECK_FALSE(pending.MatchesCommand(bridge_summary, bridge_summary, 72, 2, 45, false, true));
    CHECK_FALSE(pending.MatchesCommand(bridge_summary, bridge_summary, 72, 2, 45, true, false));
    CHECK(pending.MatchesCommand(bridge_summary, bridge_summary, 72, 2, 45, true, true));
    CHECK_FALSE(pending.MatchesContext(43, 9, 18));
    CHECK_FALSE(pending.MatchesContext(42, 10, 18));
    CHECK_FALSE(pending.MatchesContext(42, 9, 19));
    CHECK(pending.MatchesContext(42, 9, 18));
}

TEST_CASE("Vehicle service detail extends the bridge tail and leaves the fleet layout fixed",
          "[openttd][vehicle_service]") {
    using namespace Ttd3dBridge;
    STATIC_REQUIRE(sizeof(VehicleRecord) == 40);
    STATIC_REQUIRE(sizeof(VehicleServiceRecord) == 292);
    STATIC_REQUIRE(offsetof(VehicleServiceRecord, display_label) == 36);
    STATIC_REQUIRE(offsetof(VehicleServiceRecord, mode_labels) == 196);
    STATIC_REQUIRE(offsetof(SharedState, vehicle_service) == 29303928);
    STATIC_REQUIRE(sizeof(SharedState) == 29304224);
}
