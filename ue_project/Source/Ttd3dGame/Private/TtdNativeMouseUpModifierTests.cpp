#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "TtdNativeMouseUpModifierCapture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativeMouseUpModifierCaptureTest,
    "Ttd3d.OpenTTD.RailStationModifiersAtMouseUp",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativeMouseUpModifierCaptureTest::RunTest(const FString& Parameters)
{
    using EModifierKey = FTtdNativeMouseUpModifierCapture::EModifierKey;
    FTtdNativeMouseUpModifierCapture Capture;

    Capture.SetModifierKey(EModifierKey::LeftControl, true);
    Capture.OnLeftMouseButtonPressed();
    Capture.OnLeftMouseButtonReleased(false, true, false);
    Capture.SetModifierKey(EModifierKey::LeftControl, false); // Chord released after mouse-up.
    auto Modifiers = Capture.Consume(false, false);
    TestTrue(TEXT("Ctrl held at mouse-up survives a later key-up before PlayerTick"), Modifiers.bControl);
    TestFalse(TEXT("Shift is absent when not held at mouse-up"), Modifiers.bShift);

    Capture.SetModifierKey(EModifierKey::LeftControl, true);
    Capture.OnLeftMouseButtonPressed();
    Capture.SetModifierKey(EModifierKey::LeftControl, false); // Deliberately released before mouse-up.
    Capture.OnLeftMouseButtonReleased(false, false, false);
    Modifiers = Capture.Consume(true, true);
    TestFalse(TEXT("Ctrl released before mouse-up does not open the picker"), Modifiers.bControl);
    TestFalse(TEXT("Exact mouse-up snapshot also suppresses stale Shift fallback"), Modifiers.bShift);

    Capture.SetModifierKey(EModifierKey::LeftShift, true);
    Capture.OnLeftMouseButtonPressed();
    Capture.OnLeftMouseButtonReleased(false, false, true);
    Capture.SetModifierKey(EModifierKey::LeftShift, false);
    Modifiers = Capture.Consume(false, false);
    TestTrue(TEXT("Shift held at mouse-up preserves quote-only intent"), Modifiers.bShift);

    // A new mouse-down invalidates an unconsumed release snapshot. This models
    // two clicks arriving before PlayerTick in the same frame.
    Capture.SetModifierKey(EModifierKey::RightControl, true);
    Capture.OnLeftMouseButtonPressed();
    Capture.OnLeftMouseButtonReleased(false, false, false);
    Capture.SetModifierKey(EModifierKey::RightControl, false);
    Capture.OnLeftMouseButtonPressed();
    Capture.OnLeftMouseButtonReleased(false, false, false);
    Modifiers = Capture.Consume(false, false);
    TestFalse(TEXT("Rapid unmodified click cannot reuse the prior Ctrl release snapshot"), Modifiers.bControl);
    TestFalse(TEXT("Rapid click leaves no stale Shift state"), Modifiers.bShift);

    Capture.SetModifierKey(EModifierKey::LeftControl, true);
    Capture.OnLeftMouseButtonPressed();
    Capture.OnLeftMouseButtonReleased(true, false, false); // Slate key-up was absorbed before mouse-up.
    Modifiers = Capture.Consume(true, true);
    TestFalse(TEXT("Live Slate state overrides stale raw Ctrl-down bookkeeping"), Modifiers.bControl);
    TestFalse(TEXT("Live Slate state overrides stale Shift fallback"), Modifiers.bShift);

    Capture.SetModifierKey(EModifierKey::LeftControl, false);
    Capture.SetModifierKey(EModifierKey::LeftShift, false);
    Capture.OnLeftMouseButtonPressed();
    Capture.OnLeftMouseButtonDoubleClick();
    Capture.OnLeftMouseButtonReleased(false, false, false);
    Modifiers = Capture.Consume(false, false);
    TestFalse(TEXT("Double-click edge starts a fresh unmodified gesture"), Modifiers.bControl);
    TestFalse(TEXT("Double-click edge cannot retain stale Shift state"), Modifiers.bShift);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativePlacementShiftAtMouseDownTest,
    "Ttd3d.OpenTTD.PlacementShiftAtMouseDown",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativePlacementShiftAtMouseDownTest::RunTest(const FString& Parameters)
{
    using EModifierKey = FTtdNativeMouseUpModifierCapture::EModifierKey;
    FTtdNativeMouseUpModifierCapture Capture;

    Capture.SetModifierKey(EModifierKey::LeftShift, true);
    Capture.OnLeftMouseButtonPressed();
    Capture.SetModifierKey(EModifierKey::LeftShift, false);
    Capture.OnLeftMouseButtonReleased(false, false, false);
    TestTrue(TEXT("Shift at mouse-down survives key-up and mouse-up before PlayerTick"), Capture.ConsumePressShift(false));
    TestFalse(TEXT("Press Shift is consumed only once"), Capture.ConsumePressShift(false));
    auto Modifiers = Capture.Consume(false, false);
    TestFalse(TEXT("Press Shift does not leak into the mouse-up snapshot"), Modifiers.bShift);

    Capture.SetModifierKey(EModifierKey::RightShift, true);
    Capture.OnLeftMouseButtonPressed();
    Capture.SetModifierKey(EModifierKey::RightShift, false);
    TestTrue(TEXT("Right Shift is captured at mouse-down"), Capture.ConsumePressShift(false));

    Capture.OnLeftMouseButtonPressed(true);
    TestTrue(TEXT("Slate Shift is captured at mouse-down"), Capture.ConsumePressShift(false));

    Capture.OnLeftMouseButtonPressed(true);
    Capture.OnLeftMouseButtonReleased(false, false, false);
    Capture.OnLeftMouseButtonPressed(false);
    Capture.OnLeftMouseButtonReleased(false, false, false);
    TestFalse(TEXT("A later press supersedes an unconsumed Shift snapshot"), Capture.ConsumePressShift(true));

    Capture.OnLeftMouseButtonPressed(false);
    Capture.OnLeftMouseButtonDoubleClick(true);
    Capture.OnLeftMouseButtonReleased(false, false, false);
    TestTrue(TEXT("Double-click captures its own Slate Shift state"), Capture.ConsumePressShift(false));
    Modifiers = Capture.Consume(false, false);
    TestFalse(TEXT("Double-click press Shift does not leak into release"), Modifiers.bShift);

    Capture.OnLeftMouseButtonDoubleClick(true);
    Capture.OnLeftMouseButtonPressed(false);
    TestTrue(TEXT("Fallback press for the same double-click retains Shift"), Capture.ConsumePressShift(false));
    Capture.OnLeftMouseButtonPressed(false);
    TestFalse(TEXT("Consumed double-click cannot modify a later press"), Capture.ConsumePressShift(true));

    Capture.OnLeftMouseButtonDoubleClick(true);
    Capture.OnLeftMouseButtonReleased(true, false, false);
    Capture.OnLeftMouseButtonPressed(false);
    TestFalse(TEXT("Release separates a double-click from a fresh plain press"), Capture.ConsumePressShift(true));

    Capture.SetModifierKey(EModifierKey::RightShift, true);
    Capture.OnLeftMouseButtonDoubleClick();
    Capture.SetModifierKey(EModifierKey::RightShift, false);
    TestTrue(TEXT("Double-click captures tracked Shift state"), Capture.ConsumePressShift(false));
    TestTrue(TEXT("Fallback is used when no press snapshot remains"), Capture.ConsumePressShift(true));
    TestFalse(TEXT("False fallback is used when no press snapshot remains"), Capture.ConsumePressShift(false));

    return true;
}

#endif
