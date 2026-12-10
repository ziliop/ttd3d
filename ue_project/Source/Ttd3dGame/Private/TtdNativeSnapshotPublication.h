#pragma once

#include "TtdOpenTTDClient.h"

namespace TtdNativeSnapshotPublication
{
	inline void ApplyAuthoritativeMapGeneration(FTtdOpenTTDRegionSnapshot& Snapshot, uint32 MapGeneration)
	{
		Snapshot.MapGeneration = MapGeneration;
	}
}
