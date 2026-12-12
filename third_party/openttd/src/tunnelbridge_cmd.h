/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file tunnelbridge_cmd.h Command definitions related to tunnels and bridges. */

#ifndef TUNNELBRIDGE_CMD_H
#define TUNNELBRIDGE_CMD_H

#include "bridge_type.h"
#include "command_type.h"
#include "rail_type.h"
#include "road_type.h"
#include "transport_type.h"

#include <vector>

CommandCost CmdBuildBridge(DoCommandFlags flags, TileIndex tile_end, TileIndex tile_start, TransportType transport_type, BridgeType bridge_type, RailType railtype, RoadType roadtype);
CommandCost CmdBuildTunnel(DoCommandFlags flags, TileIndex start_tile, TransportType transport_type, RailType railtype, RoadType roadtype);

DEF_CMD_TRAIT(Commands::BuildBridge, CmdBuildBridge, CommandFlags({CommandFlag::Deity, CommandFlag::Auto, CommandFlag::NoWater}), CommandType::LandscapeConstruction)
DEF_CMD_TRAIT(Commands::BuildTunnel, CmdBuildTunnel, CommandFlags({CommandFlag::Deity, CommandFlag::Auto}),                       CommandType::LandscapeConstruction)

struct BridgeSpec;

/** A bridge choice and the price displayed by the classic chooser. */
struct BridgeBuildCandidate {
	BridgeType index;
	const BridgeSpec *spec;
	Money cost;
};

CommandCost QueryBridgeBuildCandidates(TileIndex start, TileIndex end, TransportType transport_type, RailType railtype,
		RoadType roadtype, std::vector<BridgeBuildCandidate> &candidates);
std::string GetBridgeBuildCandidateText(const BridgeBuildCandidate &candidate, TransportType transport_type);

void OnBridgeBuilt(TileIndex end_tile, TileIndex start_tile, TransportType transport_type, RoadType road_type);
void CcBuildBridge(Commands, const CommandCost &result, TileIndex end_tile, TileIndex tile_start, TransportType transport_type, BridgeType, RailType, RoadType);

#endif /* TUNNELBRIDGE_CMD_H */
