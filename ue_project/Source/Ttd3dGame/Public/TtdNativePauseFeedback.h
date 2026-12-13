#pragma once

#include "CoreMinimal.h"

// The HUD has one toast slot. Only the command that filled it may dismiss it.
struct FTtdNativePauseFeedback
{
    int32 Sequence = 0;
    uint32 Epoch = 0;

    bool Matches(int32 ReplySequence, uint32 ReplyEpoch) const
    {
        return Sequence != 0 && Epoch != 0 && Sequence == ReplySequence && Epoch == ReplyEpoch;
    }
};
