#pragma once

#include "CoreMinimal.h"
#include "ttd3d_bridge_protocol.h"

namespace TtdNativeStationWaypointLabels
{
	inline constexpr uint8 ShowStationNames = Ttd3dBridge::LABEL_DISPLAY_STATION;
	inline constexpr uint8 ShowWaypointNames = Ttd3dBridge::LABEL_DISPLAY_WAYPOINT;
	inline constexpr uint8 ShowCompetitorSigns = Ttd3dBridge::LABEL_DISPLAY_COMPETITOR;
	inline constexpr uint8 FacilityTrain = 1u << 0;
	inline constexpr uint8 FacilityTruckStop = 1u << 1;
	inline constexpr uint8 FacilityBusStop = 1u << 2;
	inline constexpr uint8 FacilityAirport = 1u << 3;
	inline constexpr uint8 FacilityDock = 1u << 4;
	inline constexpr uint8 FacilityGhost = Ttd3dBridge::LABEL_STATION_FACILITY_GHOST;

	inline bool IsStation(const Ttd3dBridge::NativeEntityRecord& Entity)
	{
		return Entity.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Station);
	}

	inline bool IsWaypoint(const Ttd3dBridge::NativeEntityRecord& Entity)
	{
		return Entity.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Waypoint);
	}

	inline bool IsBuoy(uint32 StationType)
	{
		return StationType == 6;
	}

	inline bool HasDisplayOption(uint8 DisplayOptions, uint8 Option)
	{
		return (DisplayOptions & Option) != 0;
	}

	inline bool IsEligibleMapEntity(const Ttd3dBridge::NativeEntityRecord& Entity,
		uint32 MapWidth, uint32 MapHeight)
	{
		return (IsStation(Entity) || IsWaypoint(Entity)) && Entity.id <= UINT16_MAX &&
			Entity.tile_x >= 0 && Entity.tile_y >= 0 &&
			static_cast<uint32>(Entity.tile_x) < MapWidth &&
			static_cast<uint32>(Entity.tile_y) < MapHeight;
	}

	inline bool IsForeignCompanyHidden(uint8 Owner, uint8 LocalCompany, bool bShowCompetitorSigns)
	{
		constexpr uint8 OwnerNone = 0x10;
		return !bShowCompetitorSigns && Owner != OwnerNone && Owner != LocalCompany;
	}

	inline bool IsStationFacilityVisible(uint32 Facilities, uint8 FacilityDisplayMask)
	{
		const uint8 NativeFacilities = static_cast<uint8>(Facilities);
		const uint8 EffectiveFacilities = NativeFacilities == 0 ? FacilityGhost : NativeFacilities;
		return (EffectiveFacilities & FacilityDisplayMask) != 0;
	}

	inline bool ShouldShowStation(const Ttd3dBridge::NativeEntityRecord& Entity,
		uint8 DisplayOptions, uint8 FacilityDisplayMask, uint8 LocalCompany)
	{
		return IsStation(Entity) && HasDisplayOption(DisplayOptions, ShowStationNames) &&
			IsStationFacilityVisible(Entity.metric_a, FacilityDisplayMask) &&
			!IsForeignCompanyHidden(Entity.owner, LocalCompany,
				HasDisplayOption(DisplayOptions, ShowCompetitorSigns));
	}

	inline bool ShouldShowWaypoint(const Ttd3dBridge::NativeEntityRecord& Entity,
		uint8 DisplayOptions, uint8 LocalCompany)
	{
		if (!IsWaypoint(Entity) || !HasDisplayOption(DisplayOptions, ShowWaypointNames)) return false;
		return !IsForeignCompanyHidden(Entity.owner, LocalCompany,
			HasDisplayOption(DisplayOptions, ShowCompetitorSigns));
	}

	inline FColor DecodeNativeRgba(uint32 NativeRgba)
	{
		return FColor(static_cast<uint8>((NativeRgba >> 24) & 0xFF),
			static_cast<uint8>((NativeRgba >> 16) & 0xFF),
			static_cast<uint8>((NativeRgba >> 8) & 0xFF),
			static_cast<uint8>(NativeRgba & 0xFF));
	}

	inline bool IsWaypointInUse(uint32 Facilities)
	{
		constexpr uint8 InUseFacilities = FacilityTrain | FacilityTruckStop | FacilityBusStop |
			FacilityAirport | FacilityDock;
		return (static_cast<uint8>(Facilities) & InUseFacilities) != 0;
	}

	inline bool UsesNeutralLabelPalette(const Ttd3dBridge::NativeEntityRecord& Entity)
	{
		constexpr uint8 OwnerNone = 0x10;
		if (Entity.owner == OwnerNone) return true;
		if (IsStation(Entity)) return Entity.metric_a == 0;
		if (IsWaypoint(Entity)) return !IsWaypointInUse(Entity.metric_a);
		return true;
	}

	inline bool ShouldShowMapSign(uint8 Owner, uint8 LocalCompany, bool bShowCompetitors, bool bDeity)
	{
		return bShowCompetitors || Owner == LocalCompany || bDeity;
	}

}
