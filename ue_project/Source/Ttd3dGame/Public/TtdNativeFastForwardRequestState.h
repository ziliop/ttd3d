#pragma once

/** Tracks the exact speed request whose completion controls cached Tab intent. */
struct FTtdNativeFastForwardRequestState
{
	void SetRequested(bool bRequested)
	{
		bRequestedStateValid = true;
		bRequestedState = bRequested;
	}

	bool IsRequested(bool bRequested) const
	{
		return bRequestedStateValid && bRequestedState == bRequested;
	}

	bool HasRequestedState() const { return bRequestedStateValid; }

	bool IsSubmitted(int32 Sequence, uint32 ServerEpoch, bool bRequested) const
	{
		return Matches(Sequence, ServerEpoch) && bRequestedState == bRequested;
	}

	bool Complete(int32 Sequence, uint32 ServerEpoch, bool bSucceeded)
	{
		if (!Matches(Sequence, ServerEpoch)) return false;
		ClearSubmitted();
		if (!bSucceeded) bRequestedStateValid = false;
		return true;
	}

	bool Timeout(int32 Sequence, uint32 ServerEpoch)
	{
		if (!Matches(Sequence, ServerEpoch)) return false;
		ClearSubmitted();
		bRequestedStateValid = false;
		return true;
	}

	void TrackSubmitted(int32 Sequence, uint32 ServerEpoch, bool bRequested)
	{
		if (Sequence <= 0 || ServerEpoch == 0) return;
		SubmittedSequence = Sequence;
		SubmittedServerEpoch = ServerEpoch;
		SetRequested(bRequested);
	}

	void Invalidate()
	{
		bRequestedStateValid = false;
		ClearSubmitted();
	}

private:
	bool Matches(int32 Sequence, uint32 ServerEpoch) const
	{
		return SubmittedSequence != 0 && Sequence == SubmittedSequence && ServerEpoch == SubmittedServerEpoch;
	}

	void ClearSubmitted()
	{
		SubmittedSequence = 0;
		SubmittedServerEpoch = 0;
	}

	bool bRequestedStateValid = false;
	bool bRequestedState = false;
	int32 SubmittedSequence = 0;
	uint32 SubmittedServerEpoch = 0;
};
