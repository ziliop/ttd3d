#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "TtdGameMode.generated.h"

UCLASS()
class TTD3DGAME_API ATtdGameMode : public AGameModeBase
{
    GENERATED_BODY()

public:
    ATtdGameMode();

    virtual void StartPlay() override;
};
