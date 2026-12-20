#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeClimatePalette.hpp"
#include "presentation_3d/NativeDiagDirection.hpp"
#include "presentation_3d/NativeIndustryVisual.hpp"
#include "presentation_3d/NativePlacementPreview.hpp"
#include "presentation_3d/ProceduralModels.hpp"
#include "ttd3d_bridge_protocol.h"
#include "presentation_3d/NativeRailPath.hpp"

using namespace ttd3d::presentation;

TEST_CASE("NativePlacementPreview computes directional depot entrance vectors accurately", "[presentation_3d][preview]") {
    NativePlacementPreviewInput in{};
    in.kind = NativePreviewKind::DirectionalFacility;
    in.hover_x = 40;
    in.hover_y = 50;

    in.depot_diag_dir = 0; // -X (NE)
    auto r0 = ComputeNativePlacementPreview(in);
    REQUIRE(r0.tiles.size() == 1);
    CHECK(r0.has_direction_arrow);
    CHECK(r0.arrow_dx == -1);
    CHECK(r0.arrow_dy == 0);
    CHECK(r0.color == NativePreviewColorKind::Selection);

    in.depot_diag_dir = 1; // +Y (SE)
    auto r1 = ComputeNativePlacementPreview(in);
    CHECK(r1.arrow_dx == 0);
    CHECK(r1.arrow_dy == 1);

    in.depot_diag_dir = 2; // +X (SW)
    in.shift_quote = true;
    auto r2 = ComputeNativePlacementPreview(in);
    CHECK(r2.arrow_dx == 1);
    CHECK(r2.arrow_dy == 0);
    CHECK(r2.color == NativePreviewColorKind::Quote);
}

TEST_CASE("NativePlacementPreview computes both ShipDepot two-tile axes and out-of-bounds rejection", "[presentation_3d][preview]") {
    NativePlacementPreviewInput in{};
    in.kind = NativePreviewKind::ShipDepot;
    in.hover_x = 20;
    in.hover_y = 30;
    in.ship_depot_axis = 0;
    auto rx = ComputeNativePlacementPreview(in);
    REQUIRE(rx.tiles.size() == 2);
    CHECK(rx.tiles[0].x == 20);
    CHECK(rx.tiles[1].x == 21);
    CHECK(rx.tiles[1].y == 30);
    CHECK(rx.in_bounds);

    in.ship_depot_axis = 1;
    auto ry = ComputeNativePlacementPreview(in);
    REQUIRE(ry.tiles.size() == 2);
    CHECK(ry.tiles[1].x == 20);
    CHECK(ry.tiles[1].y == 31);

    in.hover_y = 255;
    auto oob = ComputeNativePlacementPreview(in);
    CHECK_FALSE(oob.in_bounds);
    CHECK(oob.color == NativePreviewColorKind::ConfirmedInvalid);
}

TEST_CASE("NativePlacementPreview handles reverse road/rail/station drags and airport footprints", "[presentation_3d][preview]") {
    NativePlacementPreviewInput road{};
    road.kind = NativePreviewKind::RoadLine;
    road.dragging = true;
    road.drag_start_x = 15;
    road.drag_start_y = 20;
    road.hover_x = 12;
    road.hover_y = 21;
    road.road_axis = 0; // Dominant X drag (|dx|=3 > |dy|=1)
    auto rr = ComputeNativePlacementPreview(road);
    REQUIRE(rr.tiles.size() == 4); // x=12..15 at y=20
    CHECK(rr.tiles.front().x == 12);
    CHECK(rr.tiles.back().x == 15);
    CHECK(rr.tiles.back().y == 20);

    NativePlacementPreviewInput station{};
    station.kind = NativePreviewKind::RailStation;
    station.dragging = true;
    station.drag_start_x = 30;
    station.drag_start_y = 30;
    station.hover_x = 28;
    station.hover_y = 29;
    station.remove_mode = true;
    auto rs = ComputeNativePlacementPreview(station);
    REQUIRE(rs.tiles.size() == 6); // 3x2 rectangle
    CHECK(rs.color == NativePreviewColorKind::Remove);

    NativePlacementPreviewInput airport{};
    airport.kind = NativePreviewKind::Airport;
    airport.hover_x = 50;
    airport.hover_y = 50;
    airport.airport_type = 0; // Small 4x3
    auto ra = ComputeNativePlacementPreview(airport);
    CHECK(ra.tiles.size() == 12);

    NativePlacementPreviewInput rail_piece{};
    rail_piece.kind = NativePreviewKind::RailPiece;
    rail_piece.hover_x = 10;
    rail_piece.hover_y = 10;
    rail_piece.rail_piece_track = 1; // Track::Y
    auto rp = ComputeNativePlacementPreview(rail_piece);
    CHECK_FALSE(rp.has_direction_arrow);
    REQUIRE(rp.tiles.size() == 1);
    CHECK(rp.tiles[0].track_bit == 1); // The rail ribbon shows Track::Y, which has no travel direction.
    const auto& path = kNativeRailPaths[rp.tiles[0].track_bit];
    CHECK(path.start.x == 0.5f);
    CHECK(path.start.y == 0.0f);
    CHECK(path.end.x == 0.5f);
    CHECK(path.end.y == 1.0f);

    NativePlacementPreviewInput bridge{};
    bridge.kind = NativePreviewKind::BridgeSpan;
    bridge.dragging = true;
    bridge.drag_start_x = 20;
    bridge.drag_start_y = 20;
    bridge.hover_x = 16;
    bridge.hover_y = 21;
    auto rb = ComputeNativePlacementPreview(bridge);
    REQUIRE(rb.tiles.size() == 5); // 1-tile-wide span x=16..20 at y=20
    CHECK(rb.has_direction_arrow);
    CHECK(rb.arrow_dx == -1);
    CHECK(rb.arrow_dy == 0);
    CHECK(rb.in_bounds);
}

