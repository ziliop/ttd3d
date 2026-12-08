#include "TtdGameMode.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "TtdCameraPawn.h"
#include "TtdGameHud.h"
#include "TtdGameWorldActor.h"
#include "TtdPlayerController.h"

ATtdGameMode::ATtdGameMode()
{
    DefaultPawnClass = ATtdCameraPawn::StaticClass();
    PlayerControllerClass = ATtdPlayerController::StaticClass();
    HUDClass = ATtdGameHud::StaticClass();
}

void ATtdGameMode::StartPlay()
{
    Super::StartPlay();

    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }

    ATtdGameWorldActor* WorldActor = nullptr;
    for (TActorIterator<ATtdGameWorldActor> It(World); It; ++It)
    {
        WorldActor = *It;
        break;
    }
    if (!WorldActor)
    {
        WorldActor = World->SpawnActor<ATtdGameWorldActor>(FVector::ZeroVector, FRotator::ZeroRotator);
    }

    if (WorldActor)
    {
        if (APlayerController* PC = World->GetFirstPlayerController())
        {
            if (ATtdCameraPawn* Cam = Cast<ATtdCameraPawn>(PC->GetPawn()))
            {
                const auto& Towns = WorldActor->GetSnapshot().towns;
                if (!WorldActor->bConnectToOpenTTD && !Towns.empty())
                {
                    Cam->CenterOnWorldLocation(WorldActor->TileToWorldCenter(Towns[0].tile));
                }
                else if (!WorldActor->bConnectToOpenTTD)
                {
                    const float Half = 0.5f * static_cast<float>(WorldActor->MapSizeTiles)
                        * WorldActor->GetWorldScaleConfig().tile_size_cm;
                    Cam->CenterOnWorldLocation(FVector(Half, Half, 0.0f));
                }
            }
        }
    }
}
