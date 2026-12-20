from pathlib import Path
import unittest


class NativeDepotParityTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.root = Path(__file__).resolve().parents[1]
        cls.header_a = (cls.root / "src/ttd3d_bridge_protocol.h").read_bytes()
        cls.header_b = (cls.root / "third_party/openttd/src/ttd3d_bridge_protocol.h").read_bytes()
        cls.header_text = cls.header_a.decode("utf-8")
        cls.bridge_text = (cls.root / "third_party/openttd/src/ttd3d_bridge.cpp").read_text(encoding="utf-8")

    @staticmethod
    def _extract_function(source: str, signature: str) -> str:
        start = source.index(signature)
        brace = source.index("{", start)
        depth = 0
        for idx in range(brace, len(source)):
            ch = source[idx]
            if ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
                if depth == 0:
                    return source[start : idx + 1]
        raise AssertionError(f"Unclosed function body for {signature}")

    def test_protocol_headers_are_byte_identical_and_preserve_v171(self):
        self.assertEqual(self.header_a, self.header_b)
        self.assertIn("VERSION = 171;", self.header_text)
        for token in (
            "CLONE_VEHICLE_SHARE_ORDERS = 1u << 0;",
            "CLONE_VEHICLE_USE_EXPLICIT_TILE = 1u << 1;",
            "SELL_TRAIN_CHAIN = 1u << 0;",
            "SEND_TO_DEPOT_SERVICE = 1u << 0;",
            "SEND_TO_DEPOT_MASS = 1u << 1;",
            "SEND_TO_DEPOT_VTYPE_SHIFT = 8;",
            "SEND_TO_DEPOT_LIST_TYPE_SHIFT = 16;",
            "Waypoint = 4, Depot = 5",
            "DEPOT_ENTITY_FLAG_CUSTOM_NAME = 1u << 0;",
        ):
            self.assertIn(token, self.header_text)

    def test_clone_vehicle_explicit_tile_without_silent_fallback(self):
        fn = self._extract_function(self.bridge_text, "void ProcessCloneVehicleCommand(int32_t sequence) noexcept")
        self.assertIn("Ttd3dBridge::CLONE_VEHICLE_SHARE_ORDERS", fn)
        self.assertIn("Ttd3dBridge::CLONE_VEHICLE_USE_EXPLICIT_TILE", fn)
        self.assertIn("shared_state->request_width", fn)
        self.assertIn("shared_state->request_height", fn)
        self.assertIn("dest_x >= Map::SizeX() || dest_y >= Map::SizeY()", fn)
        self.assertIn("dest_tile = TileXY(dest_x, dest_y);", fn)
        self.assertIn("Command<Commands::CloneVehicle>::Do(\n\t\t\t\tDoCommandFlag::QueryCost, dest_tile, vehicle->index, share_orders)", fn)
        self.assertIn("Command<Commands::CloneVehicle>::Post(callback, dest_tile, vehicle->index, share_orders)", fn)

    def test_sell_train_vehicle_supports_sell_chain(self):
        fn = self._extract_function(self.bridge_text, "void ProcessSellTrainVehicleCommand(int32_t sequence) noexcept")
        self.assertIn("const bool sell_chain = (shared_state->request_argument & Ttd3dBridge::SELL_TRAIN_CHAIN) != 0;", fn)
        self.assertIn("DoCommandFlag::QueryCost, vehicle->index, sell_chain, false, ClientID::Invalid", fn)
        self.assertIn("callback, vehicle->tile, vehicle->index,\n\t\t\t\t\tsell_chain, false, ClientID::Invalid", fn)

    def test_send_train_to_depot_supports_mass_send(self):
        fn = self._extract_function(self.bridge_text, "void ProcessSendTrainToDepotCommand(int32_t sequence) noexcept")
        self.assertIn("Ttd3dBridge::SEND_TO_DEPOT_SERVICE", fn)
        self.assertIn("Ttd3dBridge::SEND_TO_DEPOT_MASS", fn)
        self.assertIn("Ttd3dBridge::SEND_TO_DEPOT_VTYPE_SHIFT", fn)
        self.assertIn("Ttd3dBridge::SEND_TO_DEPOT_LIST_TYPE_SHIFT", fn)
        self.assertIn("raw_vtype >= 4u", fn)
        self.assertIn("raw_list_type >= to_underlying(VehicleListType::End)", fn)
        self.assertIn("VehicleListType::Company", fn)
        self.assertIn("DepotCommandFlag::MassSend", fn)
        self.assertIn("VehicleID::Invalid(), depot_flags, vli", fn)
        self.assertNotIn("shared_state->request_argument != 0", fn)

    def test_depot_entities_published_only_in_region_snapshot(self):
        append_fn = self._extract_function(self.bridge_text, "void AppendRegionDepot(")
        self.assertIn("Ttd3dBridge::EntityKind::Depot", append_fn)
        self.assertIn("Ttd3dBridge::DEPOT_ENTITY_FLAG_CUSTOM_NAME", append_fn)
        self.assertIn("GetString(STR_DEPOT_NAME, vtype, depot.index)", append_fn)

        publish_fn = self._extract_function(self.bridge_text, "void PublishRegionDepots(")
        self.assertIn("WaterTileType::Depot", publish_fn)
        self.assertIn("Depot::GetIfValid(DepotID{id})", publish_fn)
        self.assertIn("IsDepotTile(depot->xy)", publish_fn)

        list_entities_fn = self._extract_function(self.bridge_text, "void ProcessListEntities(int32_t sequence) noexcept")
        self.assertNotIn("EntityKind::Depot", list_entities_fn)

    def test_narrow_9eb3e5e_exports_applied_while_preserving_road_stop_metadata(self):
        self.assertIn("out.reserved |= static_cast<uint8_t>(to_underlying(GetShipDepotAxis(tile)) << 5);", self.bridge_text)
        self.assertIn("if (vehicle->type == VehicleType::Aircraft && !vehicle->IsPrimaryVehicle()) continue;", self.bridge_text)
        self.assertIn("IsAnyRoadStopTile(tile)", self.bridge_text)


if __name__ == "__main__":
    unittest.main()
