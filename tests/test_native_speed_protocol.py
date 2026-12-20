from pathlib import Path
import unittest

class NativeSpeedProtocolTest(unittest.TestCase):
    def test_separate_speed_strings_preserve_raw_and_use_native_formatter(self):
        root = Path(__file__).resolve().parents[1]
        header = (root / "src/ttd3d_bridge_protocol.h").read_text(encoding="utf-8")
        native = (root / "third_party/openttd/src/ttd3d_bridge.cpp").read_text(encoding="utf-8")
        self.assertIn("VERSION = 171", header)
        self.assertIn("char display_speed_text[64]", header)
        self.assertEqual(header.count("char display_max_speed_text[64]"), 2)
        self.assertIn("out.speed = vehicle.cur_speed;", native)
        self.assertIn("NativeSpeedText(vehicle.GetDisplaySpeed(), vehicle.type)", native)
        self.assertIn("NativeSpeedText(vehicle->GetDisplayMaxSpeed(), vehicle->type)", native)
        self.assertIn("NativeSpeedText(engine->GetDisplayMaxSpeed(), engine->type)", native)
        self.assertIn("STR_PURCHASE_SORT_DETAILS_SPEED, packed", native)
        self.assertGreaterEqual(native.count("speed_text_cache.clear();"), 2)

if __name__ == "__main__":
    unittest.main()
