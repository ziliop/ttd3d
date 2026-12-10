#pragma once

#include "CoreMinimal.h"

/** Keeps a queued sign edit distinct from the specific request sent to OpenTTD. */
class FTtdNativeMapSignRequest
{
public:
    bool IsPending() const { return bPending; }

    uint64 Begin()
    {
        check(!bPending);
        bPending = true;
        return ++Token;
    }

    bool IsCurrent(uint64 RequestToken) const { return bPending && RequestToken == Token; }

    void MarkSubmitted(uint64 RequestToken, int32 RequestSequence)
    {
        check(IsCurrent(RequestToken) && Sequence == 0 && RequestSequence != 0);
        Sequence = RequestSequence;
    }

    bool DiscardQueued(uint64 RequestToken)
    {
        if (!IsCurrent(RequestToken) || Sequence != 0) return false;
        Reset();
        return true;
    }

    bool Complete(int32 ResponseSequence)
    {
        if (Sequence == 0 || Sequence != ResponseSequence) return false;
        Reset();
        return true;
    }

    bool ExpireLostSubmission(int32 OutstandingSequence)
    {
        if (Sequence == 0 || Sequence == OutstandingSequence) return false;
        Reset();
        return true;
    }

    void Reset()
    {
        bPending = false;
        Sequence = 0;
    }

private:
    uint64 Token = 0;
    int32 Sequence = 0;
    bool bPending = false;
};
