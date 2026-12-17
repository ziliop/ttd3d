from pathlib import Path
import unittest

class NativeRoadStopMetadataTest(unittest.TestCase):
    def test_station_metadata_uses_station_safe_native_accessors(self):
        root = Path(__file__).resolve().parents[1]
        a = (root / "src/ttd3d_bridge_protocol.h").read_bytes()
        b = (root / "third_party/openttd/src/ttd3d_bridge_protocol.h").read_bytes()
        self.assertEqual(a, b)
        header = a.decode()
        self.assertIn("ROAD_STOP_DIRECTION_MASK = 0x03", header)
        self.assertIn("ROAD_STOP_DRIVE_THROUGH = 0x04", header)
        native = (root / "third_party/openttd/src/ttd3d_bridge.cpp").read_text(encoding="utf-8")
        station = native[native.index("if (tile_type == TileType::Station) {"): ]
        station = station[:station.index("} else if (tile_type == TileType::Industry)")]
        self.assertIn("IsAnyRoadStopTile(tile)", station)
        self.assertIn("GetDriveThroughStopAxis(tile)", station)
        self.assertIn("GetBayRoadStopDir(tile)", station)
        self.assertIn("GetRoadTypeTram(tile)", station)
        self.assertIn("out.signal_reserved = edges.base()", station)
        self.assertNotIn("GetRoadBits(tile", station)

if __name__ == "__main__":
    unittest.main()
