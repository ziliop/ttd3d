#include "TtdHudIcons.h"

#include "Engine/Texture2D.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "TextureResource.h"

namespace
{
    const TCHAR* GetHudIconFilename(ETtdHudIcon Icon)
    {
        switch (Icon)
        {
            case ETtdHudIcon::Pause: return TEXT("pause");
            case ETtdHudIcon::Play: return TEXT("play");
            case ETtdHudIcon::FastForward: return TEXT("fast_forward");
            case ETtdHudIcon::Rail: return TEXT("rail");
            case ETtdHudIcon::Road: return TEXT("road");
            case ETtdHudIcon::Tram: return TEXT("tram");
            case ETtdHudIcon::Ship: return TEXT("ship");
            case ETtdHudIcon::Air: return TEXT("air");
            case ETtdHudIcon::Terrain: return TEXT("terrain");
            case ETtdHudIcon::Demolish: return TEXT("demolish");
            case ETtdHudIcon::TrainFleet: return TEXT("fleet_train");
            case ETtdHudIcon::RoadFleet: return TEXT("fleet_road");
            case ETtdHudIcon::ShipFleet: return TEXT("fleet_ship");
            case ETtdHudIcon::AirFleet: return TEXT("fleet_air");
            case ETtdHudIcon::Groups: return TEXT("groups");
            case ETtdHudIcon::Finances: return TEXT("finances");
            case ETtdHudIcon::Headquarters: return TEXT("hq");
            case ETtdHudIcon::Map: return TEXT("map");
            case ETtdHudIcon::Directory: return TEXT("directory");
            case ETtdHudIcon::News: return TEXT("news");
            case ETtdHudIcon::Menu: return TEXT("menu");
            case ETtdHudIcon::AutoRail: return TEXT("autorail");
            case ETtdHudIcon::Depot: return TEXT("depot_rail");
            case ETtdHudIcon::Station: return TEXT("station_rail");
            case ETtdHudIcon::Signal: return TEXT("signal");
            case ETtdHudIcon::Bridge: return TEXT("bridge");
            case ETtdHudIcon::Tunnel: return TEXT("tunnel");
            case ETtdHudIcon::BusStopBay: return TEXT("bus_stop_bay");
            case ETtdHudIcon::BusStopDriveThrough: return TEXT("bus_stop_dt");
            case ETtdHudIcon::TruckStopBay: return TEXT("truck_stop_bay");
            case ETtdHudIcon::TruckStopDriveThrough: return TEXT("truck_stop_dt");
            case ETtdHudIcon::Dock: return TEXT("dock");
            case ETtdHudIcon::ShipDepot: return TEXT("depot_ship");
            case ETtdHudIcon::Canal:
            case ETtdHudIcon::Lock: return TEXT("canal");
            case ETtdHudIcon::Airport: return TEXT("airport");
            case ETtdHudIcon::RaiseLand: return TEXT("raise_land");
            case ETtdHudIcon::LowerLand: return TEXT("lower_land");
            case ETtdHudIcon::LevelLand: return TEXT("level_land");
            case ETtdHudIcon::PlantTrees: return TEXT("trees");
            case ETtdHudIcon::Rotate: return TEXT("rotate");
            case ETtdHudIcon::VehSteam: return TEXT("veh_steam");
            case ETtdHudIcon::VehDiesel: return TEXT("veh_diesel");
            case ETtdHudIcon::VehElectric: return TEXT("veh_electric");
            case ETtdHudIcon::VehCoach: return TEXT("veh_coach");
            case ETtdHudIcon::VehFreight: return TEXT("veh_freight");
            case ETtdHudIcon::VehTanker: return TEXT("veh_tanker");
            case ETtdHudIcon::VehBus: return TEXT("veh_bus");
            case ETtdHudIcon::VehTruck: return TEXT("veh_truck");
            case ETtdHudIcon::VehTram: return TEXT("veh_tram");
            case ETtdHudIcon::VehShip: return TEXT("veh_ship");
            case ETtdHudIcon::VehPropPlane: return TEXT("veh_prop_plane");
            case ETtdHudIcon::VehJet: return TEXT("veh_jet");
            default: return nullptr;
        }
    }

