#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeHudLayout.hpp"

using namespace ttd3d::presentation;

TEST_CASE("NativeHudLayout guarantees zero overlap and zero clipping across window sizes", "[hud][layout]") {
    const struct {
        float w;
        float h;
        bool expect_compact;
    } viewports[] = {
        {800.0f, 600.0f, true},
        {1024.0f, 600.0f, true},
        {1024.0f, 768.0f, true},
        {1152.0f, 648.0f, true},
        {1280.0f, 720.0f, true},
        {1920.0f, 1080.0f, false},
        {2560.0f, 1440.0f, false},
    };

    for (const auto& vp : viewports) {
        const auto m = ComputeNativeHudLayout(vp.w, vp.h);
        REQUIRE(m.compact == vp.expect_compact);

        const auto left = m.left_panel_rect();
        const auto right = m.right_dock_rect(vp.w);
        const auto bottom = m.bottom_status_rect(vp.w, vp.h);

        // Horizontal non-overlap with >= 16px center clearance.
        REQUIRE(left.left >= 0.0f);
        REQUIRE(right.right() <= vp.w + 0.5f);
        REQUIRE(left.right() + 15.5f <= right.left);
        REQUIRE_FALSE(RectsOverlap(left, right));

        // Vertical non-overlap with bottom status bar.
        if (vp.w == 1024.0f && vp.h == 600.0f) REQUIRE(m.top_bar_height >= 84.0f);
        REQUIRE(left.top >= m.margin + m.top_bar_height);
        REQUIRE(right.top >= m.margin + m.top_bar_height);
        REQUIRE(left.bottom() <= bottom.top + 0.5f);
        REQUIRE(right.bottom() <= bottom.top + 0.5f);
        REQUIRE_FALSE(RectsOverlap(left, bottom));
        REQUIRE_FALSE(RectsOverlap(right, bottom));

        // Scrollable sub-regions remain usable on small windows.
        REQUIRE(m.palette_scroll_max_height >= 140.0f);
        REQUIRE(m.depot_vehicles_max_height >= 72.0f);
        REQUIRE(m.depot_engines_max_height >= 120.0f);
        REQUIRE(m.fleet_list_max_height >= 96.0f);
        REQUIRE(m.fleet_list_max_height <= 220.0f);
        REQUIRE(m.fleet_list_max_height < m.right_dock_max_height * 0.5f);

        // Top bar fits inside viewport width and Aircraft overlay never overlaps Right Dock or Bottom Status.
        const auto top = m.top_bar_rect();
        const auto air = m.aircraft_panel_rect();
        REQUIRE(top.right() <= vp.w + 0.5f);
        REQUIRE(air.left >= 0.0f);
        REQUIRE(air.right() + 15.5f <= right.left);
        REQUIRE_FALSE(RectsOverlap(air, right));
        REQUIRE_FALSE(RectsOverlap(air, bottom));
    }
    Ttd3dBridge::VehicleRecord vehicle{};
    vehicle.id = 7; vehicle.vehicle_type = 0; vehicle.owner = 2; vehicle.role_flags = 1;
    Ttd3dBridge::VehicleDetailRecord detail{}; detail.id = 7;
    REQUIRE(HasValidNativeFleetSelection(&vehicle, 1, &detail, 1, 7, 0, 2, true));
    REQUIRE_FALSE(HasValidNativeFleetSelection(&vehicle, 1, &detail, 1, -1, 0, 2, true));
    REQUIRE_FALSE(HasValidNativeFleetSelection(&vehicle, 1, &detail, 1, 7, 0, 3, true));
    REQUIRE_FALSE(HasValidNativeFleetSelection(&vehicle, 1, &detail, 1, 7, 1, 2, true));
    REQUIRE_FALSE(HasValidNativeFleetSelection(&vehicle, 1, nullptr, 0, 7, 0, 2, true));
    vehicle.id = 0; vehicle.role_flags = 0x08; vehicle.consist_head_id = 0;
    REQUIRE(CanSellNativeTrainPart(&vehicle, nullptr, 2, true));
    REQUIRE_FALSE(CanSellNativeTrainPart(&vehicle, nullptr, 3, true));
    REQUIRE_FALSE(CanSellNativeTrainPart(&vehicle, nullptr, 2, false));
    vehicle.id = 7; vehicle.role_flags = 0; vehicle.consist_head_id = 9;
    detail.id = 9; detail.state_flags = 0x10;
    REQUIRE(CanSellNativeTrainPart(&vehicle, &detail, 2, true));
    detail.state_flags = 0;
    REQUIRE_FALSE(CanSellNativeTrainPart(&vehicle, &detail, 2, true));
    REQUIRE_FALSE(HasValidNativeFleetSelection(&vehicle, 1, &detail, 1, 7, 0, 2, true));
}

