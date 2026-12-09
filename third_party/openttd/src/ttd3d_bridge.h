/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it
 * under the GNU General Public License version 2.
 */

#ifndef TTD3D_BRIDGE_H
#define TTD3D_BRIDGE_H

#include "command_type.h"

namespace TTD3DBridge {

/** Process one pending local 3D-view request on the OpenTTD game thread. */
void ProcessRequest() noexcept;

/** Registered native command callback that completes the outstanding bridge response. */
void OnCommandComplete(Commands cmd, const CommandCost &result, TileIndex tile);

/** Complete a named load after OpenTTD has finished its native mode transition. */
void OnLoadComplete(bool loaded, std::string_view error, std::string_view extra);

/** Mark the authoritative map allocation boundary for renderer cache invalidation. */
void NotifyMapReplaced() noexcept;

} // namespace TTD3DBridge

#endif // TTD3D_BRIDGE_H