    const FSlateBrush* GetOrLoadHudIconBrush(ETtdHudIcon Icon)
    {
        const TCHAR* Name = GetHudIconFilename(Icon);
        if (!Name) return nullptr;

        struct FCachedIcon
        {
            bool bAttempted = false;
            UTexture2D* Texture = nullptr;
            FSlateBrush Brush;
        };
        static TMap<uint8, FCachedIcon> Cache;
        FCachedIcon& Entry = Cache.FindOrAdd(static_cast<uint8>(Icon));
        if (Entry.bAttempted)
        {
            return Entry.Texture ? &Entry.Brush : nullptr;
        }
        Entry.bAttempted = true;

        const FString RelPath = FString::Printf(TEXT("UI/Icons/%s.png"), Name);
        TArray<FString> Candidates;
        Candidates.Add(FPaths::Combine(FPaths::ProjectContentDir(), RelPath));
        Candidates.Add(FPaths::Combine(FPaths::LaunchDir(), TEXT("Ttd3dGame/Content"), RelPath));
        Candidates.Add(FPaths::Combine(FPaths::RootDir(), TEXT("Ttd3dGame/Content"), RelPath));

        TArray<uint8> FileBytes;
        for (const FString& Path : Candidates)
        {
            if (FPaths::FileExists(Path) && FFileHelper::LoadFileToArray(FileBytes, *Path))
            {
                break;
            }
        }
        if (FileBytes.IsEmpty()) return nullptr;

        IImageWrapperModule& ImageWrapperModule = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
        TSharedPtr<IImageWrapper> ImageWrapper = ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
        if (!ImageWrapper.IsValid() || !ImageWrapper->SetCompressed(FileBytes.GetData(), FileBytes.Num())) return nullptr;

        TArray<uint8> UncompressedBGRA;
        if (!ImageWrapper->GetRaw(ERGBFormat::BGRA, 8, UncompressedBGRA)) return nullptr;

        const int32 Width = ImageWrapper->GetWidth();
        const int32 Height = ImageWrapper->GetHeight();
        if (Width <= 0 || Height <= 0) return nullptr;

        UTexture2D* Texture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8);
        if (!Texture || !Texture->GetPlatformData() || Texture->GetPlatformData()->Mips.IsEmpty()) return nullptr;

        void* MipData = Texture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE);
        FMemory::Memcpy(MipData, UncompressedBGRA.GetData(), UncompressedBGRA.Num());
        Texture->GetPlatformData()->Mips[0].BulkData.Unlock();
        Texture->SRGB = true;
        Texture->Filter = TF_Bilinear;
        Texture->NeverStream = true;
        Texture->AddToRoot();
        Texture->UpdateResource();

        Entry.Texture = Texture;
        Entry.Brush.SetResourceObject(Texture);
        Entry.Brush.ImageSize = FVector2D(Width, Height);
        Entry.Brush.DrawAs = ESlateBrushDrawType::Image;
        Entry.Brush.Tiling = ESlateBrushTileType::NoTile;
        return &Entry.Brush;
    }
}

void STtdIconGlyph::Construct(const FArguments& InArgs)
{
    IconAttr = InArgs._Icon;
    IconSize = FMath::Max(12.0f, InArgs._Size);
    TintAttr = InArgs._Tint;
}

FVector2D STtdIconGlyph::ComputeDesiredSize(float /*LayoutScaleMultiplier*/) const
{
    return FVector2D(IconSize, IconSize);
}

