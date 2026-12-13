#pragma once

#include <cstdint>

/** Captures modifier state at mouse edges before PlayerTick consumes it. */
class FTtdNativeMouseUpModifierCapture
{
public:
    enum class EModifierKey : std::uint8_t
    {
        LeftControl,
        RightControl,
        LeftShift,
        RightShift,
    };

    struct FModifiers
    {
        bool bControl = false;
        bool bShift = false;
    };

    void SetModifierKey(EModifierKey Key, bool bDown)
    {
        switch (Key)
        {
            case EModifierKey::LeftControl: bLeftControlDown = bDown; break;
            case EModifierKey::RightControl: bRightControlDown = bDown; break;
            case EModifierKey::LeftShift: bLeftShiftDown = bDown; break;
            case EModifierKey::RightShift: bRightShiftDown = bDown; break;
        }
    }

    void OnLeftMouseButtonPressed(bool bSlateShiftDown = false)
    {
        // Slate can already reflect a later key-up when a complete chord
        // arrives in one tick. Retain Shift observed at button dispatch.
        // An unhandled double-click can be routed again as a normal press
        // before button-up. Both notifications describe the same edge.
        const bool bRepeatShift = bPendingShiftDoubleClick;
        bPendingShiftDoubleClick = false;
        bPressShift = bRepeatShift || bSlateShiftDown || bLeftShiftDown || bRightShiftDown;
        bHasPress = true;
        // A new gesture invalidates an unconsumed release edge from an earlier
        // click, including rapid press/release sequences within one frame.
        bHasMouseUpSnapshot = false;
    }

    void OnLeftMouseButtonReleased(bool bHasSlateModifierSource, bool bSlateControlDown, bool bSlateShiftDown)
    {
        bPendingShiftDoubleClick = false;
        MouseUpSnapshot.bControl = bHasSlateModifierSource
            ? bSlateControlDown : (bLeftControlDown || bRightControlDown);
        MouseUpSnapshot.bShift = bHasSlateModifierSource
            ? bSlateShiftDown : (bLeftShiftDown || bRightShiftDown);
        bHasMouseUpSnapshot = true;
    }

    void OnLeftMouseButtonDoubleClick(bool bSlateShiftDown = false)
    {
        bPendingShiftDoubleClick = false;
        OnLeftMouseButtonPressed(bSlateShiftDown);
        bPendingShiftDoubleClick = bPressShift;
    }

    [[nodiscard]] bool ConsumePressShift(bool bFallbackShiftDown)
    {
        const bool bResult = bHasPress ? bPressShift : bFallbackShiftDown;
        bPendingShiftDoubleClick = false;
        bHasPress = false;
        return bResult;
    }

    [[nodiscard]] FModifiers Consume(bool bFallbackControlDown, bool bFallbackShiftDown)
    {
        const FModifiers Result = bHasMouseUpSnapshot
            ? MouseUpSnapshot
            : FModifiers{bFallbackControlDown, bFallbackShiftDown};
        bHasMouseUpSnapshot = false;
        MouseUpSnapshot = {};
        return Result;
    }

private:
    bool bPendingShiftDoubleClick = false;
    bool bHasPress = false;
    bool bPressShift = false;
    bool bLeftControlDown = false;
    bool bRightControlDown = false;
    bool bLeftShiftDown = false;
    bool bRightShiftDown = false;
    bool bHasMouseUpSnapshot = false;
    FModifiers MouseUpSnapshot{};
};