TEST_CASE("Shipping-safe procedural preview pad and arrow meshes have valid UE5 CW winding", "[presentation_3d][preview]") {
    auto verify_ue5_cw_winding = [](const MeshData& mesh) {
        REQUIRE(mesh.indices.size() >= 3);
        REQUIRE(mesh.indices.size() % 3 == 0);
        CHECK(mesh.normals.size() == mesh.positions.size());
        CHECK(mesh.colors.size() == mesh.positions.size());
        for (size_t i = 0; i < mesh.indices.size(); i += 3) {
            const Vec3f& a = mesh.positions[mesh.indices[i + 0]];
            const Vec3f& b = mesh.positions[mesh.indices[i + 1]];
            const Vec3f& c = mesh.positions[mesh.indices[i + 2]];
            const Vec3f& n = mesh.normals[mesh.indices[i + 0]];
            const Vec3f e1{c.x - a.x, c.y - a.y, c.z - a.z};
            const Vec3f e2{b.x - a.x, b.y - a.y, b.z - a.z};
            const Vec3f cross{
                e1.y * e2.z - e1.z * e2.y,
                e1.z * e2.x - e1.x * e2.z,
                e1.x * e2.y - e1.y * e2.x,
            };
            const float dot = cross.x * n.x + cross.y * n.y + cross.z * n.z;
            CHECK(dot >= 0.0f);
        }
    };

    const auto pad = BuildPreviewPadMesh();
    REQUIRE(pad.indices.size() == 36);
    verify_ue5_cw_winding(pad);

    const auto arrow = BuildPreviewArrowMesh();
    REQUIRE(arrow.positions.size() > 30);
    verify_ue5_cw_winding(arrow);

    MeshData overlay;
    AppendPreviewTileFrame(overlay, 1600.0f, 3200.0f, 200.0f, 1600.0f, NativePreviewColorToRgb(NativePreviewColorKind::Selection));
    AppendPreviewDirectionArrow(overlay, 1600.0f, 3200.0f, 200.0f, 1.0f, 0.0f);
    REQUIRE(overlay.positions.size() > 100);
    verify_ue5_cw_winding(overlay);
}

TEST_CASE("Road drag axis inference and rotated single-tile road preview", "[presentation_3d][preview]") {
    using namespace ttd3d::presentation;

    // Single-tile click respects preferred_axis (0 = X, 1 = Y).
    CHECK(ResolveNativeRoadDragAxis(10, 10, 10, 10, 0) == 0);
    CHECK(ResolveNativeRoadDragAxis(10, 10, 10, 10, 1) == 1);

    // Dominant Y drag overrides preferred_axis=0 so players can drag bends/junctions naturally.
    CHECK(ResolveNativeRoadDragAxis(10, 10, 11, 15, 0) == 1);
    // Dominant X drag overrides preferred_axis=1.
    CHECK(ResolveNativeRoadDragAxis(10, 10, 16, 11, 1) == 0);
    // Exact diagonal tie falls back to preferred_axis.
    CHECK(ResolveNativeRoadDragAxis(10, 10, 13, 13, 0) == 0);
    CHECK(ResolveNativeRoadDragAxis(10, 10, 13, 13, 1) == 1);

    NativePlacementPreviewInput in{};
    in.kind = NativePreviewKind::RoadLine;
    in.map_width = 64;
    in.map_height = 64;
    in.hover_x = 10;
    in.hover_y = 14;
    in.drag_start_x = 10;
    in.drag_start_y = 10;
    in.dragging = true;
    in.road_axis = 0; // preferred X, but dragging along Y
    const auto res = ComputeNativePlacementPreview(in);
    CHECK(res.tiles.size() == 5);
    CHECK(res.arrow_dx == 0);
    CHECK(res.arrow_dy == 1);
}

