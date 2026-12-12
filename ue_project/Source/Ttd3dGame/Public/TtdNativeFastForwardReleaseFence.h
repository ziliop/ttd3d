#pragma once

/** Requires a successful normal-speed acknowledgement after a local Tab hold. */
struct FTtdNativeFastForwardReleaseFence
{
	void BeginHold() { bRequiresAcknowledgedNormalSpeed = true; }
	void AcknowledgeNormalSpeed() { bRequiresAcknowledgedNormalSpeed = false; }
	void Reset() { bRequiresAcknowledgedNormalSpeed = false; }
	bool RequiresAcknowledgedNormalSpeed() const { return bRequiresAcknowledgedNormalSpeed; }

private:
	bool bRequiresAcknowledgedNormalSpeed = false;
};
