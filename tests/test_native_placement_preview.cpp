#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativePlacementPreview.hpp"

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
    road.hover_y = 28;
    road.road_axis = 0; // X-constrained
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
    CHECK(rp.has_direction_arrow);
    CHECK(rp.arrow_dx == 0);
    CHECK(rp.arrow_dy == 1);
}

TEST_CASE("Shipping-safe procedural preview pad and arrow meshes have valid geometry", "[presentation_3d][preview]") {
    const auto pad = BuildPreviewPadMesh();
    REQUIRE(pad.positions.size() == 24);
    REQUIRE(pad.indices.size() == 36);
    CHECK(pad.normals.size() == pad.positions.size());
    CHECK(pad.colors.size() == pad.positions.size());

    const auto arrow = BuildPreviewArrowMesh();
    REQUIRE(arrow.positions.size() > 30);
    REQUIRE(arrow.indices.size() % 3 == 0);
    CHECK(arrow.normals.size() == arrow.positions.size());
    CHECK(arrow.colors.size() == arrow.positions.size());

    MeshData overlay;
    AppendPreviewTileFrame(overlay, 1600.0f, 3200.0f, 200.0f, 1600.0f, NativePreviewColorToRgb(NativePreviewColorKind::Selection));
    AppendPreviewDirectionArrow(overlay, 1600.0f, 3200.0f, 200.0f, 1.0f, 0.0f);
    REQUIRE(overlay.positions.size() > 100);
    REQUIRE(overlay.indices.size() % 3 == 0);
    CHECK(overlay.colors.size() == overlay.positions.size());
}
