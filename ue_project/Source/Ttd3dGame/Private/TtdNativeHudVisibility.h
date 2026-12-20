#pragma once

#include "CoreMinimal.h"

namespace TtdNativeHudVisibility
{
	inline bool IsNativeTitle(uint32 NativeGameMode)
	{
		return (NativeGameMode & 0xFFu) == 0;
	}

	inline bool HasCompanyPresentation(uint32 NativeGameMode, bool bCompanyValid)
	{
		return !IsNativeTitle(NativeGameMode) && bCompanyValid;
	}
}
