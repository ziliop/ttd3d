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

private:
    void DrawPillSign(
        const FVector& WorldPos,
        const FString& Label,
        const FLinearColor& BgColor,
        const FLinearColor& BorderColor,
        const FLinearColor& TextColor);
};
