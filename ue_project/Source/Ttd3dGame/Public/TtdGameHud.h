#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "TtdGameHud.generated.h"

struct FTtdOpenTTDRegionSnapshot;

UCLASS()
class TTD3DGAME_API ATtdGameHud : public AHUD
{
    GENERATED_BODY()

public:
    virtual void DrawHUD() override;
    uint32 FindNativeMapSignAt(FVector2D ScreenPoint) const;
    bool TryHitNativeTownViewportLabel(const FVector2D& ScreenPosition,
        const class ATtdGameWorldActor* ExpectedWorld, uint32 ExpectedMapGeneration,
        uint32 ExpectedServerEpoch, uint32& OutTownId) const;
    bool TryHitNativeStationWaypointLabel(const FVector2D& ScreenPosition,
        const class ATtdGameWorldActor* ExpectedWorld, uint32 ExpectedMapGeneration,
        uint32 ExpectedServerEpoch, uint8& OutKind, uint32& OutEntityId) const;

private:
    void DrawNativeMapSigns(const class ATtdGameWorldActor& WorldActor);
    void DrawNativeTownViewportLabels(class ATtdGameWorldActor* WorldActor, class ATtdPlayerController* PlayerController);
    void RebuildNativeTownViewportLabelCache(class ATtdGameWorldActor* WorldActor,
        const FTtdOpenTTDRegionSnapshot& Snapshot, uint32 ServerEpoch, uint32 RegionSnapshotSerial);
    TArray<TPair<uint32, FBox2D>> NativeMapSignHitAreas;

    struct FNativeTownLabelHitTarget
    {
        uint32 TownId = UINT32_MAX;
        FBox2D ScreenBounds;
    };
    TArray<FNativeTownLabelHitTarget> NativeTownLabelHitTargets;
    TWeakObjectPtr<class ATtdGameWorldActor> NativeTownLabelWorld;
    uint32 NativeTownLabelMapGeneration = 0;
    uint32 NativeTownLabelServerEpoch = 0;

    struct FNativeTownLabelCacheEntry
    {
        uint32 TownId = UINT32_MAX;
        FVector WorldPosition = FVector::ZeroVector;
        FString Label;
    };
    TArray<FNativeTownLabelCacheEntry> NativeTownLabelCache;
    struct FNativeStationWaypointLabelCacheEntry
    {
        uint32 EntityId = UINT32_MAX;
        uint8 Kind = 0;
        FVector WorldPosition = FVector::ZeroVector;
        FString Label;
        FLinearColor FrameColor = FLinearColor::Black;
        FLinearColor TextColor = FLinearColor::White;
        bool bClickable = true;
    };
    struct FNativeStationWaypointLabelHitTarget
    {
        uint32 EntityId = UINT32_MAX;
        uint8 Kind = 0;
        FBox2D ScreenBounds;
    };
    TArray<FNativeStationWaypointLabelCacheEntry> NativeStationWaypointLabelCache;
    TArray<FNativeStationWaypointLabelHitTarget> NativeStationWaypointLabelHitTargets;
    TWeakObjectPtr<class ATtdGameWorldActor> NativeStationWaypointLabelWorld;
    uint32 NativeStationWaypointLabelMapGeneration = 0;
    uint32 NativeStationWaypointLabelServerEpoch = 0;
    TWeakObjectPtr<class ATtdGameWorldActor> NativeTownLabelCacheWorld;
    uint32 NativeTownLabelCacheMapGeneration = 0;
    uint32 NativeTownLabelCacheServerEpoch = 0;
    uint32 NativeTownLabelCacheRegionSerial = 0;
    uint32 NativeTownLabelCacheMapWidth = 0;
    uint32 NativeTownLabelCacheMapHeight = 0;

    void DrawPillSign(
        const FVector& WorldPos,
        const FString& Label,
        const FLinearColor& BgColor,
        const FLinearColor& BorderColor,
        const FLinearColor& TextColor,
        FBox2D* HitArea = nullptr);
};
