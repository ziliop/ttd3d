#include "TtdGameHud.h"

#include "GameFramework/SpringArmComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "TtdCameraPawn.h"
#include "TtdGameWorldActor.h"
#include "TtdNativeHudVisibility.h"
#include "TtdNativeTownViewportLabels.h"
#include "TtdNativeStationWaypointLabels.h"
#include "TtdPlayerController.h"

void ATtdGameHud::DrawPillSign(
    const FVector& WorldPos,
    const FString& Label,
    const FLinearColor& BgColor,
    const FLinearColor& BorderColor,
    const FLinearColor& TextColor,
    FBox2D* HitArea)
{
    if (!Canvas || !GEngine)
    {
        return;
    }
    const FVector Screen = Project(WorldPos);
    if (Screen.Z <= 0.0f)
    {
        return;
    }
    if (Screen.X < -200.0f || Screen.X > Canvas->SizeX + 200.0f ||
        Screen.Y < -60.0f || Screen.Y > Canvas->SizeY + 60.0f)
    {
        return;
    }

    UFont* Font = GEngine->GetSmallFont();
    float TextW = 0.0f;
    float TextH = 0.0f;
    GetTextSize(Label, TextW, TextH, Font, 1.0f);

    const float PadX = 6.0f;
    const float PadY = 3.0f;
    const float BoxW = TextW + PadX * 2.0f;
    const float BoxH = TextH + PadY * 2.0f;
    const float X = Screen.X - BoxW * 0.5f;
    const float Y = Screen.Y - BoxH * 0.5f;

    DrawRect(BorderColor, X - 1.0f, Y - 1.0f, BoxW + 2.0f, BoxH + 2.0f);
    DrawRect(BgColor, X, Y, BoxW, BoxH);
    DrawText(Label, TextColor, X + PadX, Y + PadY, Font, 1.0f, false);
    if (HitArea) *HitArea = FBox2D(FVector2D(X, Y), FVector2D(X + BoxW, Y + BoxH));
}

void ATtdGameHud::DrawNativeMapSigns(const ATtdGameWorldActor& WorldActor)
{
    if (WorldActor.IsNativeMainMenu()) return;
    const ETtdSceneVisibility Mode = WorldActor.GetNativeTransparency().GetVisibility(ETtdTransparencyCategory::Signs);
    if (Mode == ETtdSceneVisibility::Hidden) return;
    const auto& Snapshot = WorldActor.GetNativeOpenTTDSnapshot();
    if ((Snapshot.NativeSignPresentation.display_options & Ttd3dBridge::LABEL_DISPLAY_SIGN) == 0) return;
    const bool bShowCompetitors = (Snapshot.NativeSignPresentation.display_options & Ttd3dBridge::LABEL_DISPLAY_COMPETITOR) != 0;

    static const FColor Colours[] = {
        FColor(64, 85, 162), FColor(160, 198, 133), FColor(197, 107, 141), FColor(218, 182, 67),
        FColor(187, 57, 52), FColor(103, 170, 215), FColor(83, 159, 82), FColor(45, 103, 67),
        FColor(57, 114, 200), FColor(224, 196, 136), FColor(165, 133, 181), FColor(123, 72, 155),
        FColor(221, 128, 59), FColor(133, 88, 57), FColor(143, 150, 157), FColor::White,
    };
    constexpr float NativeHeightUnitsPerLevel = 8.0f;
    const auto& Scale = WorldActor.GetWorldScaleConfig();
    const float Horizontal = Scale.tile_size_cm / Ttd3dBridge::WORLD_UNITS_PER_TILE;
    const float Vertical = Scale.height_step_cm / NativeHeightUnitsPerLevel;
    const float Alpha = Mode == ETtdSceneVisibility::Translucent ? 0.34f : 0.92f;

    for (const auto& Sign : WorldActor.GetNativeMapSigns())
    {
        const bool bDeity = (Sign.flags & Ttd3dBridge::MAP_SIGN_DEITY) != 0;
        if (!TtdNativeStationWaypointLabels::ShouldShowMapSign(Sign.owner, Snapshot.LocalCompany, bShowCompetitors, bDeity)) continue;
        const FVector Position(Sign.x * Horizontal, Sign.y * Horizontal, Sign.z * Vertical + 540.0f);
        const FLinearColor Tint = FLinearColor::FromSRGBColor(Colours[FMath::Min<int32>(Sign.colour, UE_ARRAY_COUNT(Colours) - 1)]);
        const FLinearColor Fill = bDeity ? FLinearColor::Transparent
            : FLinearColor(Tint.R * 0.44f, Tint.G * 0.44f, Tint.B * 0.44f, Alpha);
        const FLinearColor Border = bDeity ? FLinearColor::Transparent : FLinearColor(Tint.R, Tint.G, Tint.B, Alpha);
        FBox2D HitArea(ForceInit);
        DrawPillSign(Position, UTF8_TO_TCHAR(Sign.name), Fill, Border, bDeity ? Tint : FLinearColor::White, &HitArea);
        if (HitArea.bIsValid) NativeMapSignHitAreas.Emplace(Sign.id, HitArea);
    }
}

