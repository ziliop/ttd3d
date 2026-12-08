#include "TtdCameraPawn.h"

#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "InputCoreTypes.h"

ATtdCameraPawn::ATtdCameraPawn()
{
    PrimaryActorTick.bCanEverTick = true;

    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("CameraRoot"));

    SpringArm = CreateDefaultSubobject<USpringArmComponent>(TEXT("SpringArm"));
    SpringArm->SetupAttachment(RootComponent);
    SpringArm->TargetArmLength = 5600.0f;
    SpringArm->SetRelativeRotation(FRotator(-38.0f, -45.0f, 0.0f));
    SpringArm->bDoCollisionTest = false;
    SpringArm->bEnableCameraLag = false;

    Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
    Camera->SetupAttachment(SpringArm, USpringArmComponent::SocketName);
}

void ATtdCameraPawn::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);

    APlayerController* PC = Cast<APlayerController>(GetController());
    if (!PC)
    {
        return;
    }

    FVector2D MousePos = FVector2D::ZeroVector;
    const bool bHasMouse = PC->GetMousePosition(MousePos.X, MousePos.Y);

    // Right-click drag: OpenTTD-style map scrolling
    if (PC->IsInputKeyDown(EKeys::RightMouseButton) && bHasMouse)
    {
        if (!bRightDragging)
        {
            bRightDragging = true;
            LastMousePos = MousePos;
        }
        else
        {
            const FVector2D DeltaPx = MousePos - LastMousePos;
            LastMousePos = MousePos;

            const float YawRad = FMath::DegreesToRadians(SpringArm->GetRelativeRotation().Yaw);
            const FVector ForwardDir(FMath::Cos(YawRad), FMath::Sin(YawRad), 0.0f);
            const FVector RightDir(-FMath::Sin(YawRad), FMath::Cos(YawRad), 0.0f);
            const float WorldPerPx = FMath::Clamp(SpringArm->TargetArmLength / 900.0f, 3.0f, 45.0f);

            FVector Loc = GetActorLocation();
            Loc -= RightDir * (DeltaPx.X * WorldPerPx);
            Loc += ForwardDir * (DeltaPx.Y * WorldPerPx);
            Loc.X = FMath::Clamp(Loc.X, -2000.0f, MapBoundX);
            Loc.Y = FMath::Clamp(Loc.Y, -2000.0f, MapBoundY);
            SetActorLocation(Loc);
        }
    }
    else
    {
        bRightDragging = false;
    }

    // Middle-click drag: 3D orbit (yaw + pitch)
    if (PC->IsInputKeyDown(EKeys::MiddleMouseButton) && bHasMouse)
    {
        if (!bMiddleDragging)
        {
            bMiddleDragging = true;
            LastMousePos = MousePos;
        }
        else
        {
            const FVector2D DeltaPx = MousePos - LastMousePos;
            LastMousePos = MousePos;

            FRotator ArmRot = SpringArm->GetRelativeRotation();
            ArmRot.Yaw += DeltaPx.X * 0.35f;
            ArmRot.Pitch = FMath::Clamp(ArmRot.Pitch - DeltaPx.Y * 0.25f, -75.0f, -22.0f);
            SpringArm->SetRelativeRotation(ArmRot);
        }
    }
    else
    {
        bMiddleDragging = false;
    }

    // Arrow keys ONLY for keyboard panning (W/A/S/D/Q/E are dedicated OpenTTD hotkeys!)
    float ForwardAxis = 0.0f;
    float RightAxis = 0.0f;
    if (PC->IsInputKeyDown(EKeys::Up)) ForwardAxis += 1.0f;
    if (PC->IsInputKeyDown(EKeys::Down)) ForwardAxis -= 1.0f;
    if (PC->IsInputKeyDown(EKeys::Right)) RightAxis += 1.0f;
    if (PC->IsInputKeyDown(EKeys::Left)) RightAxis -= 1.0f;

    if (FMath::Abs(ForwardAxis) > KINDA_SMALL_NUMBER || FMath::Abs(RightAxis) > KINDA_SMALL_NUMBER)
    {
        const float YawRad = FMath::DegreesToRadians(SpringArm->GetRelativeRotation().Yaw);
        const FVector ForwardDir(FMath::Cos(YawRad), FMath::Sin(YawRad), 0.0f);
        const FVector RightDir(-FMath::Sin(YawRad), FMath::Cos(YawRad), 0.0f);
        const float ZoomFactor = FMath::Clamp(SpringArm->TargetArmLength / 10000.0f, 0.4f, 2.5f);
        const FVector Delta = (ForwardDir * ForwardAxis + RightDir * RightAxis).GetSafeNormal()
            * PanSpeed * ZoomFactor * DeltaTime;
        FVector Loc = GetActorLocation() + Delta;
        Loc.X = FMath::Clamp(Loc.X, -2000.0f, MapBoundX);
        Loc.Y = FMath::Clamp(Loc.Y, -2000.0f, MapBoundY);
        SetActorLocation(Loc);
    }

    const float Wheel = PC->GetInputAnalogKeyState(EKeys::MouseWheelAxis);
    if (FMath::Abs(Wheel) > KINDA_SMALL_NUMBER)
    {
        AdjustZoom(Wheel);
    }

    if (PC->WasInputKeyJustPressed(EKeys::Home))
    {
        CenterOnWorldLocation(FVector(MapBoundX * 0.5f, MapBoundY * 0.5f, 0.0f));
    }
}

void ATtdCameraPawn::CenterOnWorldLocation(const FVector& WorldPos)
{
    SetActorLocation(FVector(WorldPos.X, WorldPos.Y, 0.0f));
}

void ATtdCameraPawn::SetNativeViewTarget(const FVector& WorldPos, float ArmLength)
{
    SetActorLocation(WorldPos);
    SpringArm->TargetArmLength = FMath::Clamp(ArmLength, MinZoom, MaxZoom);
}

void ATtdCameraPawn::SetMapBounds(float WidthCm, float HeightCm)
{
    MapBoundX = FMath::Max(1600.0f, WidthCm);
    MapBoundY = FMath::Max(1600.0f, HeightCm);
}

void ATtdCameraPawn::AdjustZoom(float WheelDelta)
{
    SpringArm->TargetArmLength = FMath::Clamp(
        SpringArm->TargetArmLength - WheelDelta * ZoomStep,
        MinZoom,
        MaxZoom);
}
