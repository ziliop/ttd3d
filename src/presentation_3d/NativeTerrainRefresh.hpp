#pragma once

#include "ttd3d_bridge_protocol.h"

namespace ttd3d::presentation {

inline bool NeedsTerrainRefresh(Ttd3dBridge::RequestKind kind, bool succeeded, bool quote_only)
{
    if (!succeeded || quote_only) return false;
    using Kind = Ttd3dBridge::RequestKind;
    switch (kind) {
        case Kind::BuildSingleRail:
        case Kind::RemoveSingleRail:
        case Kind::BuildSingleRoad:
        case Kind::RemoveSingleRoad:
        case Kind::BuildRailLine:
        case Kind::RemoveRailLine:
        case Kind::BuildSignal:
        case Kind::RemoveSignal:
        case Kind::BuildRailStation:
        case Kind::RemoveRailStation:
        case Kind::TerraformLand:
        case Kind::BuildRailDepot:
        case Kind::BuildRoadDepot:
        case Kind::BuildRoadStop:
        case Kind::BuildDock:
        case Kind::BuildShipDepot:
        case Kind::BuildAirport:
        case Kind::LevelLand:
        case Kind::BuildCompanyHQ:
        case Kind::ClearArea:
        case Kind::BuildTunnel:
        case Kind::BuildBridge:
        case Kind::FoundTown:
        case Kind::BuyLandArea:
        case Kind::PlantTreeArea:
        case Kind::BuildCanalLine:
        case Kind::BuildLock:
        case Kind::BuildRailWaypoint:
        case Kind::RemoveRailWaypoint:
        case Kind::ConvertRailArea:
        case Kind::ConvertRoadArea:
        case Kind::BuildEditorIndustry:
        case Kind::BuildEditorObject:
        case Kind::BuildSignalLine:
        case Kind::RemoveSignalLine:
        case Kind::DoTownAction:
        case Kind::ExpandTown:
        case Kind::DeleteTown:
            return true;
        default:
            return false;
    }
}

} // namespace ttd3d::presentation