uint32 ATtdGameHud::FindNativeMapSignAt(FVector2D ScreenPoint) const
{
    for (int32 Index = NativeMapSignHitAreas.Num() - 1; Index >= 0; --Index)
    {
        if (NativeMapSignHitAreas[Index].Value.IsInside(ScreenPoint)) return NativeMapSignHitAreas[Index].Key;
    }
    return Ttd3dBridge::MAP_SIGN_NONE;
}

bool ATtdGameHud::TryHitNativeTownViewportLabel(const FVector2D& ScreenPosition,
    const ATtdGameWorldActor* ExpectedWorld, uint32 ExpectedMapGeneration,
    uint32 ExpectedServerEpoch, uint32& OutTownId) const
{
    if (ExpectedWorld == nullptr || NativeTownLabelWorld.Get() != ExpectedWorld ||
        ExpectedMapGeneration == 0 || NativeTownLabelMapGeneration != ExpectedMapGeneration ||
        ExpectedServerEpoch == 0 || NativeTownLabelServerEpoch != ExpectedServerEpoch)
    {
        return false;
    }

    for (const FNativeTownLabelHitTarget& Target : NativeTownLabelHitTargets)
    {
        if (TtdNativeTownViewportLabels::ContainsScreenPoint(Target.ScreenBounds, ScreenPosition))
        {
            OutTownId = Target.TownId;
            return true;
        }
    }
    return false;
}

bool ATtdGameHud::TryHitNativeStationWaypointLabel(const FVector2D& ScreenPosition,
    const ATtdGameWorldActor* ExpectedWorld, uint32 ExpectedMapGeneration,
    uint32 ExpectedServerEpoch, uint8& OutKind, uint32& OutEntityId) const
{
    if (ExpectedWorld == nullptr || NativeStationWaypointLabelWorld.Get() != ExpectedWorld ||
        ExpectedMapGeneration == 0 || NativeStationWaypointLabelMapGeneration != ExpectedMapGeneration ||
        ExpectedServerEpoch == 0 || NativeStationWaypointLabelServerEpoch != ExpectedServerEpoch) return false;
    for (const FNativeStationWaypointLabelHitTarget& Target : NativeStationWaypointLabelHitTargets)
    {
        if (TtdNativeTownViewportLabels::ContainsScreenPoint(Target.ScreenBounds, ScreenPosition))
        {
            OutKind = Target.Kind;
            OutEntityId = Target.EntityId;
            return true;
        }
    }
    return false;
}

