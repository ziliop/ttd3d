#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeCommandParityEncoding.hpp"
#include "ttd3d_bridge_protocol.h"

using namespace ttd3d::presentation;

TEST_CASE("Phase A quote flag matches bridge protocol bit", "[parity][encoding]") {
    STATIC_REQUIRE(kNativeQuoteOnlyFlag == Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY);
    STATIC_REQUIRE(kNativeJoinAdjacentFlag == Ttd3dBridge::REQUEST_FLAG_JOIN_ADJACENT);
    STATIC_REQUIRE(kNativeRemoveRoadFlag == Ttd3dBridge::REQUEST_FLAG_REMOVE_ROAD);
    STATIC_REQUIRE(kNativeDiagonalFlag == Ttd3dBridge::REQUEST_FLAG_DIAGONAL);
}

TEST_CASE("Protocol 170 preserves request IDs and registers RequestKind 145..157", "[parity][protocol169]") {
    using namespace Ttd3dBridge;
    STATIC_REQUIRE(VERSION == 170);
    STATIC_REQUIRE(sizeof(SharedState) == 31679904);
    STATIC_REQUIRE(static_cast<uint32_t>(RequestKind::RemoveRoadStop) == 145);
    STATIC_REQUIRE(static_cast<uint32_t>(RequestKind::BuildBuoy) == 146);
    STATIC_REQUIRE(static_cast<uint32_t>(RequestKind::BuildRoadWaypoint) == 147);
    STATIC_REQUIRE(static_cast<uint32_t>(RequestKind::RemoveRoadWaypoint) == 148);
    STATIC_REQUIRE(static_cast<uint32_t>(RequestKind::RenameStation) == 149);
    STATIC_REQUIRE(static_cast<uint32_t>(RequestKind::RenameDepot) == 150);
    STATIC_REQUIRE(static_cast<uint32_t>(RequestKind::CloneOrder) == 151);
    STATIC_REQUIRE(static_cast<uint32_t>(RequestKind::ForceTrainProceed) == 152);
    STATIC_REQUIRE(static_cast<uint32_t>(RequestKind::TurnRoadVehicle) == 153);
    STATIC_REQUIRE(static_cast<uint32_t>(RequestKind::OpenCloseAirport) == 154);
    STATIC_REQUIRE(static_cast<uint32_t>(RequestKind::MassStartStop) == 155);
    STATIC_REQUIRE(static_cast<uint32_t>(RequestKind::DepotMassSell) == 156);
    STATIC_REQUIRE(static_cast<uint32_t>(RequestKind::BuildObjectArea) == 157);
}

TEST_CASE("Rail build/remove and long-rail packing preserves quote flag and validates bounds", "[parity][encoding]") {
    const uint32_t packed = PackNativeRailArg(3, 2, true);
    NativeRailArg decoded{};
    REQUIRE(TryUnpackNativeRailArg(packed, 64, decoded));
    CHECK(decoded.track == 3);
    CHECK(decoded.rail_type == 2);
    CHECK(decoded.quote_only);

    NativeRailArg invalid{};
    CHECK_FALSE(TryUnpackNativeRailArg(PackNativeRailArg(6, 0, true), 64, invalid));
    CHECK_FALSE(TryUnpackNativeRailArg(PackNativeRailArg(0, 64, false), 64, invalid));
}

TEST_CASE("Road removal packing stays backwards-compatible with legacy axis-only values", "[parity][encoding]") {
    NativeRoadArg legacy_x{};
    REQUIRE(TryUnpackNativeRoadArg(0u, 64, legacy_x));
    CHECK(legacy_x.axis == 0);
    CHECK(legacy_x.road_type == 0);
    CHECK_FALSE(legacy_x.quote_only);

    NativeRoadArg legacy_y{};
    REQUIRE(TryUnpackNativeRoadArg(1u, 64, legacy_y));
    CHECK(legacy_y.axis == 1);
    CHECK(legacy_y.road_type == 0);
    CHECK_FALSE(legacy_y.quote_only);

    NativeRoadArg quoted_tram{};
    REQUIRE(TryUnpackNativeRoadArg(PackNativeRoadArg(1, 3, true), 64, quoted_tram));
    CHECK(quoted_tram.axis == 1);
    CHECK(quoted_tram.road_type == 3);
    CHECK(quoted_tram.quote_only);

    NativeRoadArg invalid{};
    CHECK_FALSE(TryUnpackNativeRoadArg(PackNativeRoadArg(2, 0, false), 64, invalid));
    CHECK_FALSE(TryUnpackNativeRoadArg(PackNativeRoadArg(0, 64, false), 64, invalid));
}

