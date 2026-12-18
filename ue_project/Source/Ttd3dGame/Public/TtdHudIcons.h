#pragma once

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"

enum class ETtdHudIcon : uint8
{
    Pause,
    Play,
    FastForward,

    // Construction categories
    Rail,
    Road,
    Tram,
    Ship,
    Air,
    Terrain,
    Demolish,

    // Fleets
    TrainFleet,
    RoadFleet,
    ShipFleet,
    AirFleet,
    Groups,

    // Management
    Finances,
    Headquarters,
    Map,
    Directory,
    News,
    Transparency,
    Menu,

    // Construction tools
    RailNS,
    RailEW,
    RailNE,
    RailNW,
    RailLeft,
    RailRight,
    AutoRail,
    Station,
    Signal,
    Waypoint,
    Depot,
    Tunnel,
    Bridge,
    Convert,
    BusStopBay,
    BusStopDriveThrough,
    TruckStopBay,
    TruckStopDriveThrough,
    Dock,
    ShipDepot,
    Canal,
    Lock,
    Airport,
    RaiseLand,
    LowerLand,
    LevelLand,
    PlantTrees,
    BuyLand,
    Sign,

    // Depot vehicle purchase thumbnails
    VehSteam,
    VehDiesel,
    VehElectric,
    VehCoach,
    VehFreight,
    VehTanker,
    VehBus,
    VehTruck,
    VehTram,
    VehShip,
    VehPropPlane,
    VehJet,

    // Actions
    BuyVehicle,
    Rotate,
    Remove,
    Cancel,
    Start,
    Stop,
    AddOrder,
    Clone,
    SendToDepot,
    Sell,
    Locate,
    Rename,
};

/**
 * Crisp vector OpenTTD-style icon glyph painted with Slate primitives (MakeBox / MakeLines).
 * Uses zero external textures or uncooked BasicShapes assets so Win64 Shipping always renders cleanly.
 */
class STtdIconGlyph : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(STtdIconGlyph)
        : _Icon(ETtdHudIcon::Rail)
        , _Size(22.0f)
        , _Tint(FLinearColor::White)
    {}
        SLATE_ATTRIBUTE(ETtdHudIcon, Icon)
        SLATE_ARGUMENT(float, Size)
        SLATE_ATTRIBUTE(FLinearColor, Tint)
    SLATE_END_ARGS()

    void Construct(const FArguments& InArgs);

    virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
    virtual int32 OnPaint(
        const FPaintArgs& Args,
        const FGeometry& AllottedGeometry,
        const FSlateRect& MyCullingRect,
        FSlateWindowElementList& OutDrawElements,
        int32 LayerId,
        const FWidgetStyle& InWidgetStyle,
        bool bParentEnabled) const override;

private:
    TAttribute<ETtdHudIcon> IconAttr;
    float IconSize = 22.0f;
    TAttribute<FLinearColor> TintAttr;
};