void ATtdGameHud::DrawNativeTownViewportLabels(ATtdGameWorldActor* WorldActor,
    ATtdPlayerController* PlayerController)
{
    NativeTownLabelHitTargets.Reset();
    NativeStationWaypointLabelHitTargets.Reset();
    NativeTownLabelWorld = nullptr;
    NativeTownLabelMapGeneration = 0;
    NativeTownLabelServerEpoch = 0;
    if (!Canvas || !GEngine || !WorldActor || !PlayerController || WorldActor->IsNativeMainMenu()) return;

    const FTtdOpenTTDRegionSnapshot& Snapshot = WorldActor->GetNativeOpenTTDSnapshot();
    const ATtdCameraPawn* CameraPawn = Cast<ATtdCameraPawn>(PlayerController->GetPawn());
    if (!CameraPawn || !CameraPawn->SpringArm || Snapshot.MapGeneration == 0 ||
        Snapshot.MapWidth == 0 || Snapshot.MapHeight == 0) return;

    const uint32 ServerEpoch = WorldActor->GetNativeOpenTTDServerEpoch();
    const uint32 RegionSnapshotSerial = WorldActor->GetNativeRegionSnapshotSerial();
    if (NativeTownLabelCacheWorld.Get() != WorldActor ||
        NativeTownLabelCacheMapGeneration != Snapshot.MapGeneration ||
        NativeTownLabelCacheServerEpoch != ServerEpoch ||
        NativeTownLabelCacheRegionSerial != RegionSnapshotSerial ||
        NativeTownLabelCacheMapWidth != Snapshot.MapWidth || NativeTownLabelCacheMapHeight != Snapshot.MapHeight)
    {
        RebuildNativeTownViewportLabelCache(WorldActor, Snapshot, ServerEpoch, RegionSnapshotSerial);
    }

    struct FCandidate
    {
        uint32 TownId;
        FVector WorldPosition;
        FString Label;
        FVector2D ScreenPosition;
        double DistanceSquared;
    };

    TArray<FCandidate> Candidates;
    Candidates.Reserve(FMath::Min(NativeTownLabelCache.Num(), 128));
    const float MaxCandidateDistance = CameraPawn->SpringArm->TargetArmLength * 3.0f +
        WorldActor->GetWorldScaleConfig().tile_size_cm;
    const float MaxCandidateDistanceSquared = FMath::Square(MaxCandidateDistance);
    const FVector CameraTarget = CameraPawn->GetActorLocation();
    const bool bShowNativeTownNames = (Snapshot.NativeSignPresentation.display_options & Ttd3dBridge::LABEL_DISPLAY_TOWN) != 0;
    for (const FNativeTownLabelCacheEntry& Town : NativeTownLabelCache)
    {
        if (!bShowNativeTownNames) break;
        if (FVector::DistSquared2D(Town.WorldPosition, CameraTarget) > MaxCandidateDistanceSquared) continue;
        const FVector Projected = Project(Town.WorldPosition);
        if (Projected.Z <= 0.0f || Projected.X < -200.0f || Projected.X > Canvas->SizeX + 200.0f ||
            Projected.Y < -60.0f || Projected.Y > Canvas->SizeY + 60.0f) continue;

        const FVector2D ScreenPosition(Projected.X, Projected.Y);
        const FVector2D ViewCenter(Canvas->SizeX * 0.5f, Canvas->SizeY * 0.5f);
        Candidates.Add({Town.TownId, Town.WorldPosition, Town.Label, ScreenPosition,
            FVector2D::DistSquared(ScreenPosition, ViewCenter)});
    }

    Candidates.Sort([](const FCandidate& A, const FCandidate& B)
    {
        return A.DistanceSquared == B.DistanceSquared ? A.TownId < B.TownId : A.DistanceSquared < B.DistanceSquared;
    });

    UFont* Font = GEngine->GetSmallFont();
    if (!Font) return;
    TArray<FBox2D> AcceptedBounds;
    AcceptedBounds.Reserve(TtdNativeTownViewportLabels::MaxVisibleLabels);
    for (const FCandidate& Candidate : Candidates)
    {
        if (NativeTownLabelHitTargets.Num() >= TtdNativeTownViewportLabels::MaxVisibleLabels) break;
        float TextW = 0.0f;
        float TextH = 0.0f;
        GetTextSize(Candidate.Label, TextW, TextH, Font, 1.0f);
        const float BoxW = TextW + 12.0f;
        const float BoxH = TextH + 6.0f;
        const FVector2D TopLeft(Candidate.ScreenPosition.X - BoxW * 0.5f - 3.0f,
            Candidate.ScreenPosition.Y - BoxH * 0.5f - 3.0f);
        const FBox2D ProjectedBounds(TopLeft, TopLeft + FVector2D(BoxW + 6.0f, BoxH + 6.0f));
        if (AcceptedBounds.ContainsByPredicate([&ProjectedBounds](const FBox2D& Existing)
            { return TtdNativeTownViewportLabels::OverlapsWithPadding(Existing, ProjectedBounds,
                TtdNativeTownViewportLabels::LabelOverlapPaddingPx); })) continue;

        FBox2D DrawnBounds(ForceInit);
        DrawPillSign(Candidate.WorldPosition, Candidate.Label,
            FLinearColor(0.08f, 0.10f, 0.14f, 0.90f),
            FLinearColor(0.85f, 0.85f, 0.90f, 0.92f), FLinearColor::White, &DrawnBounds);
        if (!DrawnBounds.bIsValid) continue;
        AcceptedBounds.Add(DrawnBounds);
        NativeTownLabelHitTargets.Add({Candidate.TownId, DrawnBounds});
    }

    const ETtdSceneVisibility SignVisibility = WorldActor->GetNativeTransparency().GetVisibility(ETtdTransparencyCategory::Signs);
    if (SignVisibility == ETtdSceneVisibility::Hidden)
    {
        NativeTownLabelWorld = WorldActor;
        NativeTownLabelMapGeneration = Snapshot.MapGeneration;
        NativeTownLabelServerEpoch = ServerEpoch;
        NativeStationWaypointLabelWorld = WorldActor;
        NativeStationWaypointLabelMapGeneration = Snapshot.MapGeneration;
        NativeStationWaypointLabelServerEpoch = ServerEpoch;
        return;
    }

    struct FEntityCandidate
    {
        const FNativeStationWaypointLabelCacheEntry* Entry;
        FVector2D ScreenPosition;
        double DistanceSquared;
    };
    TArray<FEntityCandidate> EntityCandidates;
    const float MaxEntityDistance = CameraPawn->SpringArm->TargetArmLength * 3.0f +
        WorldActor->GetWorldScaleConfig().tile_size_cm;
    const float MaxEntityDistanceSquared = FMath::Square(MaxEntityDistance);
    for (const FNativeStationWaypointLabelCacheEntry& Entry : NativeStationWaypointLabelCache)
    {
        if (FVector::DistSquared2D(Entry.WorldPosition, CameraTarget) > MaxEntityDistanceSquared) continue;
        const FVector Projected = Project(Entry.WorldPosition);
        if (Projected.Z <= 0.0f || Projected.X < -200.0f || Projected.X > Canvas->SizeX + 200.0f ||
            Projected.Y < -60.0f || Projected.Y > Canvas->SizeY + 60.0f) continue;
        const FVector2D Screen(Projected.X, Projected.Y);
        EntityCandidates.Add({&Entry, Screen, FVector2D::DistSquared(Screen, FVector2D(Canvas->SizeX * 0.5f, Canvas->SizeY * 0.5f))});
    }
    EntityCandidates.Sort([](const FEntityCandidate& A, const FEntityCandidate& B)
        { return A.DistanceSquared == B.DistanceSquared ? A.Entry->EntityId < B.Entry->EntityId : A.DistanceSquared < B.DistanceSquared; });
    TArray<FBox2D> StationWaypointBounds;
    for (const FEntityCandidate& Candidate : EntityCandidates)
    {
        if (StationWaypointBounds.Num() >= TtdNativeTownViewportLabels::MaxVisibleLabels) break;
        float TextW = 0.0f, TextH = 0.0f;
        GetTextSize(Candidate.Entry->Label, TextW, TextH, Font, 1.0f);
        const FVector2D TopLeft(Candidate.ScreenPosition.X - (TextW + 12.0f) * 0.5f - 3.0f,
            Candidate.ScreenPosition.Y - (TextH + 6.0f) * 0.5f - 3.0f);
        const FBox2D ProjectedBounds(TopLeft, TopLeft + FVector2D(TextW + 18.0f, TextH + 12.0f));
        if (StationWaypointBounds.ContainsByPredicate([&ProjectedBounds](const FBox2D& Existing)
            { return TtdNativeTownViewportLabels::OverlapsWithPadding(Existing, ProjectedBounds,
                TtdNativeTownViewportLabels::LabelOverlapPaddingPx); })) continue;
        FBox2D DrawnBounds(ForceInit);
        if (SignVisibility == ETtdSceneVisibility::Translucent)
        {
            DrawPillSign(Candidate.Entry->WorldPosition, Candidate.Entry->Label,
                FLinearColor(0.06f, 0.08f, 0.12f, 0.58f), Candidate.Entry->FrameColor.CopyWithNewOpacity(0.65f),
                Candidate.Entry->TextColor, &DrawnBounds);
        }
        else
        {
            DrawPillSign(Candidate.Entry->WorldPosition, Candidate.Entry->Label,
                FLinearColor(0.06f, 0.08f, 0.12f, 0.86f), Candidate.Entry->FrameColor.CopyWithNewOpacity(0.95f),
                Candidate.Entry->TextColor, &DrawnBounds);
        }
        if (!DrawnBounds.bIsValid) continue;
        StationWaypointBounds.Add(DrawnBounds);
        AcceptedBounds.Add(DrawnBounds);
        if (Candidate.Entry->bClickable)
            NativeStationWaypointLabelHitTargets.Add({Candidate.Entry->EntityId, Candidate.Entry->Kind, DrawnBounds});
    }

    NativeTownLabelWorld = WorldActor;
    NativeTownLabelMapGeneration = Snapshot.MapGeneration;
    NativeTownLabelServerEpoch = ServerEpoch;
}

