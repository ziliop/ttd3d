#pragma once

#include "CoreMinimal.h"
#include "ttd3d_bridge_protocol.h"

namespace TtdNativeBridgeChooser
{
	struct FToken
	{
		int32 StartX = INDEX_NONE;
		int32 StartY = INDEX_NONE;
		int32 EndX = INDEX_NONE;
		int32 EndY = INDEX_NONE;
		uint32 MapGeneration = 0;
		uint32 ServerEpoch = 0;
		uint64 RequestId = 0;
		uint8 TransportType = 0;
		bool bRoad = false;
	};

	inline bool IsCurrent(const FToken& Submitted, const FToken& Desired,
		uint32 CurrentMapGeneration, uint32 CurrentServerEpoch)
	{
		return Submitted.MapGeneration != 0 && Submitted.ServerEpoch != 0 && Submitted.RequestId != 0 &&
			Submitted.StartX == Desired.StartX && Submitted.StartY == Desired.StartY &&
			Submitted.EndX == Desired.EndX && Submitted.EndY == Desired.EndY &&
			Submitted.TransportType == Desired.TransportType && Submitted.bRoad == Desired.bRoad &&
			Submitted.MapGeneration == Desired.MapGeneration && Submitted.ServerEpoch == Desired.ServerEpoch &&
			Submitted.RequestId == Desired.RequestId &&
			Submitted.MapGeneration == CurrentMapGeneration && Submitted.ServerEpoch == CurrentServerEpoch;
	}

	enum class ESortMode : uint8
	{
		Index = 0,
		Cost = 1,
		Speed = 2,
	};

	inline void SortCandidates(TArray<Ttd3dBridge::BridgeCandidateRecord>& Candidates,
		ESortMode Mode, bool bDescending)
	{
		Candidates.Sort([Mode, bDescending](const auto& A, const auto& B)
		{
			int64 Compare = 0;
			if (Mode == ESortMode::Index) Compare = static_cast<int64>(A.bridge_type) - B.bridge_type;
			else if (Mode == ESortMode::Cost) Compare = A.cost < B.cost ? -1 : A.cost > B.cost ? 1 : 0;
			else Compare = A.speed < B.speed ? -1 : A.speed > B.speed ? 1 : 0;
			if (Compare == 0) Compare = static_cast<int64>(A.bridge_type) - B.bridge_type;
			return bDescending ? Compare > 0 : Compare < 0;
		});
	}

	inline FString CandidateRowText(const Ttd3dBridge::BridgeCandidateRecord& Candidate)
	{
		const FString NativeText = UTF8_TO_TCHAR(Candidate.display_text);
		if (!NativeText.IsEmpty()) return NativeText;
		const FString Name = UTF8_TO_TCHAR(Candidate.name);
		const FString Speed = Candidate.speed == UINT16_MAX
			? TEXT("unlimited speed") : FString::Printf(TEXT("%u km/h"), Candidate.speed);
		return FString::Printf(TEXT("%s · %s · %lld"), *Name, *Speed, Candidate.cost);
	}

	inline bool HasCandidateType(const TArray<Ttd3dBridge::BridgeCandidateRecord>& Candidates, uint8 BridgeType)
	{
		return Candidates.ContainsByPredicate([BridgeType](const auto& Candidate)
			{ return Candidate.bridge_type == BridgeType; });
	}

	template <typename TTransportRecord>
	inline bool HasAvailableTransportType(const TArray<TTransportRecord>& Types, uint8 TransportType)
	{
		return Types.ContainsByPredicate([TransportType](const auto& Type)
			{ return Type.type == TransportType && (Type.flags & 0x02) != 0; });
	}
}
