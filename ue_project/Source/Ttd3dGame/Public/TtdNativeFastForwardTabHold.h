#pragma once

/** Tracks classic Tab's hold-to-fast-forward intent independently of command delivery. */
struct FTtdNativeFastForwardTabHold
{
    void BeginHold()
    {
        bHeld = true;
        bReleasePending = false;
    }

    void BeginRelease()
    {
        bHeld = false;
        bReleasePending = true;
    }

    bool IsActive() const { return bHeld || bReleasePending; }
    bool IsHeld() const { return bHeld; }
    bool IsReleasePending() const { return bReleasePending; }

    bool CompleteReleaseIfConverged(bool bNativeNormal, bool bRequestOutstanding, bool bQueuedSpeedAction,
        bool bRequiresAcknowledgedCorrection = false)
    {
        if (!bReleasePending || !bNativeNormal || bRequestOutstanding || bQueuedSpeedAction ||
            bRequiresAcknowledgedCorrection) return false;
        bReleasePending = false;
        return true;
    }

    void Cancel()
    {
        bHeld = false;
        bReleasePending = false;
    }

private:
    bool bHeld = false;
    bool bReleasePending = false;
};
