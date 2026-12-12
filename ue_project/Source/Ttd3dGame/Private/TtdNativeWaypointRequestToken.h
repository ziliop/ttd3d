#pragma once

#include "CoreMinimal.h"

namespace TtdNativeWaypointRequestToken
{
	struct FToken
	{
		uint32 WaypointId = UINT32_MAX;
		uint32 VehicleOffset = 0;
		uint32 VehiclePageSize = 0;
		uint32 VehicleRevision = 0;
		uint32 MapGeneration = 0;
		uint32 ServerEpoch = 0;
	};

	inline bool IsStillDesired(const FToken& Submitted, const FToken& Desired,
		uint32 CurrentMapGeneration, uint32 CurrentServerEpoch)
	{
		return Submitted.WaypointId != UINT32_MAX && Submitted.WaypointId == Desired.WaypointId &&
			Submitted.VehicleOffset == Desired.VehicleOffset && Submitted.VehiclePageSize == Desired.VehiclePageSize &&
			Submitted.VehicleRevision == Desired.VehicleRevision && Submitted.MapGeneration == Desired.MapGeneration &&
			Submitted.ServerEpoch == Desired.ServerEpoch && Submitted.MapGeneration == CurrentMapGeneration &&
			Submitted.ServerEpoch == CurrentServerEpoch;
	}
}