TEST_CASE("NativeDepotDockFocus prevents depot and fleet panels from stacking in the right dock", "[hud][depot][focus]") {
    // Neither open -> neither shown.
    REQUIRE_FALSE(ShouldShowRightDockDepot(false, false, NativeDepotDockFocus::Auto));
    REQUIRE_FALSE(ShouldShowRightDockFleet(false, false, NativeDepotDockFocus::Auto));

    // Only depot open -> depot shown regardless of stale Fleet preference.
    REQUIRE(ShouldShowRightDockDepot(true, false, NativeDepotDockFocus::Fleet));
    REQUIRE_FALSE(ShouldShowRightDockFleet(true, false, NativeDepotDockFocus::Fleet));

    // Only fleet open -> fleet shown regardless of stale Depot preference.
    REQUIRE_FALSE(ShouldShowRightDockDepot(false, true, NativeDepotDockFocus::Depot));
    REQUIRE(ShouldShowRightDockFleet(false, true, NativeDepotDockFocus::Depot));

    // Both open -> mutually exclusive based on preferred focus (never both simultaneously!).
    REQUIRE(ShouldShowRightDockDepot(true, true, NativeDepotDockFocus::Auto));
    REQUIRE_FALSE(ShouldShowRightDockFleet(true, true, NativeDepotDockFocus::Auto));

    REQUIRE(ShouldShowRightDockDepot(true, true, NativeDepotDockFocus::Depot));
    REQUIRE_FALSE(ShouldShowRightDockFleet(true, true, NativeDepotDockFocus::Depot));

    REQUIRE_FALSE(ShouldShowRightDockDepot(true, true, NativeDepotDockFocus::Fleet));
    REQUIRE(ShouldShowRightDockFleet(true, true, NativeDepotDockFocus::Fleet));
}

TEST_CASE("Depot tile matching recognizes all 4 native depot/hangar types accurately", "[hud][depot]") {
    Ttd3dBridge::TileRecord rail_depot{};
    rail_depot.feature_flags = 0x08;
    REQUIRE(IsTileMatchingSelectedDepot(rail_depot, 0));
    REQUIRE_FALSE(IsTileMatchingSelectedDepot(rail_depot, 1));
    REQUIRE_FALSE(IsTileMatchingSelectedDepot(rail_depot, 2));
    REQUIRE_FALSE(IsTileMatchingSelectedDepot(rail_depot, 3));

    Ttd3dBridge::TileRecord road_depot{};
    road_depot.feature_flags = 0x10;
    REQUIRE(IsTileMatchingSelectedDepot(road_depot, 1));
    REQUIRE_FALSE(IsTileMatchingSelectedDepot(road_depot, 0));

    Ttd3dBridge::TileRecord ship_depot{};
    ship_depot.tile_type = 6;
    ship_depot.reserved = 3; // WaterTileType::Depot
    REQUIRE(IsTileMatchingSelectedDepot(ship_depot, 2));
    ship_depot.reserved = 2; // WaterTileType::Lock
    REQUIRE_FALSE(IsTileMatchingSelectedDepot(ship_depot, 2));

    Ttd3dBridge::TileRecord airport_tile{};
    airport_tile.tile_type = 5;
    airport_tile.station_type = 1; // Airport
    REQUIRE(IsTileMatchingSelectedDepot(airport_tile, 3));
    airport_tile.station_type = 3; // Bus stop
    REQUIRE_FALSE(IsTileMatchingSelectedDepot(airport_tile, 3));
}

TEST_CASE("Road vs Tram depot compatibility filters road and tram engines cleanly", "[hud][depot]") {
    Ttd3dBridge::RoadTypeRecord road_types[2]{};
    road_types[0].type = 0;
    road_types[0].flags = 0x03; // Road (not tram)
    road_types[1].type = 2;
    road_types[1].flags = 0x07; // Tram (bit 2 set)

    Ttd3dBridge::EngineRecord bus{};
    bus.vehicle_type = 1;
    bus.reserved[1] = 0;

    Ttd3dBridge::EngineRecord tram{};
    tram.vehicle_type = 1;
    tram.reserved[1] = 2;

    // Road depot selected: allows bus, rejects tram.
    REQUIRE(IsEngineCompatibleWithDepot(bus, 1, true, false, road_types, 2, 0));
    REQUIRE_FALSE(IsEngineCompatibleWithDepot(tram, 1, true, false, road_types, 2, 0));

    // Tram depot selected: allows tram, rejects bus.
    REQUIRE(IsEngineCompatibleWithDepot(tram, 1, true, true, road_types, 2, 0));
    REQUIRE_FALSE(IsEngineCompatibleWithDepot(bus, 1, true, true, road_types, 2, 0));

    // No depot selected yet: shows both so player can pick freely.
    REQUIRE(IsEngineCompatibleWithDepot(bus, 1, false, false, road_types, 2, 0));
    REQUIRE(IsEngineCompatibleWithDepot(tram, 1, false, false, road_types, 2, 0));
}