void ATtdGameHud::RebuildNativeTownViewportLabelCache(ATtdGameWorldActor* WorldActor,
    const FTtdOpenTTDRegionSnapshot& Snapshot, uint32 ServerEpoch, uint32 RegionSnapshotSerial)
{
    NativeTownLabelCache.Reset();
    NativeStationWaypointLabelCache.Reset();
    NativeStationWaypointLabelWorld = WorldActor;
    NativeStationWaypointLabelMapGeneration = Snapshot.MapGeneration;
    NativeStationWaypointLabelServerEpoch = ServerEpoch;
    NativeTownLabelCacheWorld = WorldActor;
    NativeTownLabelCacheMapGeneration = Snapshot.MapGeneration;
    NativeTownLabelCacheServerEpoch = ServerEpoch;
    NativeTownLabelCacheRegionSerial = RegionSnapshotSerial;
    NativeTownLabelCacheMapWidth = Snapshot.MapWidth;
    NativeTownLabelCacheMapHeight = Snapshot.MapHeight;
    if (!WorldActor || Snapshot.MapWidth == 0 || Snapshot.MapHeight == 0) return;

    const float TileSizeCm = WorldActor->GetWorldScaleConfig().tile_size_cm;
    const float HeightStepCm = WorldActor->GetWorldScaleConfig().height_step_cm;
    TMap<uint64, float> AnchorGroundHeights;
    AnchorGroundHeights.Reserve(Snapshot.Tiles.Num());
    for (const Ttd3dBridge::TileRecord& Tile : Snapshot.Tiles)
    {
        if (Tile.x >= Snapshot.MapWidth || Tile.y >= Snapshot.MapHeight) continue;
        const float GroundZ = (static_cast<float>(Tile.corner_north_height) + Tile.corner_east_height +
            Tile.corner_south_height + Tile.corner_west_height) * 0.25f * HeightStepCm;
        AnchorGroundHeights.Add(static_cast<uint64>(Tile.y) * Snapshot.MapWidth + Tile.x, GroundZ);
    }

    TSet<uint32> SeenTownIds;
    for (const Ttd3dBridge::NativeEntityRecord& Entity : Snapshot.Entities)
    {
        if (!TtdNativeTownViewportLabels::IsEligibleTownRecord(Entity, Snapshot.MapWidth, Snapshot.MapHeight) ||
            SeenTownIds.Contains(Entity.id)) continue;
        SeenTownIds.Add(Entity.id);
        const FString Name(UTF8_TO_TCHAR(Entity.name));
        if (Name.IsEmpty()) continue;

        const uint64 AnchorTileIndex = static_cast<uint64>(Entity.tile_y) * Snapshot.MapWidth + Entity.tile_x;
        const float* GroundZ = AnchorGroundHeights.Find(AnchorTileIndex);
        if (!GroundZ) continue;
        FNativeTownLabelCacheEntry CachedTown;
        CachedTown.TownId = Entity.id;
        CachedTown.WorldPosition = FVector((static_cast<float>(Entity.tile_x) + 0.5f) * TileSizeCm,
            (static_cast<float>(Entity.tile_y) + 0.5f) * TileSizeCm, *GroundZ + 720.0f);
        CachedTown.Label = FString::Printf(TEXT("%s (%u)"), *Name, Entity.metric_a);
        NativeTownLabelCache.Add(MoveTemp(CachedTown));
    }

    const uint8 DisplayOptions = Snapshot.NativeSignPresentation.display_options;
    const uint8 FacilityOptions = Snapshot.NativeSignPresentation.facility_display_options;
    TSet<uint64> SeenEntities;
    for (const Ttd3dBridge::NativeEntityRecord& Entity : Snapshot.Entities)
    {
        if (!TtdNativeStationWaypointLabels::IsEligibleMapEntity(Entity, Snapshot.MapWidth, Snapshot.MapHeight)) continue;
        const uint8 Kind = Entity.kind;
        const uint64 SeenKey = (static_cast<uint64>(Kind) << 32) | Entity.id;
        if (SeenEntities.Contains(SeenKey)) continue;
        const bool bStation = TtdNativeStationWaypointLabels::IsStation(Entity);
        if (!(bStation
            ? TtdNativeStationWaypointLabels::ShouldShowStation(Entity, DisplayOptions, FacilityOptions, Snapshot.LocalCompany)
            : TtdNativeStationWaypointLabels::ShouldShowWaypoint(Entity, DisplayOptions, Snapshot.LocalCompany))) continue;
        SeenEntities.Add(SeenKey);
        const FString Name(UTF8_TO_TCHAR(Entity.name));
        if (Name.IsEmpty()) continue;
        const uint64 AnchorTileIndex = static_cast<uint64>(Entity.tile_y) * Snapshot.MapWidth + Entity.tile_x;
        const float* GroundZ = AnchorGroundHeights.Find(AnchorTileIndex);
        if (!GroundZ) continue;
        const bool bNeutralPresentation = TtdNativeStationWaypointLabels::UsesNeutralLabelPalette(Entity);
        const Ttd3dBridge::NativeLabelColourRecord& Colours = !bNeutralPresentation && Entity.owner < Ttd3dBridge::MAX_LABEL_COMPANIES
            ? Snapshot.NativeSignPresentation.company_colours[Entity.owner]
            : Snapshot.NativeSignPresentation.neutral_colour;
        FNativeStationWaypointLabelCacheEntry Cached;
        Cached.EntityId = Entity.id;
        Cached.Kind = Kind;
        Cached.WorldPosition = FVector((static_cast<float>(Entity.tile_x) + 0.5f) * TileSizeCm,
            (static_cast<float>(Entity.tile_y) + 0.5f) * TileSizeCm, *GroundZ + 720.0f);
        Cached.Label = Name;
        Cached.FrameColor = FLinearColor(TtdNativeStationWaypointLabels::DecodeNativeRgba(Colours.frame_rgba));
        Cached.TextColor = FLinearColor(TtdNativeStationWaypointLabels::DecodeNativeRgba(Colours.text_rgba));
        Cached.bClickable = true;
        NativeStationWaypointLabelCache.Add(MoveTemp(Cached));
    }

    // Also emit clickable floating Industry name signs above scaled-up 3D industry complexes.
    const bool bHideIndustrySigns = (WA->GetNativeTransparencyInvisibilityMask() & (1u << 0)) != 0;
    if (!bHideIndustrySigns)
    {
        for (const Ttd3dBridge::NativeEntityRecord& Entity : Snapshot.Entities)
        {
            if (Entity.kind != static_cast<uint8>(Ttd3dBridge::EntityKind::Industry)) continue;
            if (Entity.tile_x >= Snapshot.MapWidth || Entity.tile_y >= Snapshot.MapHeight) continue;
            const uint64 SeenKey = (static_cast<uint64>(Entity.kind) << 32) | Entity.id;
            if (SeenEntities.Contains(SeenKey)) continue;
            SeenEntities.Add(SeenKey);
            const FString Name(UTF8_TO_TCHAR(Entity.name));
            if (Name.IsEmpty()) continue;
            const uint64 AnchorTileIndex = static_cast<uint64>(Entity.tile_y) * Snapshot.MapWidth + Entity.tile_x;
            const float* GroundZ = AnchorGroundHeights.Find(AnchorTileIndex);
            if (!GroundZ) continue;
            FNativeStationWaypointLabelCacheEntry Cached;
            Cached.EntityId = Entity.id;
            Cached.Kind = Entity.kind;
            Cached.WorldPosition = FVector((static_cast<float>(Entity.tile_x) + 0.5f) * TileSizeCm,
                (static_cast<float>(Entity.tile_y) + 0.5f) * TileSizeCm, *GroundZ + 1750.0f);
            Cached.Label = Name;
            Cached.FrameColor = FLinearColor(0.90f, 0.55f, 0.14f, 0.96f);
            Cached.TextColor = FLinearColor(1.0f, 0.96f, 0.84f, 1.0f);
            Cached.bClickable = true;
            NativeStationWaypointLabelCache.Add(MoveTemp(Cached));
        }
    }
}

