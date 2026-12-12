#pragma once

#include "CoreMinimal.h"

enum class ETtdTransparencyCategory : uint8
{
    Signs = 0,
    Trees = 1,
    Houses = 2,
    Industries = 3,
    Buildings = 4,
    Bridges = 5,
    Structures = 6,
    Catenary = 7,
};

inline constexpr ETtdTransparencyCategory TtdTransparencyCategories[] = {
    ETtdTransparencyCategory::Signs,
    ETtdTransparencyCategory::Trees,
    ETtdTransparencyCategory::Houses,
    ETtdTransparencyCategory::Industries,
    ETtdTransparencyCategory::Buildings,
    ETtdTransparencyCategory::Bridges,
    ETtdTransparencyCategory::Structures,
    ETtdTransparencyCategory::Catenary,
};

enum class ETtdTransparencyAction : uint8
{
    ToggleTransparency,
    ToggleInvisibilityPreference,
    ToggleInvisibility,
    ToggleLock,
};

enum class ETtdSceneVisibility : uint8
{
    Solid,
    Translucent,
    Hidden,
};

enum class ETtdCatenaryLayer : uint8
{
    General,
    ElevatedRoad,
    LowBridgeRail,
    LowBridgeRoad,
};

constexpr bool IsTtdCatenaryLayerVisible(ETtdCatenaryLayer Layer, ETtdSceneVisibility Wires, ETtdSceneVisibility Bridges)
{
    if (Wires == ETtdSceneVisibility::Hidden) return false;
    switch (Layer)
    {
        case ETtdCatenaryLayer::General: return true;
        case ETtdCatenaryLayer::ElevatedRoad: return Bridges != ETtdSceneVisibility::Hidden;
        case ETtdCatenaryLayer::LowBridgeRail: return Bridges != ETtdSceneVisibility::Solid;
        case ETtdCatenaryLayer::LowBridgeRoad: return Wires == ETtdSceneVisibility::Translucent;
    }
    return false;
}

struct FTtdNativeTransparency
{
    uint32 Transparent = 0;
    uint32 Invisible = 0;
    uint32 Locked = 0;

    static constexpr uint32 Bit(ETtdTransparencyCategory Category)
    {
        return 1u << static_cast<uint8>(Category);
    }

    static constexpr uint32 SupportedBits()
    {
        uint32 Bits = 0;
        for (const ETtdTransparencyCategory Category : TtdTransparencyCategories) Bits |= Bit(Category);
        return Bits;
    }

    constexpr ETtdSceneVisibility GetVisibility(ETtdTransparencyCategory Category) const
    {
        const uint32 Mask = Bit(Category);
        if ((Transparent & Mask) == 0) return ETtdSceneVisibility::Solid;
        return (Invisible & Mask) != 0 ? ETtdSceneVisibility::Hidden : ETtdSceneVisibility::Translucent;
    }

    constexpr bool IsInvisibilityPreferred(ETtdTransparencyCategory Category) const
    {
        return (Invisible & Bit(Category)) != 0;
    }

    constexpr bool IsLocked(ETtdTransparencyCategory Category) const
    {
        return (Locked & Bit(Category)) != 0;
    }

    constexpr void Apply(ETtdTransparencyCategory Category, ETtdTransparencyAction Action)
    {
        const uint32 Mask = Bit(Category);
        if ((SupportedBits() & Mask) == 0) return;
        switch (Action)
        {
            case ETtdTransparencyAction::ToggleTransparency:
                Transparent ^= Mask;
                break;
            case ETtdTransparencyAction::ToggleInvisibilityPreference:
                Invisible ^= Mask;
                break;
            case ETtdTransparencyAction::ToggleInvisibility:
                if (GetVisibility(Category) == ETtdSceneVisibility::Hidden)
                {
                    Invisible &= ~Mask;
                    Transparent &= ~Mask;
                }
                else
                {
                    Invisible |= Mask;
                    Transparent |= Mask;
                }
                break;
            case ETtdTransparencyAction::ToggleLock:
                Locked ^= Mask;
                break;
        }
    }

    constexpr void ToggleUnlocked()
    {
        const uint32 Unlocked = SupportedBits() & ~Locked;
        if ((Transparent & Unlocked) != 0) Transparent &= ~Unlocked;
        else Transparent |= Unlocked;
    }
};