TEST_CASE("BuildRoadStop bit 3 and tram road types force drive-through while preserving bay stops", "[parity][encoding]") {
    NativeBuildRoadStopArg bay{};
    REQUIRE(TryUnpackBuildRoadStopArg(PackBuildRoadStopArg(false, 2, false, 0, true), 64, false, bay));
    CHECK_FALSE(bay.is_truck);
    CHECK(bay.direction == 2);
    CHECK_FALSE(bay.is_drive_through);
    CHECK(bay.road_type == 0);
    CHECK(bay.quote_only);

    NativeBuildRoadStopArg dt_explicit{};
    REQUIRE(TryUnpackBuildRoadStopArg(PackBuildRoadStopArg(true, 1, true, 0, false), 64, false, dt_explicit));
    CHECK(dt_explicit.is_truck);
    CHECK(dt_explicit.direction == 1);
    CHECK(dt_explicit.is_drive_through);

    NativeBuildRoadStopArg tram_auto{};
    REQUIRE(TryUnpackBuildRoadStopArg(PackBuildRoadStopArg(false, 0, false, 1, false), 64, true, tram_auto));
    CHECK(tram_auto.is_drive_through);
    CHECK(tram_auto.road_type == 1);
}

TEST_CASE("Protocol-169 Tier 1 command argument codecs round-trip cleanly", "[parity][encoding]") {
    const auto stop = UnpackRemoveRoadStopArg(PackRemoveRoadStopArg(true, true, true));
    CHECK(stop.is_truck);
    CHECK(stop.remove_road);
    CHECK(stop.quote_only);

    NativeRoadWaypointArg wp{};
    REQUIRE(TryUnpackRoadWaypointArg(PackRoadWaypointArg(1, true, true), wp));
    CHECK(wp.axis == 1);
    CHECK(wp.adjacent);
    CHECK(wp.quote_only);
    CHECK_FALSE(TryUnpackRoadWaypointArg(2u, wp));

    NativeCloneOrderArg clone{};
    REQUIRE(TryUnpackCloneOrderArg(PackCloneOrderArg(420, NativeCloneOrderMode::Copy), clone));
    CHECK(clone.source_vehicle_id == 420);
    CHECK(clone.mode == NativeCloneOrderMode::Copy);
    CHECK_FALSE(TryUnpackCloneOrderArg(0x00030001u, clone));

    NativeMassStartStopArg mass{};
    REQUIRE(TryUnpackMassStartStopArg(PackMassStartStopArg(true, false, 2), mass));
    CHECK(mass.do_start);
    CHECK_FALSE(mass.vehicle_list_window);
    CHECK(mass.vehicle_type == 2);
    CHECK_FALSE(TryUnpackMassStartStopArg(PackMassStartStopArg(true, false, 4), mass));

    const auto obj = UnpackObjectAreaArg(PackObjectAreaArg(17, 3, true, true));
    CHECK(obj.object_type == 17);
    CHECK(obj.view == 3);
    CHECK(obj.diagonal);
    CHECK(obj.quote_only);
}

TEST_CASE("Protocol 170 depot parity flags and EntityKind::Depot stay backward-compatible", "[parity][depot]") {
    using namespace Ttd3dBridge;
    STATIC_REQUIRE(VERSION == 170);
    STATIC_REQUIRE(sizeof(SharedState) == 31679904);
    STATIC_REQUIRE(CLONE_VEHICLE_SHARE_ORDERS == (1u << 0));
    STATIC_REQUIRE(CLONE_VEHICLE_USE_EXPLICIT_TILE == (1u << 1));
    STATIC_REQUIRE(SELL_TRAIN_CHAIN == (1u << 0));
    STATIC_REQUIRE(SEND_TO_DEPOT_SERVICE == (1u << 0));
    STATIC_REQUIRE(SEND_TO_DEPOT_MASS == (1u << 1));
    STATIC_REQUIRE(SEND_TO_DEPOT_VTYPE_SHIFT == 8);
    STATIC_REQUIRE(SEND_TO_DEPOT_LIST_TYPE_SHIFT == 16);
    STATIC_REQUIRE(static_cast<uint8_t>(EntityKind::Depot) == 5);
    STATIC_REQUIRE(DEPOT_ENTITY_FLAG_CUSTOM_NAME == (1u << 0));
}
