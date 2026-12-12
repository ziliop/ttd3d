#pragma once

#include "CoreMinimal.h"

namespace TtdNativeSessionOwnership
{
// A lost mapping discards the client's request sequences even if a new
// mapping later reports the same server epoch.
inline bool ShouldInvalidate(uint32 SessionEpoch, bool bConnected, uint32 ConnectedEpoch)
{
    return SessionEpoch != 0 && (!bConnected || SessionEpoch != ConnectedEpoch);
}
}
