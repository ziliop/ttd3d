#include "TtdCameraPawn.h"

#include "Camera/CameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "InputCoreTypes.h"
#include "presentation_3d/NativeCameraClearance.hpp"
#include "presentation_3d/NativeStartupFraming.hpp"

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
            if (DeltaPx.Y != 0.0f) ManualStartupPitch = ArmRot.Pitch;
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

    // Terrain-Z floor clamp near steep hills / MinZoom (keeps bDoCollisionTest=false to avoid pop-in).
    if (UWorld* World = GetWorld(); World && Camera && SpringArm)
    {
        const FVector EyeLoc = Camera->GetComponentLocation();
        FHitResult GroundHit;
        const FVector TraceStart(EyeLoc.X, EyeLoc.Y, EyeLoc.Z + 4000.0f);
        const FVector TraceEnd(EyeLoc.X, EyeLoc.Y, -2000.0f);
        if (World->LineTraceSingleByChannel(GroundHit, TraceStart, TraceEnd, ECC_Visibility))
        {
            FVector RootLoc = GetActorLocation();
            const float SafeRootZ = static_cast<float>(ttd3d::presentation::ComputeTerrainSafeCameraRootZ(
                0.0,
                static_cast<double>(GroundHit.ImpactPoint.Z),
                static_cast<double>(SpringArm->TargetArmLength),
                static_cast<double>(SpringArm->GetRelativeRotation().Pitch),
                260.0));
            if (FMath::Abs(RootLoc.Z - SafeRootZ) > 1.0f)
            {
                RootLoc.Z = FMath::FInterpTo(RootLoc.Z, SafeRootZ, DeltaTime, 12.0f);
                SetActorLocation(RootLoc);
            }
        }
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

void ATtdCameraPawn::FrameNativeWorldBounds(const FVector& MinBounds, const FVector& MaxBounds)
{
    const FVector Center = (MinBounds + MaxBounds) * 0.5f;
    float AspectRatio = 16.0f / 9.0f;
    if (GEngine != nullptr && GEngine->GameViewport != nullptr)
    {
        FVector2D ViewportSize = FVector2D::ZeroVector;
        GEngine->GameViewport->GetViewportSize(ViewportSize);
        if (ViewportSize.X > 0.0 && ViewportSize.Y > 0.0)
        {
            AspectRatio = static_cast<float>(ViewportSize.X / ViewportSize.Y);
        }
    }

    if (Camera->bConstrainAspectRatio && Camera->AspectRatio > 0.0f)
    {
        AspectRatio = Camera->AspectRatio;
    }

    float FitHorizontalFov = Camera->FieldOfView;
    const APlayerController* PlayerController = Cast<APlayerController>(GetController());
    const ULocalPlayer* LocalPlayer = PlayerController != nullptr ? PlayerController->GetLocalPlayer() : nullptr;
    const EAspectRatioAxisConstraint AxisConstraint = LocalPlayer != nullptr
        ? LocalPlayer->AspectRatioAxisConstraint.GetValue()
        : AspectRatio_MaintainYFOV;
    const bool bMaintainHorizontalFov = AxisConstraint == AspectRatio_MaintainXFOV ||
        (AxisConstraint == AspectRatio_MajorAxisFOV && AspectRatio > 1.0f);
    if (!bMaintainHorizontalFov && Camera->AspectRatio > 0.0f)
    {
        // Unreal's default MaintainY constraint preserves the vertical field
        // of view and changes horizontal coverage with the viewport shape.
        const double HalfHorizontalFov = FMath::DegreesToRadians(Camera->FieldOfView * 0.5);
        const double HalfVerticalFov = FMath::Atan(FMath::Tan(HalfHorizontalFov) / Camera->AspectRatio);
        FitHorizontalFov = FMath::RadiansToDegrees(2.0 * FMath::Atan(
            FMath::Tan(HalfVerticalFov) * AspectRatio));
    }

    FRotator ArmRotation = SpringArm->GetRelativeRotation();
    const ttd3d::presentation::WorldBounds3d Bounds{
        MinBounds.X, MinBounds.Y, MinBounds.Z,
        MaxBounds.X, MaxBounds.Y, MaxBounds.Z};
    const double BoundsDiagonal = FVector::Distance(MinBounds, MaxBounds);
    // Preserve the ordinary zoom limit for normal scenes, but allow startup
    // framing to zoom out far enough for a genuinely large settlement/map.
    const double MaxFrameArm = FMath::Max(static_cast<double>(MaxZoom), BoundsDiagonal * 128.0 + 1000.0);
    if (!ManualStartupPitch.IsSet()) ManualStartupPitch = ArmRotation.Pitch;
    ArmRotation.Pitch = ttd3d::presentation::ChooseStartupPitch(
        Bounds, MapBoundX, MapBoundY, ArmRotation.Yaw, ManualStartupPitch.GetValue(),
        FitHorizontalFov, AspectRatio, MinZoom, MaxFrameArm);
    SpringArm->SetRelativeRotation(ArmRotation);
    const double ArmLength = ttd3d::presentation::ComputeStartupArmLength(
        Bounds, ArmRotation.Yaw, ArmRotation.Pitch, FitHorizontalFov, AspectRatio,
        MinZoom, MaxFrameArm, 0.82);
    MaxZoom = FMath::Max(MaxZoom, static_cast<float>(ArmLength * 1.1));
    SetNativeViewTarget(Center, static_cast<float>(ArmLength));
}

void ATtdCameraPawn::SetMapBounds(float WidthCm, float HeightCm)
{
    MapBoundX = FMath::Max(1600.0f, WidthCm);
    MapBoundY = FMath::Max(1600.0f, HeightCm);
}

void ATtdCameraPawn::AdjustZoom(float WheelDelta)
{
    const float EffectiveStep = FMath::Clamp(SpringArm->TargetArmLength * 0.20f, 220.0f, ZoomStep * 1.5f);
    SpringArm->TargetArmLength = FMath::Clamp(
        SpringArm->TargetArmLength - WheelDelta * EffectiveStep,
        MinZoom,
        MaxZoom);
}