TEST_CASE("All four OpenTTD DiagDirections align preview arrow, tile delta, and Unreal yaw", "[presentation_3d][preview]") {
    using namespace ttd3d::presentation;

    struct Expected {
        uint8_t diag_dir;
        int32_t dx;
        int32_t dy;
        float yaw_deg;
    };
    const Expected cases[] = {
        {kNativeDiagDirNE, -1,  0, 180.0f},
        {kNativeDiagDirSE,  0,  1,  90.0f},
        {kNativeDiagDirSW,  1,  0,   0.0f},
        {kNativeDiagDirNW,  0, -1, 270.0f},
    };
    for (const auto& c : cases) {
        int32_t pdx = 0, pdy = 0;
        NativeDiagDirectionDelta(c.diag_dir, pdx, pdy);
        CHECK(pdx == c.dx);
        CHECK(pdy == c.dy);

        const auto delta = NativeDiagDirectionToTileDelta(c.diag_dir);
        CHECK(delta.dx == c.dx);
        CHECK(delta.dy == c.dy);
        CHECK(NativeDiagDirectionToUnrealYawDegrees(c.diag_dir) == c.yaw_deg);

        NativePlacementPreviewInput in{};
        in.kind = NativePreviewKind::DirectionalFacility;
        in.map_width = 64;
        in.map_height = 64;
        in.hover_x = 20;
        in.hover_y = 20;
        in.depot_diag_dir = c.diag_dir;
        const auto res = ComputeNativePlacementPreview(in);
        CHECK(res.has_direction_arrow);
        CHECK(res.arrow_dx == c.dx);
        CHECK(res.arrow_dy == c.dy);
    }
}

TEST_CASE("P1.10 station catchment-area tiles cover all 4 station types and clamp to map bounds", "[presentation_3d][preview][catchment]") {
    using namespace ttd3d::presentation;

    // Bus/Truck Stop (Road & Tram): 1x1 footprint, radius 3 -> 7x7 - 1 = 48 tiles
    NativePlacementPreviewResult stop_res{};
    stop_res.tiles.push_back({20, 20});
    PopulateNativeCatchmentTiles(stop_res, 3, 64, 64);
    CHECK(stop_res.catchment_radius == 3);
    CHECK(stop_res.catchment_tiles.size() == 48);

    // Rail Station: 2x1 footprint, radius 4 -> 10x9 - 2 = 88 tiles
    NativePlacementPreviewResult rail_res{};
    rail_res.tiles.push_back({20, 20});
    rail_res.tiles.push_back({21, 20});
    PopulateNativeCatchmentTiles(rail_res, 4, 64, 64);
    CHECK(rail_res.catchment_tiles.size() == 88);

    // Ship Dock: 2x1 footprint, radius 5 -> 12x11 - 2 = 130 tiles
    NativePlacementPreviewResult dock_res{};
    dock_res.tiles.push_back({20, 20});
    dock_res.tiles.push_back({21, 20});
    PopulateNativeCatchmentTiles(dock_res, 5, 64, 64);
    CHECK(dock_res.catchment_tiles.size() == 130);

    // Stock OpenTTD airport catchment radii (modified_catchment = true)
    CHECK(NativeAirportCatchmentRadius(0) == 4);  // Small
    CHECK(NativeAirportCatchmentRadius(1) == 5);  // City
    CHECK(NativeAirportCatchmentRadius(2) == 4);  // Heliport
    CHECK(NativeAirportCatchmentRadius(3) == 6);  // Metropolitan
    CHECK(NativeAirportCatchmentRadius(4) == 8);  // International
    CHECK(NativeAirportCatchmentRadius(5) == 4);  // Commuter
    CHECK(NativeAirportCatchmentRadius(6) == 4);  // Helidepot
    CHECK(NativeAirportCatchmentRadius(7) == 10); // Intercontinental
    CHECK(NativeAirportCatchmentRadius(8) == 4);  // Helistation
    CHECK(NativeAirportCatchmentRadius(9) == 4);  // OilRig
    // Uniform radius 4 when modified_catchment = false
    for (uint8_t at = 0; at <= 9; ++at) {
        CHECK(NativeAirportCatchmentRadius(at, false) == 4);
    }

    // Map-edge clamping: (0,0) with radius 3 -> 4x4 - 1 = 15 tiles
    NativePlacementPreviewResult corner_res{};
    corner_res.tiles.push_back({0, 0});
    PopulateNativeCatchmentTiles(corner_res, 3, 64, 64);
    CHECK(corner_res.catchment_tiles.size() == 15);

    // Catchment tile mesh builder produces valid non-empty geometry
    MeshData cm;
    AppendPreviewCatchmentTile(cm, 1600.0f, 1600.0f, 100.0f, 1600.0f, {0.18f, 0.86f, 0.52f});
    CHECK(cm.positions.size() == 24);
    CHECK(cm.indices.size() == 24);
}

