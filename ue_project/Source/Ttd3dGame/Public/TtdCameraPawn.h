#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "TtdCameraPawn.generated.h"

class UCameraComponent;
class USpringArmComponent;

UCLASS()
class TTD3DGAME_API ATtdCameraPawn : public APawn
{
    GENERATED_BODY()

public:
    ATtdCameraPawn();

    virtual void Tick(float DeltaTime) override;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|Camera")
    TObjectPtr<USpringArmComponent> SpringArm;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|Camera")
    TObjectPtr<UCameraComponent> Camera;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TTD3D|Camera")
    float PanSpeed = 14000.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TTD3D|Camera")
    float ZoomStep = 1400.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TTD3D|Camera")
    float MinZoom = 1500.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TTD3D|Camera")
    float MaxZoom = 26000.0f;

    void CenterOnWorldLocation(const FVector& WorldPos);
    void SetNativeViewTarget(const FVector& WorldPos, float ArmLength);
    void FrameNativeWorldBounds(const FVector& MinBounds, const FVector& MaxBounds);
    void SetMapBounds(float WidthCm, float HeightCm);
    void AdjustZoom(float WheelDelta);

private:
    bool bRightDragging = false;
    bool bMiddleDragging = false;
    TOptional<float> ManualStartupPitch;
    FVector2D LastMousePos = FVector2D::ZeroVector;
    float MapBoundX = 80000.0f;
    float MapBoundY = 80000.0f;
};
