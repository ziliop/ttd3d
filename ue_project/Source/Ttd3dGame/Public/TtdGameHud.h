#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "TtdGameHud.generated.h"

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

private:
    void DrawNativeMapSigns(const class ATtdGameWorldActor& WorldActor);
    void DrawNativeTownViewportLabels(class ATtdGameWorldActor* WorldActor, class ATtdPlayerController* PlayerController);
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

    void DrawPillSign(
        const FVector& WorldPos,
        const FString& Label,
        const FLinearColor& BgColor,
        const FLinearColor& BorderColor,
        const FLinearColor& TextColor,
        FBox2D* HitArea = nullptr);
};
