#pragma once

#include "CoreMinimal.h"
#include "ttd3d_bridge_protocol.h"

namespace TtdNativeVehicleService
{
	struct FTarget
	{
		uint32 VehicleId = UINT32_MAX;
		uint32 MapGeneration = 0;
		uint32 ServerEpoch = 0;
		uint8 Company = UINT8_MAX;

		bool IsValid() const { return VehicleId != UINT32_MAX && MapGeneration != 0 && ServerEpoch != 0; }
		bool operator==(const FTarget&) const = default;
	};

	struct FSelection
	{
		FTarget Target;
		uint32 Revision = 0;
		bool operator==(const FSelection&) const = default;
	};

	// A close or reselect invalidates the sequence even if the same ID is opened again.
	// The client drains outstanding replies independently of the visible selection.
	struct FState
	{
		FSelection Selected;
		Ttd3dBridge::VehicleServiceRecord Record{};
		int32 QuerySequence = 0;
		int32 ChangeSequence = 0;
		bool bChangeQueued = false;
		bool bMissing = false;
		double RefreshAt = 0.0;

		void Select(const FTarget& Target)
		{
			if (Selected.Target == Target) return;
			const uint32 Revision = Selected.Revision + 1;
			*this = {};
			Selected = {Target, Revision};
		}

		bool Busy() const { return bChangeQueued || ChangeSequence != 0 || QuerySequence != 0; }

		bool Accept(const FTarget& Submitted, int32 Sequence,
			const Ttd3dBridge::VehicleServiceRecord& Response, double Now)
		{
			if (!Submitted.IsValid() || Submitted != Selected.Target || Sequence == 0 || Sequence != QuerySequence)
				return false;
			QuerySequence = 0;
			bMissing = !Response.valid && Response.vehicle_id == UINT32_MAX;
			Record = Response.valid && Response.vehicle_id == Submitted.VehicleId &&
				(Response.flags & Ttd3dBridge::VEHICLE_SERVICE_PRIMARY) != 0
				? Response : Ttd3dBridge::VehicleServiceRecord{};
			// Refresh the last-service date and any remote edits without polling every frame.
			RefreshAt = Now + 2.0;
			return true;
		}

		bool CompleteChange(const FTarget& Submitted, int32 Sequence)
		{
			if (!Submitted.IsValid() || Submitted != Selected.Target || Sequence == 0 || Sequence != ChangeSequence)
				return false;
			ChangeSequence = 0;
			Record = {};
			RefreshAt = 0.0;
			return true;
		}
	};

	inline FString RejectionText(const FString& Error, const FString& Detail)
	{
		if (!Error.IsEmpty()) return Detail.IsEmpty() ? Error : FString::Printf(TEXT("%s: %s"), *Error, *Detail);
		if (!Detail.IsEmpty()) return Detail;
		return NSLOCTEXT("TtdService", "Rejected", "OpenTTD rejected the vehicle service interval change.").ToString();
	}

	enum class EAction : uint8 { Default, Time, Percent, Decrease, Increase };

	struct FChange
	{
		uint16 Interval = 0;
		bool bCustom = false;
		bool bPercent = false;
	};

	inline uint8 ModeIndex(const Ttd3dBridge::VehicleServiceRecord& Record)
	{
		if (!(Record.flags & Ttd3dBridge::VEHICLE_SERVICE_CUSTOM)) return 0;
		return (Record.flags & Ttd3dBridge::VEHICLE_SERVICE_PERCENT) ? 2 : 1;
	}

	inline bool MakeChange(const Ttd3dBridge::VehicleServiceRecord& Record, EAction Action, bool bControl, FChange& Change)
	{
		using namespace Ttd3dBridge;
		if (!Record.valid || !(Record.flags & VEHICLE_SERVICE_PRIMARY) ||
			!(Record.flags & VEHICLE_SERVICE_CAN_SELECT_MODE) || Record.interval > UINT16_MAX) return false;

		if (Action == EAction::Decrease || Action == EAction::Increase)
		{
			if (!Record.company_default || !(Record.flags & VEHICLE_SERVICE_CAN_ADJUST_INTERVAL) ||
				Record.min_interval > Record.max_interval || Record.max_interval > UINT16_MAX) return false;
			const int64 Step = bControl ? Record.ctrl_step : Record.step;
			if (Step == 0) return false;
			const int64 Proposed = Record.interval + (Action == EAction::Decrease ? -Step : Step);
			const int64 Value = FMath::Clamp<int64>(Proposed, Record.min_interval, Record.max_interval);
			if (Value == Record.interval) return false;
			Change = {static_cast<uint16>(Value), true, (Record.flags & VEHICLE_SERVICE_PERCENT) != 0};
			return true;
		}

		// Only the native helper knows the bounds in the destination units.
		// Pass the unchanged interval even when default servicing is disabled.
		if (Action != EAction::Default && Action != EAction::Time && Action != EAction::Percent) return false;
		Change = {static_cast<uint16>(Record.interval), Action != EAction::Default,
			Action == EAction::Default ? (Record.flags & VEHICLE_SERVICE_COMPANY_DEFAULT_PERCENT) != 0
				: Action == EAction::Percent};
		return true;
	}
}
