#pragma once

#include "CoreMinimal.h"
#include "Containers/StringConv.h"
#include <cstring>

/** Decode a bounded native speed string. Never present raw speed as a unit. */
template <size_t N>
FString TtdNativeSpeedText(const char (&Value)[N])
{
    const void* End = std::memchr(Value, '\0', N);
    if (End == nullptr || Value[0] == '\0') return TEXT("Unavailable");
    const int32 Length = static_cast<int32>(static_cast<const char*>(End) - Value);
    const FUTF8ToTCHAR Converted(Value, Length);
    if (Converted.Length() <= 0) return TEXT("Unavailable");
    const FTCHARToUTF8 RoundTrip(Converted.Get(), Converted.Length());
    if (RoundTrip.Length() != Length || std::memcmp(RoundTrip.Get(), Value, Length) != 0) return TEXT("Unavailable");
    return FString(Converted.Length(), Converted.Get());
}