void ATtdGameHud::DrawHUD()
{
    Super::DrawHUD();
    NativeMapSignHitAreas.Reset();

    ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetOwningPlayerController());
    ATtdGameWorldActor* WA = PC ? PC->GetWorldActor() : nullptr;
    if (WA && WA->bConnectToOpenTTD && !WA->IsNativeOpenTTDViewActive())
    {
        return;
    }
    if (WA && WA->IsNativeOpenTTDViewActive())
    {
        DrawNativeMapSigns(*WA);
        if (!TtdNativeHudVisibility::IsNativeTitle(WA->GetNativeOpenTTDSnapshot().NativeGameMode))
        {
            DrawNativeTownViewportLabels(WA, PC);
        }
        return;
    }
    if (WA && !WA->bConnectToOpenTTD)
    {
        UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
        if (Font)
        {
            DrawText(TEXT("LEGACY SIMULATION DEMO  |  NOT OPEN TTD GAMEPLAY"),
                FLinearColor(1.0f, 0.32f, 0.12f), 24.0f, 20.0f, Font, 1.3f, false);
        }
    }
    if (!WA || !WA->bShowFloatingSigns)
    {
        return;
    }

    const auto& Snap = WA->GetSnapshot();

    // 1. Town signs
    for (const auto& Town : Snap.towns)
    {
        const FVector Pos = WA->TileToWorldCenter(Town.tile) + FVector(0.0f, 0.0f, 750.0f);
        const FString Label = FString::Printf(TEXT("%s (%u)"), *WA->GetTownName(Town.id.value), Town.population);
        DrawPillSign(
            Pos,
            Label,
            FLinearColor(0.08f, 0.10f, 0.14f, 0.86f),
            FLinearColor(0.85f, 0.85f, 0.90f, 0.90f),
            FLinearColor::White);
    }

    // 2. Industry signs
    for (const auto& Ind : Snap.industries)
    {
        const FVector Pos = WA->TileToWorldCenter(Ind.tile) + FVector(0.0f, 0.0f, 720.0f);
        DrawPillSign(
            Pos,
            WA->GetIndustryName(Ind.output_cargo.value),
            FLinearColor(0.18f, 0.12f, 0.08f, 0.84f),
            FLinearColor(0.75f, 0.55f, 0.25f, 0.90f),
            FLinearColor(1.0f, 0.92f, 0.72f));
    }

    // 3. Station signs (classic OpenTTD red/blue station banner)
    for (const auto& St : Snap.stations)
    {
        const FVector Pos = WA->TileToWorldCenter(St.tile) + FVector(0.0f, 0.0f, 520.0f);
        const FString Label = FString::Printf(TEXT("[R] %s"), *WA->GetStationName(St.id.value));
        DrawPillSign(
            Pos,
            Label,
            FLinearColor(0.62f, 0.12f, 0.12f, 0.92f),
            FLinearColor(0.95f, 0.82f, 0.35f, 0.95f),
            FLinearColor::White);
    }

    // 4. Depot signs
    for (const auto& Dep : Snap.depots)
    {
        const FVector Pos = WA->TileToWorldCenter(Dep.tile) + FVector(0.0f, 0.0f, 560.0f);
        DrawPillSign(
            Pos,
            FString::Printf(TEXT("Train Depot #%u"), Dep.id + 1),
            FLinearColor(0.14f, 0.28f, 0.18f, 0.88f),
            FLinearColor(0.45f, 0.75f, 0.50f, 0.90f),
            FLinearColor::White);
    }

    // 4b. Road Depot & Company HQ signs
    for (const auto& RD : Snap.road_depots)
    {
        const FVector Pos = WA->TileToWorldCenter(RD.tile) + FVector(0.0f, 0.0f, 460.0f);
        DrawPillSign(
            Pos,
            FString::Printf(TEXT("Road Depot #%u"), RD.id + 1),
            FLinearColor(0.14f, 0.20f, 0.32f, 0.88f),
            FLinearColor(0.45f, 0.65f, 0.90f, 0.90f),
            FLinearColor::White);
    }
    for (const auto& Comp : Snap.companies)
    {
        if (!Comp.has_hq) continue;
        const FVector Pos = WA->TileToWorldCenter(Comp.hq_tile) + FVector(0.0f, 0.0f, 920.0f);
        DrawPillSign(
            Pos,
            TEXT("Company HQ"),
            FLinearColor(0.22f, 0.16f, 0.06f, 0.92f),
            FLinearColor(0.95f, 0.78f, 0.22f, 0.95f),
            FLinearColor::White);
    }

    // 5. Floating +$/-$ money popups
    for (const auto& Ev : Snap.recent_money_events)
    {
        const int64 Age = Snap.current_tick - Ev.tick;
        if (Age < 0 || Age > 110)
        {
            continue;
        }
        const float Lift = static_cast<float>(Age) * 10.0f;
        const FVector Pos = WA->TileToWorldCenter(Ev.tile) + FVector(0.0f, 0.0f, 620.0f + Lift);
        const bool bGain = (Ev.amount > 0);
        const FString Text = bGain
            ? FString::Printf(TEXT("+$%lld"), Ev.amount)
            : FString::Printf(TEXT("-$%lld"), -Ev.amount);
        DrawPillSign(
            Pos,
            Text,
            FLinearColor(0.04f, 0.04f, 0.06f, 0.78f),
            bGain ? FLinearColor(0.20f, 0.92f, 0.35f) : FLinearColor(0.95f, 0.25f, 0.25f),
            bGain ? FLinearColor(0.35f, 1.0f, 0.45f) : FLinearColor(1.0f, 0.45f, 0.45f));
    }
}
