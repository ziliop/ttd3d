#pragma once

#include "CoreMinimal.h"
#include "ttd3d_bridge_protocol.h"

inline bool Ttd3dNativeCommandShouldExpire(Ttd3dBridge::RequestKind Kind, double ElapsedSeconds,
	bool bMatchingResponseReady)
{
	return !bMatchingResponseReady && Kind != Ttd3dBridge::RequestKind::ConfirmedQuit && ElapsedSeconds > 5.0;
}

/** Carries a speed-command timeout from the bridge client to the world actor. */
struct FTtdNativeCommandTimeoutEvent
{
	void Record(Ttd3dBridge::RequestKind Kind, int32 Sequence, uint32 ServerEpoch)
	{
		if (Kind != Ttd3dBridge::RequestKind::SetFastForward || Sequence <= 0 || ServerEpoch == 0) return;
		TimedOutKind = Kind;
		TimedOutSequence = Sequence;
		TimedOutServerEpoch = ServerEpoch;
	}

	bool Consume(Ttd3dBridge::RequestKind& OutKind, int32& OutSequence, uint32& OutServerEpoch)
	{
		if (TimedOutSequence == 0) return false;
		OutKind = TimedOutKind;
		OutSequence = TimedOutSequence;
		OutServerEpoch = TimedOutServerEpoch;
		Reset();
		return true;
	}

	void Reset()
	{
		TimedOutKind = Ttd3dBridge::RequestKind::None;
		TimedOutSequence = 0;
		TimedOutServerEpoch = 0;
	}

private:
	Ttd3dBridge::RequestKind TimedOutKind = Ttd3dBridge::RequestKind::None;
	int32 TimedOutSequence = 0;
	uint32 TimedOutServerEpoch = 0;
};