int32 STtdIconGlyph::OnPaint(
    const FPaintArgs& /*Args*/,
    const FGeometry& AllottedGeometry,
    const FSlateRect& /*MyCullingRect*/,
    FSlateWindowElementList& OutDrawElements,
    int32 LayerId,
    const FWidgetStyle& /*InWidgetStyle*/,
    bool bParentEnabled) const
{
    const FVector2D Size = AllottedGeometry.GetLocalSize();
    const float W = Size.X;
    const float H = Size.Y;
    const float S = FMath::Min(W, H);
    const FVector2D Origin((W - S) * 0.5f, (H - S) * 0.5f);
    const float Alpha = bParentEnabled ? 1.0f : 0.40f;
    const FLinearColor BaseTint = TintAttr.Get(FLinearColor::White);

    const ETtdHudIcon Icon = IconAttr.Get(ETtdHudIcon::Rail);
    if (const FSlateBrush* TextureBrush = GetOrLoadHudIconBrush(Icon))
    {
        FLinearColor ImgTint = BaseTint;
        ImgTint.A *= Alpha;
        FSlateDrawElement::MakeBox(
            OutDrawElements,
            LayerId,
            AllottedGeometry.ToPaintGeometry(
                FVector2f(S, S),
                FSlateLayoutTransform(FVector2f(Origin.X, Origin.Y))),
            TextureBrush,
            ESlateDrawEffect::None,
            ImgTint);
        return LayerId + 1;
    }

    const FSlateBrush* Brush = FCoreStyle::Get().GetBrush("GenericWhiteBox");

    auto Col = [Alpha](float R, float G, float B, float A = 1.0f) -> FLinearColor
    {
        return FLinearColor(R, G, B, A * Alpha);
    };

    auto Box = [&](float X, float Y, float BW, float BH, const FLinearColor& C)
    {
        FSlateDrawElement::MakeBox(
            OutDrawElements,
            LayerId,
            AllottedGeometry.ToPaintGeometry(
                FVector2f(BW * S, BH * S),
                FSlateLayoutTransform(FVector2f(Origin.X + X * S, Origin.Y + Y * S))),
            Brush,
            ESlateDrawEffect::None,
            C);
    };

    auto Line = [&](float X1, float Y1, float X2, float Y2, const FLinearColor& C, float Thickness = 2.0f)
    {
        TArray<FVector2D> Pts;
        Pts.Add(Origin + FVector2D(X1 * S, Y1 * S));
        Pts.Add(Origin + FVector2D(X2 * S, Y2 * S));
        FSlateDrawElement::MakeLines(
            OutDrawElements,
            LayerId,
            AllottedGeometry.ToPaintGeometry(),
            Pts,
            ESlateDrawEffect::None,
            C,
            true,
            FMath::Max(1.0f, Thickness * (S / 22.0f)));
    };

    auto Poly = [&](const TArray<FVector2D>& NormPts, const FLinearColor& C, float Thickness = 2.0f)
    {
        TArray<FVector2D> Pts;
        Pts.Reserve(NormPts.Num());
        for (const FVector2D& P : NormPts)
        {
            Pts.Add(Origin + FVector2D(P.X * S, P.Y * S));
        }
        FSlateDrawElement::MakeLines(
            OutDrawElements,
            LayerId,
            AllottedGeometry.ToPaintGeometry(),
            Pts,
            ESlateDrawEffect::None,
            C,
            true,
            FMath::Max(1.0f, Thickness * (S / 22.0f)));
    };

    const FLinearColor Steel = Col(0.84f, 0.88f, 0.94f) * BaseTint;
    const FLinearColor Wood = Col(0.68f, 0.48f, 0.28f);
    const FLinearColor Gold = Col(0.96f, 0.78f, 0.22f);
    const FLinearColor Cyan = Col(0.28f, 0.80f, 0.96f);
    const FLinearColor Green = Col(0.32f, 0.82f, 0.42f);
    const FLinearColor Red = Col(0.92f, 0.30f, 0.28f);
    const FLinearColor Orange = Col(0.95f, 0.58f, 0.20f);
    const FLinearColor Asphalt = Col(0.58f, 0.62f, 0.68f);

    switch (IconAttr.Get(ETtdHudIcon::Rail))
    {
    case ETtdHudIcon::Pause:
        Box(0.24f, 0.18f, 0.18f, 0.64f, Gold);
        Box(0.58f, 0.18f, 0.18f, 0.64f, Gold);
        break;

    case ETtdHudIcon::Play:
        Poly({ {0.26f, 0.18f}, {0.80f, 0.50f}, {0.26f, 0.82f}, {0.26f, 0.18f} }, Green, 2.5f);
        Box(0.30f, 0.34f, 0.24f, 0.32f, Green);
        break;

    case ETtdHudIcon::FastForward:
        Poly({ {0.14f, 0.22f}, {0.50f, 0.50f}, {0.14f, 0.78f}, {0.14f, 0.22f} }, Cyan, 2.2f);
        Poly({ {0.50f, 0.22f}, {0.86f, 0.50f}, {0.50f, 0.78f}, {0.50f, 0.22f} }, Cyan, 2.2f);
        break;

    case ETtdHudIcon::Rail:
    case ETtdHudIcon::RailNS:
        for (int32 i = 0; i < 4; ++i)
        {
            const float Y = 0.20f + i * 0.20f;
            Box(0.18f, Y - 0.03f, 0.64f, 0.06f, Wood);
        }
        Box(0.28f, 0.10f, 0.09f, 0.80f, Steel);
        Box(0.63f, 0.10f, 0.09f, 0.80f, Steel);
        break;

    case ETtdHudIcon::RailEW:
        for (int32 i = 0; i < 4; ++i)
        {
            const float X = 0.20f + i * 0.20f;
            Box(X - 0.03f, 0.18f, 0.06f, 0.64f, Wood);
        }
        Box(0.10f, 0.28f, 0.80f, 0.09f, Steel);
        Box(0.10f, 0.63f, 0.80f, 0.09f, Steel);
        break;

    case ETtdHudIcon::RailNE:
        Line(0.18f, 0.72f, 0.72f, 0.18f, Steel, 2.4f);
        Line(0.28f, 0.82f, 0.82f, 0.28f, Steel, 2.4f);
        Line(0.32f, 0.52f, 0.48f, 0.68f, Wood, 2.0f);
        Line(0.52f, 0.32f, 0.68f, 0.48f, Wood, 2.0f);
        break;

    case ETtdHudIcon::RailNW:
        Line(0.28f, 0.18f, 0.82f, 0.72f, Steel, 2.4f);
        Line(0.18f, 0.28f, 0.72f, 0.82f, Steel, 2.4f);
        Line(0.32f, 0.48f, 0.48f, 0.32f, Wood, 2.0f);
        Line(0.52f, 0.68f, 0.68f, 0.52f, Wood, 2.0f);
        break;

    case ETtdHudIcon::RailLeft:
        Poly({ {0.22f, 0.82f}, {0.28f, 0.45f}, {0.52f, 0.24f}, {0.82f, 0.20f} }, Steel, 2.5f);
        Poly({ {0.42f, 0.82f}, {0.46f, 0.58f}, {0.62f, 0.42f}, {0.82f, 0.38f} }, Steel, 2.2f);
        break;

    case ETtdHudIcon::RailRight:
        Poly({ {0.78f, 0.82f}, {0.72f, 0.45f}, {0.48f, 0.24f}, {0.18f, 0.20f} }, Steel, 2.5f);
        Poly({ {0.58f, 0.82f}, {0.54f, 0.58f}, {0.38f, 0.42f}, {0.18f, 0.38f} }, Steel, 2.2f);
        break;

    case ETtdHudIcon::AutoRail:
        Line(0.14f, 0.76f, 0.76f, 0.14f, Cyan, 2.6f);
        Line(0.26f, 0.88f, 0.88f, 0.26f, Cyan, 2.6f);
        Line(0.18f, 0.26f, 0.34f, 0.26f, Gold, 2.0f);
        Line(0.26f, 0.18f, 0.26f, 0.34f, Gold, 2.0f);
        break;

    case ETtdHudIcon::Road:
        Box(0.22f, 0.10f, 0.56f, 0.80f, Asphalt);
        Box(0.47f, 0.16f, 0.06f, 0.16f, Gold);
        Box(0.47f, 0.42f, 0.06f, 0.16f, Gold);
        Box(0.47f, 0.68f, 0.06f, 0.16f, Gold);
        break;

    case ETtdHudIcon::Tram:
        Box(0.20f, 0.14f, 0.60f, 0.76f, Asphalt);
        Box(0.32f, 0.14f, 0.06f, 0.76f, Cyan);
        Box(0.62f, 0.14f, 0.06f, 0.76f, Cyan);
        Line(0.18f, 0.24f, 0.82f, 0.24f, Gold, 1.8f);
        Line(0.50f, 0.10f, 0.50f, 0.24f, Gold, 1.8f);
        break;

    case ETtdHudIcon::Ship:
    case ETtdHudIcon::ShipFleet:
        Box(0.14f, 0.58f, 0.72f, 0.18f, Steel);
        Box(0.32f, 0.34f, 0.36f, 0.24f, Red);
        Box(0.46f, 0.18f, 0.10f, 0.16f, Gold);
        Line(0.10f, 0.84f, 0.90f, 0.84f, Cyan, 2.2f);
        break;

    case ETtdHudIcon::Air:
    case ETtdHudIcon::AirFleet:
        Line(0.50f, 0.12f, 0.50f, 0.86f, Steel, 3.0f);
        Line(0.14f, 0.46f, 0.86f, 0.46f, Cyan, 3.0f);
        Line(0.32f, 0.76f, 0.68f, 0.76f, Steel, 2.2f);
        break;

    case ETtdHudIcon::Terrain:
        Poly({ {0.10f, 0.80f}, {0.38f, 0.32f}, {0.58f, 0.58f}, {0.74f, 0.42f}, {0.90f, 0.80f} }, Green, 2.4f);
        Line(0.10f, 0.80f, 0.90f, 0.80f, Wood, 2.0f);
        break;

    case ETtdHudIcon::Demolish:
        Box(0.28f, 0.44f, 0.44f, 0.40f, Red);
        Line(0.50f, 0.44f, 0.62f, 0.24f, Gold, 2.2f);
        Line(0.54f, 0.18f, 0.70f, 0.18f, Orange, 2.4f);
        Line(0.62f, 0.10f, 0.62f, 0.26f, Orange, 2.4f);
        break;

    case ETtdHudIcon::TrainFleet:
        Box(0.14f, 0.32f, 0.72f, 0.34f, Orange);
        Box(0.64f, 0.18f, 0.14f, 0.16f, Steel);
        Box(0.22f, 0.38f, 0.20f, 0.14f, Cyan);
        Box(0.22f, 0.70f, 0.14f, 0.14f, Steel);
        Box(0.62f, 0.70f, 0.14f, 0.14f, Steel);
        break;

    case ETtdHudIcon::RoadFleet:
        Box(0.14f, 0.34f, 0.72f, 0.34f, Gold);
        Box(0.22f, 0.40f, 0.18f, 0.14f, Cyan);
        Box(0.46f, 0.40f, 0.18f, 0.14f, Cyan);
        Box(0.22f, 0.70f, 0.14f, 0.14f, Asphalt);
        Box(0.64f, 0.70f, 0.14f, 0.14f, Asphalt);
        break;

    case ETtdHudIcon::Groups:
        Box(0.14f, 0.18f, 0.30f, 0.24f, Cyan);
        Box(0.56f, 0.18f, 0.30f, 0.24f, Gold);
        Box(0.14f, 0.56f, 0.30f, 0.24f, Green);
        Box(0.56f, 0.56f, 0.30f, 0.24f, Orange);
        break;

    case ETtdHudIcon::Finances:
        Box(0.16f, 0.56f, 0.16f, 0.28f, Green);
        Box(0.42f, 0.38f, 0.16f, 0.46f, Gold);
        Box(0.68f, 0.20f, 0.16f, 0.64f, Cyan);
        Line(0.12f, 0.86f, 0.88f, 0.86f, Steel, 1.8f);
        break;

    case ETtdHudIcon::Headquarters:
        Box(0.20f, 0.30f, 0.60f, 0.56f, Gold);
        Box(0.32f, 0.16f, 0.36f, 0.16f, Orange);
        Box(0.30f, 0.42f, 0.12f, 0.14f, Cyan);
        Box(0.58f, 0.42f, 0.12f, 0.14f, Cyan);
        Box(0.44f, 0.64f, 0.12f, 0.22f, Asphalt);
        break;

    case ETtdHudIcon::Map:
        Box(0.12f, 0.18f, 0.76f, 0.64f, Col(0.16f, 0.34f, 0.24f));
        Poly({ {0.12f, 0.18f}, {0.88f, 0.18f}, {0.88f, 0.82f}, {0.12f, 0.82f}, {0.12f, 0.18f} }, Steel, 1.8f);
        Line(0.20f, 0.68f, 0.50f, 0.40f, Gold, 2.0f);
        Line(0.50f, 0.40f, 0.80f, 0.56f, Cyan, 2.0f);
        break;

    case ETtdHudIcon::Directory:
        Box(0.16f, 0.20f, 0.68f, 0.12f, Steel);
        Box(0.16f, 0.44f, 0.68f, 0.12f, Cyan);
        Box(0.16f, 0.68f, 0.68f, 0.12f, Gold);
        break;

    case ETtdHudIcon::News:
        Box(0.16f, 0.16f, 0.68f, 0.68f, Steel);
        Box(0.24f, 0.24f, 0.52f, 0.14f, Red);
        Box(0.24f, 0.46f, 0.52f, 0.08f, Asphalt);
        Box(0.24f, 0.62f, 0.36f, 0.08f, Asphalt);
        break;

    case ETtdHudIcon::Transparency:
        Poly({ {0.16f, 0.20f}, {0.62f, 0.20f}, {0.62f, 0.66f}, {0.16f, 0.66f}, {0.16f, 0.20f} }, Cyan, 2.0f);
        Box(0.38f, 0.36f, 0.46f, 0.46f, Col(0.84f, 0.88f, 0.94f, 0.55f));
        break;

    case ETtdHudIcon::Menu:
        Box(0.16f, 0.22f, 0.68f, 0.12f, Steel);
        Box(0.16f, 0.46f, 0.68f, 0.12f, Steel);
        Box(0.16f, 0.70f, 0.68f, 0.12f, Steel);
        break;

    case ETtdHudIcon::Station:
        Box(0.14f, 0.22f, 0.72f, 0.22f, Orange);
        Box(0.20f, 0.44f, 0.10f, 0.30f, Steel);
        Box(0.70f, 0.44f, 0.10f, 0.30f, Steel);
        Box(0.12f, 0.74f, 0.76f, 0.12f, Asphalt);
        break;

    case ETtdHudIcon::Signal:
        Box(0.45f, 0.46f, 0.10f, 0.42f, Steel);
        Box(0.34f, 0.14f, 0.32f, 0.36f, Asphalt);
        Box(0.42f, 0.18f, 0.16f, 0.12f, Red);
        Box(0.42f, 0.34f, 0.16f, 0.12f, Green);
        break;

    case ETtdHudIcon::Waypoint:
        Box(0.18f, 0.34f, 0.64f, 0.36f, Cyan);
        Box(0.10f, 0.72f, 0.80f, 0.10f, Steel);
        break;

    case ETtdHudIcon::Depot:
        Poly({ {0.14f, 0.44f}, {0.50f, 0.16f}, {0.86f, 0.44f} }, Orange, 2.6f);
        Box(0.18f, 0.44f, 0.64f, 0.42f, Wood);
        Box(0.34f, 0.56f, 0.32f, 0.30f, Col(0.10f, 0.12f, 0.16f));
        break;

    case ETtdHudIcon::Tunnel:
        Poly({ {0.14f, 0.82f}, {0.14f, 0.42f}, {0.50f, 0.20f}, {0.86f, 0.42f}, {0.86f, 0.82f} }, Wood, 2.4f);
        Box(0.30f, 0.46f, 0.40f, 0.36f, Col(0.08f, 0.10f, 0.14f));
        break;

    case ETtdHudIcon::Bridge:
        Box(0.10f, 0.42f, 0.80f, 0.12f, Steel);
        Poly({ {0.14f, 0.42f}, {0.32f, 0.22f}, {0.68f, 0.22f}, {0.86f, 0.42f} }, Gold, 2.2f);
        Box(0.22f, 0.54f, 0.12f, 0.30f, Asphalt);
        Box(0.66f, 0.54f, 0.12f, 0.30f, Asphalt);
        break;

    case ETtdHudIcon::Convert:
        Line(0.16f, 0.34f, 0.82f, 0.34f, Cyan, 2.2f);
        Line(0.66f, 0.20f, 0.82f, 0.34f, Cyan, 2.2f);
        Line(0.84f, 0.66f, 0.18f, 0.66f, Gold, 2.2f);
        Line(0.34f, 0.80f, 0.18f, 0.66f, Gold, 2.2f);
        break;

    case ETtdHudIcon::BusStopBay:
        Box(0.16f, 0.22f, 0.68f, 0.44f, Cyan);
        Box(0.26f, 0.30f, 0.48f, 0.24f, Gold);
        Box(0.16f, 0.72f, 0.68f, 0.12f, Asphalt);
        break;

    case ETtdHudIcon::BusStopDriveThrough:
        Box(0.10f, 0.36f, 0.80f, 0.28f, Asphalt);
        Box(0.24f, 0.16f, 0.52f, 0.16f, Cyan);
        Box(0.24f, 0.68f, 0.52f, 0.16f, Cyan);
        Line(0.16f, 0.50f, 0.84f, 0.50f, Gold, 2.2f);
        break;

    case ETtdHudIcon::TruckStopBay:
        Box(0.16f, 0.22f, 0.68f, 0.44f, Orange);
        Box(0.26f, 0.30f, 0.48f, 0.24f, Wood);
        Box(0.16f, 0.72f, 0.68f, 0.12f, Asphalt);
        break;

    case ETtdHudIcon::TruckStopDriveThrough:
        Box(0.10f, 0.36f, 0.80f, 0.28f, Asphalt);
        Box(0.24f, 0.16f, 0.52f, 0.16f, Orange);
        Box(0.24f, 0.68f, 0.52f, 0.16f, Orange);
        Line(0.16f, 0.50f, 0.84f, 0.50f, Gold, 2.2f);
        break;

    case ETtdHudIcon::Dock:
        Box(0.12f, 0.26f, 0.38f, 0.48f, Wood);
        Box(0.50f, 0.46f, 0.38f, 0.20f, Steel);
        Line(0.12f, 0.82f, 0.88f, 0.82f, Cyan, 2.4f);
        break;

    case ETtdHudIcon::Canal:
        Box(0.12f, 0.24f, 0.76f, 0.52f, Cyan);
        Box(0.12f, 0.16f, 0.76f, 0.10f, Asphalt);
        Box(0.12f, 0.74f, 0.76f, 0.10f, Asphalt);
        break;

    case ETtdHudIcon::Lock:
        Box(0.14f, 0.26f, 0.72f, 0.48f, Cyan);
        Box(0.30f, 0.20f, 0.10f, 0.60f, Gold);
        Box(0.60f, 0.20f, 0.10f, 0.60f, Gold);
        break;

    case ETtdHudIcon::Airport:
        Box(0.12f, 0.56f, 0.76f, 0.24f, Asphalt);
        Line(0.20f, 0.68f, 0.80f, 0.68f, Gold, 2.0f);
        Box(0.24f, 0.20f, 0.22f, 0.32f, Steel);
        Box(0.20f, 0.14f, 0.30f, 0.10f, Cyan);
        break;

    case ETtdHudIcon::RaiseLand:
        Poly({ {0.50f, 0.16f}, {0.20f, 0.52f}, {0.80f, 0.52f}, {0.50f, 0.16f} }, Green, 2.4f);
        Box(0.42f, 0.52f, 0.16f, 0.32f, Green);
        break;

    case ETtdHudIcon::LowerLand:
        Poly({ {0.50f, 0.84f}, {0.20f, 0.48f}, {0.80f, 0.48f}, {0.50f, 0.84f} }, Orange, 2.4f);
        Box(0.42f, 0.16f, 0.16f, 0.32f, Orange);
        break;

    case ETtdHudIcon::LevelLand:
        Line(0.14f, 0.50f, 0.86f, 0.50f, Gold, 2.6f);
        Line(0.50f, 0.18f, 0.50f, 0.40f, Cyan, 2.0f);
        Line(0.50f, 0.60f, 0.50f, 0.82f, Cyan, 2.0f);
        break;

    case ETtdHudIcon::PlantTrees:
        Box(0.44f, 0.58f, 0.12f, 0.28f, Wood);
        Box(0.24f, 0.20f, 0.52f, 0.40f, Green);
        break;

    case ETtdHudIcon::BuyLand:
        Poly({ {0.18f, 0.18f}, {0.82f, 0.18f}, {0.82f, 0.82f}, {0.18f, 0.82f}, {0.18f, 0.18f} }, Gold, 2.2f);
        Box(0.44f, 0.34f, 0.12f, 0.32f, Green);
        break;

    case ETtdHudIcon::Sign:
        Box(0.16f, 0.20f, 0.68f, 0.32f, Gold);
        Box(0.45f, 0.52f, 0.10f, 0.34f, Wood);
        break;

    case ETtdHudIcon::BuyVehicle:
        Box(0.44f, 0.18f, 0.12f, 0.64f, Green);
        Box(0.18f, 0.44f, 0.64f, 0.12f, Green);
        break;

    case ETtdHudIcon::Rotate:
        Poly({ {0.74f, 0.32f}, {0.50f, 0.16f}, {0.22f, 0.34f}, {0.22f, 0.68f}, {0.50f, 0.84f}, {0.78f, 0.66f} }, Gold, 2.4f);
        Line(0.74f, 0.16f, 0.74f, 0.36f, Gold, 2.4f);
        Line(0.56f, 0.34f, 0.76f, 0.34f, Gold, 2.4f);
        break;

    case ETtdHudIcon::Remove:
        Box(0.16f, 0.42f, 0.68f, 0.16f, Red);
        break;

    case ETtdHudIcon::Cancel:
        Line(0.20f, 0.20f, 0.80f, 0.80f, Red, 2.6f);
        Line(0.80f, 0.20f, 0.20f, 0.80f, Red, 2.6f);
        break;

    case ETtdHudIcon::Start:
        Poly({ {0.26f, 0.18f}, {0.80f, 0.50f}, {0.26f, 0.82f}, {0.26f, 0.18f} }, Green, 2.6f);
        break;

    case ETtdHudIcon::Stop:
        Box(0.24f, 0.24f, 0.52f, 0.52f, Red);
        break;

    case ETtdHudIcon::AddOrder:
        Box(0.16f, 0.22f, 0.44f, 0.10f, Cyan);
        Box(0.16f, 0.46f, 0.44f, 0.10f, Cyan);
        Box(0.70f, 0.42f, 0.10f, 0.40f, Green);
        Box(0.56f, 0.58f, 0.38f, 0.10f, Green);
        break;

    case ETtdHudIcon::Clone:
        Poly({ {0.16f, 0.18f}, {0.60f, 0.18f}, {0.60f, 0.62f}, {0.16f, 0.62f}, {0.16f, 0.18f} }, Steel, 2.0f);
        Poly({ {0.38f, 0.38f}, {0.82f, 0.38f}, {0.82f, 0.82f}, {0.38f, 0.82f}, {0.38f, 0.38f} }, Cyan, 2.0f);
        break;

    case ETtdHudIcon::SendToDepot:
        Poly({ {0.14f, 0.40f}, {0.50f, 0.16f}, {0.86f, 0.40f} }, Orange, 2.2f);
        Line(0.50f, 0.42f, 0.50f, 0.84f, Cyan, 2.4f);
        Line(0.34f, 0.68f, 0.50f, 0.84f, Cyan, 2.4f);
        Line(0.66f, 0.68f, 0.50f, 0.84f, Cyan, 2.4f);
        break;

    case ETtdHudIcon::Sell:
        Box(0.24f, 0.30f, 0.52f, 0.54f, Red);
        Box(0.18f, 0.20f, 0.64f, 0.10f, Steel);
        break;

    case ETtdHudIcon::Locate:
        Poly({ {0.26f, 0.26f}, {0.74f, 0.26f}, {0.74f, 0.74f}, {0.26f, 0.74f}, {0.26f, 0.26f} }, Cyan, 2.0f);
        Line(0.50f, 0.10f, 0.50f, 0.32f, Gold, 2.0f);
        Line(0.50f, 0.68f, 0.50f, 0.90f, Gold, 2.0f);
        Line(0.10f, 0.50f, 0.32f, 0.50f, Gold, 2.0f);
        Line(0.68f, 0.50f, 0.90f, 0.50f, Gold, 2.0f);
        break;

    case ETtdHudIcon::Rename:
        Line(0.20f, 0.80f, 0.74f, 0.26f, Gold, 2.6f);
        Line(0.64f, 0.16f, 0.84f, 0.36f, Orange, 2.4f);
        Line(0.16f, 0.84f, 0.30f, 0.78f, Steel, 2.0f);
        break;
    }

    return LayerId;
}
