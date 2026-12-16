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