TEST_CASE("Train engine and wagon sub-filter separates locomotives and wagons", "[hud][depot]") {
    Ttd3dBridge::EngineRecord loco{};
    loco.vehicle_type = 0;
    loco.flags = 0x00;

    Ttd3dBridge::EngineRecord wagon{};
    wagon.vehicle_type = 0;
    wagon.flags = 0x01;

    REQUIRE(IsEngineCompatibleWithDepot(loco, 0, true, false, nullptr, 0, 0));
    REQUIRE(IsEngineCompatibleWithDepot(wagon, 0, true, false, nullptr, 0, 0));
    REQUIRE(IsEngineCompatibleWithDepot(loco, 0, true, false, nullptr, 0, 1));
    REQUIRE_FALSE(IsEngineCompatibleWithDepot(wagon, 0, true, false, nullptr, 0, 1));
    REQUIRE_FALSE(IsEngineCompatibleWithDepot(loco, 0, true, false, nullptr, 0, 2));
    REQUIRE(IsEngineCompatibleWithDepot(wagon, 0, true, false, nullptr, 0, 2));
}

TEST_CASE("IsVehicleInSelectedDepot identifies owned stopped vehicles at depot", "[hud][depot]") {
    Ttd3dBridge::VehicleRecord v{};
    v.id = 42;
    v.vehicle_type = 0;
    v.owner = 0;
    v.role_flags = 0x01; // front engine
    v.x = 12 * Ttd3dBridge::WORLD_UNITS_PER_TILE + 8;
    v.y = 34 * Ttd3dBridge::WORLD_UNITS_PER_TILE + 8;

    Ttd3dBridge::VehicleDetailRecord detail{};
    detail.id = 42;
    detail.state_flags = 0x10; // stopped in depot

    REQUIRE(IsVehicleInSelectedDepot(v, &detail, 0, 12, 34, 0, true));
    // Foreign company excluded
    REQUIRE_FALSE(IsVehicleInSelectedDepot(v, &detail, 0, 12, 34, 1, true));
    // Running vehicle (not stopped in depot) excluded
    detail.state_flags = 0x00;
    REQUIRE_FALSE(IsVehicleInSelectedDepot(v, &detail, 0, 12, 34, 0, true));
    // Distant depot excluded
    detail.state_flags = 0x10;
    REQUIRE_FALSE(IsVehicleInSelectedDepot(v, &detail, 0, 20, 34, 0, true));
}

TEST_CASE("FormatDepotKindLabel and FormatNativeModeHint provide player-friendly labels", "[hud][depot]") {
    REQUIRE(std::string(FormatDepotKindLabel(0, false)) == "Train Depot");
    REQUIRE(std::string(FormatDepotKindLabel(1, false)) == "Road Depot");
    REQUIRE(std::string(FormatDepotKindLabel(1, true)) == "Tram Depot");
    REQUIRE(std::string(FormatDepotKindLabel(2, false)) == "Ship Depot");
    REQUIRE(std::string(FormatDepotKindLabel(3, false)) == "Aircraft Hangar");

    REQUIRE(std::string(FormatNativeModeHint(NativeStatusHintKind::Build, false)).find("Shift") != std::string::npos);
    REQUIRE(std::string(FormatNativeModeHint(NativeStatusHintKind::Remove, false)).find("Remove") != std::string::npos);
    REQUIRE(std::string(FormatNativeModeHint(NativeStatusHintKind::OrderPick, false)).find("2+") != std::string::npos);
    REQUIRE(std::string(FormatNativeModeHint(NativeStatusHintKind::BuyVehicle, true)).find("Depot selected") != std::string::npos);
}

TEST_CASE("Protocol-169 depot rename and order clone/share guards validate inputs", "[hud][depot][p169]") {
    REQUIRE(IsDepotRenameSupported(0, 7));
    REQUIRE(IsDepotRenameSupported(1, 0));
    REQUIRE(IsDepotRenameSupported(2, 65535));
    REQUIRE_FALSE(IsDepotRenameSupported(0, 0xFFFFFFFFu)); // Missing DepotID
    REQUIRE_FALSE(IsDepotRenameSupported(3, 7));            // Airport uses Station rename

    // Share (0) & Copy (1) require a distinct valid source vehicle.
    REQUIRE(CanCloneOrShareOrders(10, 5, 0));
    REQUIRE(CanCloneOrShareOrders(10, 5, 1));
    REQUIRE_FALSE(CanCloneOrShareOrders(10, 10, 0));
    REQUIRE_FALSE(CanCloneOrShareOrders(10, -1, 1));
    REQUIRE_FALSE(CanCloneOrShareOrders(-1, 5, 0));

    // Unshare (2) only requires a valid destination vehicle.
    REQUIRE(CanCloneOrShareOrders(10, -1, 2));
    REQUIRE(CanCloneOrShareOrders(10, 10, 2));
    REQUIRE_FALSE(CanCloneOrShareOrders(-1, 5, 2));

    // Unknown clone mode rejected.
    REQUIRE_FALSE(CanCloneOrShareOrders(10, 5, 3));
}

TEST_CASE("NativeReliabilityToPercent scales OpenTTD 0..65535 reliability to 0..100%", "[hud][reliability]") {
    REQUIRE(NativeReliabilityToPercent(0) == 0);
    REQUIRE(NativeReliabilityToPercent(32768) == 50);
    REQUIRE(NativeReliabilityToPercent(56400) == 86); // Previously displayed as 564% via /100
    REQUIRE(NativeReliabilityToPercent(65535) == 100);
}