TEST_CASE("P1.9 block, path, and semaphore 3D signals have distinct valid geometry", "[presentation_3d][signals]") {
    using namespace ttd3d::presentation;

    const auto block_g = ProceduralModels::BuildSignalPostMesh(true);
    const auto block_r = ProceduralModels::BuildSignalPostMesh(false);
    const auto path_g = ProceduralModels::BuildPathSignalPostMesh(true);
    const auto path_r = ProceduralModels::BuildPathSignalPostMesh(false);
    const auto sema_g = ProceduralModels::BuildSemaphoreSignalMesh(true);
    const auto sema_r = ProceduralModels::BuildSemaphoreSignalMesh(false);

    CHECK(block_g.IsValid());
    CHECK(block_r.IsValid());
    CHECK(path_g.IsValid());
    CHECK(path_r.IsValid());
    CHECK(sema_g.IsValid());
    CHECK(sema_r.IsValid());
    CHECK(path_g.positions.size() > block_g.positions.size());
    CHECK(path_r.positions.size() > block_r.positions.size());
}

TEST_CASE("P2.21 all 4 climate ground palettes produce finite, distinct, in-range RGB colors", "[presentation_3d][climate]") {
    using namespace ttd3d::presentation;

    auto check_valid = [](const Vec3f& c) {
        CHECK(std::isfinite(c.x));
        CHECK(std::isfinite(c.y));
        CHECK(std::isfinite(c.z));
        CHECK(c.x >= 0.0f); CHECK(c.x <= 1.0f);
        CHECK(c.y >= 0.0f); CHECK(c.y <= 1.0f);
        CHECK(c.z >= 0.0f); CHECK(c.z <= 1.0f);
    };

    const auto temp = NativeClimateGroundColor(0, false, false, false, 3);
    const auto arctic_low = NativeClimateGroundColor(1, false, false, false, 2);
    const auto arctic_snow = NativeClimateGroundColor(1, true, false, false, 8);
    const auto trop_desert = NativeClimateGroundColor(2, false, true, false, 2);
    const auto trop_rain = NativeClimateGroundColor(2, false, false, true, 3);
    const auto toyland = NativeClimateGroundColor(3, false, false, false, 4);

    for (const auto& c : {temp, arctic_low, arctic_snow, trop_desert, trop_rain, toyland}) {
        check_valid(c);
    }
    // Snow is bright white/blue-tinted; desert is warm golden; toyland is brighter than temperate.
    CHECK(arctic_snow.x > 0.85f);
    CHECK(arctic_snow.z > arctic_snow.x);
    CHECK(trop_desert.x > trop_desert.z);
    CHECK(trop_rain.y > trop_rain.x);
    CHECK(toyland.y > temp.y);
    CHECK(arctic_low.y < temp.y);
}

TEST_CASE("Multi-tile 3D industry compound scaling clamps cleanly across 1x1..6x6 footprints", "[presentation_3d][industry]") {
    using namespace ttd3d::presentation;

    const auto s1 = ComputeNativeIndustryCompoundScale(1, 1, 1600.0f);
    CHECK(s1.scale_xy >= 3.4f);
    CHECK(s1.scale_xy <= 5.2f);
    CHECK(s1.scale_z >= 3.1f);
    CHECK(s1.scale_z <= 4.8f);

    const auto s3 = ComputeNativeIndustryCompoundScale(3, 4, 1600.0f);
    CHECK(s3.scale_xy > s1.scale_xy);
    CHECK(s3.scale_z > s1.scale_z);

    const auto s6 = ComputeNativeIndustryCompoundScale(6, 6, 1600.0f);
    CHECK(s6.scale_xy == 5.2f);
    CHECK(s6.scale_z <= 4.8f);
}

TEST_CASE("PackOverviewIndustryType and UnpackOverviewIndustryType round-trip all 0..63 values", "[bridge][overview]") {
    for (uint8_t ind = 0; ind < 64; ++ind) {
        uint16_t flags = static_cast<uint16_t>((1u << 8) | (1u << 0)); // Industry + Clear bits preserved
        uint8_t slope = 0x1Fu;                                         // Low 7 bits preserved
        Ttd3dBridge::PackOverviewIndustryType(flags, slope, ind);
        CHECK(Ttd3dBridge::UnpackOverviewIndustryType(flags, slope) == ind);
        CHECK((flags & 0x07FFu) == ((1u << 8) | (1u << 0)));
        CHECK((slope & 0x7Fu) == 0x1Fu);
    }
}
