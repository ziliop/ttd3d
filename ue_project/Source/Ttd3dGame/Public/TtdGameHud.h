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

private:
    void DrawNativeMapSigns(const class ATtdGameWorldActor& WorldActor);
    TArray<TPair<uint32, FBox2D>> NativeMapSignHitAreas;

    void DrawPillSign(
        const FVector& WorldPos,
        const FString& Label,
        const FLinearColor& BgColor,
        const FLinearColor& BorderColor,
        const FLinearColor& TextColor,
        FBox2D* HitArea = nullptr);
};
