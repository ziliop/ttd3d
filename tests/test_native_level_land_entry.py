from pathlib import Path
import unittest


class NativeLevelLandEntryTest(unittest.TestCase):
    def test_quote_uses_distinct_query_without_posting(self):
        root = Path(__file__).resolve().parents[1]
        protocol = (root / "src/ttd3d_bridge_protocol.h").read_text(encoding="utf-8")
        self.assertIn("EstimateLevelLand = 158", protocol)
        bridge = (root / "third_party/openttd/src/ttd3d_bridge.cpp").read_text(encoding="utf-8")
        start = bridge.index("if (kind == Ttd3dBridge::RequestKind::EstimateLevelLand) {", bridge.index("RequestKind::LevelLand ||"))
        end = bridge.index("PostNativeCommand(request_sequence, estimate", start)
        quote = bridge[start:end]
        self.assertIn("PublishCommandResponse(request_sequence);", quote)
        self.assertIn("return;", quote)
        self.assertNotIn("::Post(", quote)

    def test_native_press_starts_drag_before_unsupported_tool_return(self):
        source = (Path(__file__).resolve().parents[1] / "ue_project/Source/Ttd3dGame/Private/TtdPlayerController.cpp").read_text(encoding="utf-8")
        start = source.index("if (ToolMode == ETtdToolMode::LevelLand || ToolMode == ETtdToolMode::BuildRoad")
        end = source.index('SelectedDescription = TEXT("This tool is not connected', start)
        branch = source[start:end]
        self.assertIn("bDraggingTool = true;", branch)
        self.assertIn("DragStartTile = HoveredTile;", branch)
        self.assertIn("return;", branch)
        self.assertIn("WorldActor->LevelLandArea(DragStartTile, HoveredTile, bDiagonal, DragModifiers.bShift);", source)

    def test_native_land_and_water_drags_reach_existing_quote_handlers(self):
        source = (Path(__file__).resolve().parents[1] / "ue_project/Source/Ttd3dGame/Private/TtdPlayerController.cpp").read_text(encoding="utf-8")
        start = source.index("if (ToolMode == ETtdToolMode::LevelLand || ToolMode == ETtdToolMode::BuildRoad")
        branch = source[start:source.index("bDraggingTool = true;", start)]
        for tool in ("BuyLand", "BuildCanal", "BuildSea", "BuildRiver"):
            self.assertIn(f"ToolMode == ETtdToolMode::{tool}", branch)
        self.assertIn("WorldActor->BuyLandArea(DragStartTile, HoveredTile, bDiagonal, bQuoteOnly);", source)
        self.assertIn("WorldActor->BuildNativeWaterLine(DragStartTile, HoveredTile, WaterKind, bDiagonal, bQuoteOnly);", source)


if __name__ == "__main__":
    unittest.main()
