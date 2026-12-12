#pragma once

#include <cstdint>

/** Captures modifier state at a mouse-up edge before PlayerTick consumes it. */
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

    void OnLeftMouseButtonPressed()
    {
        // A new gesture invalidates an unconsumed release edge from an earlier
        // click, including rapid press/release sequences within one frame.
        bHasMouseUpSnapshot = false;
    }

    void OnLeftMouseButtonReleased(bool bHasSlateModifierSource, bool bSlateControlDown, bool bSlateShiftDown)
    {
        MouseUpSnapshot.bControl = bHasSlateModifierSource
            ? bSlateControlDown : (bLeftControlDown || bRightControlDown);
        MouseUpSnapshot.bShift = bHasSlateModifierSource
            ? bSlateShiftDown : (bLeftShiftDown || bRightShiftDown);
        bHasMouseUpSnapshot = true;
    }

    void OnLeftMouseButtonDoubleClick()
    {
        OnLeftMouseButtonPressed();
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
    bool bLeftControlDown = false;
    bool bRightControlDown = false;
    bool bLeftShiftDown = false;
    bool bRightShiftDown = false;
    bool bHasMouseUpSnapshot = false;
    FModifiers MouseUpSnapshot{};
};
