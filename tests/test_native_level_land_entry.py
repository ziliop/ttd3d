from pathlib import Path
import unittest


class NativeLevelLandEntryTest(unittest.TestCase):
    def test_native_press_starts_drag_before_unsupported_tool_return(self):
        source = (Path(__file__).resolve().parents[1] / "ue_project/Source/Ttd3dGame/Private/TtdPlayerController.cpp").read_text(encoding="utf-8")
        start = source.index("if (ToolMode == ETtdToolMode::LevelLand || ToolMode == ETtdToolMode::BuildRoad")
        end = source.index('SelectedDescription = TEXT("This tool is not connected', start)
        branch = source[start:end]
        self.assertIn("bDraggingTool = true;", branch)
        self.assertIn("DragStartTile = HoveredTile;", branch)
        self.assertIn("return;", branch)
        self.assertIn("WorldActor->LevelLandArea(DragStartTile, HoveredTile, bDiagonal);", source)


if __name__ == "__main__":
    unittest.main()
