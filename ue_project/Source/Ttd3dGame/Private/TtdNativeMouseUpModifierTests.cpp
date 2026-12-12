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

#endif
