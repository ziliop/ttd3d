#pragma once

#include "CoreMinimal.h"
#include "ttd3d_bridge_protocol.h"

namespace TtdNativeTownViewportLabels
{
	inline constexpr float MaxVisibleCameraArmLengthCm = 20000.0f;
	inline constexpr int32 MaxVisibleLabels = 64;
	inline constexpr float LabelOverlapPaddingPx = 5.0f;

	inline bool IsEligibleTownRecord(const Ttd3dBridge::NativeEntityRecord& Entity,
		uint32 MapWidth, uint32 MapHeight)
	{
		return Entity.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Town) &&
			Entity.id <= UINT16_MAX && Entity.tile_x >= 0 && Entity.tile_y >= 0 &&
			static_cast<uint32>(Entity.tile_x) < MapWidth && static_cast<uint32>(Entity.tile_y) < MapHeight;
	}

	inline bool IsZoomVisible(float CameraArmLengthCm)
	{
		return FMath::IsFinite(CameraArmLengthCm) && CameraArmLengthCm <= MaxVisibleCameraArmLengthCm;
	}

	inline bool OverlapsWithPadding(const FBox2D& A, const FBox2D& B, float PaddingPx)
	{
		return A.Min.X < B.Max.X + PaddingPx && A.Max.X + PaddingPx > B.Min.X &&
			A.Min.Y < B.Max.Y + PaddingPx && A.Max.Y + PaddingPx > B.Min.Y;
	}

	inline bool ContainsScreenPoint(const FBox2D& Bounds, const FVector2D& Point)
	{
		return Bounds.bIsValid && Bounds.IsInside(Point);
	}
}
