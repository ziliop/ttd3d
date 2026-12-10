/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it
 * under the GNU General Public License version 2.
 */

#ifndef TTD3D_BRIDGE_H
#define TTD3D_BRIDGE_H

#include <cstdint>
#include <string_view>
#include "command_type.h"
#include "signs_type.h"

namespace TTD3DBridge {

/** Process one pending local 3D-view request on the OpenTTD game thread. */
void ProcessRequest() noexcept;

/** Mark the shared bridge unavailable after OpenTTD has completed shutdown. */
void NotifyProcessShutdown() noexcept;

/** Registered native command callback that completes the outstanding bridge response. */
void OnCommandComplete(Commands cmd, const CommandCost &result, TileIndex tile);

/** Return the native SignID after a local placement finishes. */
void OnMapSignPlaced(Commands cmd, const CommandCost &result, SignID id);

/** Invalidate a paged directory after the native sign pool changes. */
void NotifyMapSignsChanged() noexcept;

/** Complete a named load after OpenTTD has finished its native mode transition. */
void OnLoadComplete(bool loaded, std::string_view error, std::string_view extra);

/** Record a native OpenTTD multiplayer connection failure for the bridge UI. */
void NotifyMultiplayerFailure(uint32_t attempt_id, uint32_t error) noexcept;

/** Publish OpenTTD's server-reboot reconnect schedule without creating a new join attempt. */
void NotifyMultiplayerReconnectScheduled() noexcept;

/** Transition the scheduled native reconnect into an active bridge-visible connection attempt. */
void NotifyMultiplayerReconnectStarted() noexcept;

/** Publish failure to begin OpenTTD's scheduled automatic reconnect. */
void NotifyMultiplayerReconnectFailed() noexcept;

/** Report a native server password challenge without opening OpenTTD's hidden GUI. */
void NotifyMultiplayerPasswordRequired(uint32_t attempt_id) noexcept;

/** Return the bridge's currently active multiplayer attempt ID. */
uint32_t GetMultiplayerAttemptId() noexcept;

/** Clear a password challenge after the client submitted a response. */
void NotifyMultiplayerPasswordSubmitted() noexcept;

/** Release any password challenge request held by the network client. */
void CancelMultiplayerPasswordRequest() noexcept;

/** Complete the currently active server-list search (internet or LAN). */
void NotifyMultiplayerServerSearchComplete(uint32_t source, uint32_t generation, bool success) noexcept;

/** Reply to the current native authentication password challenge. */
bool SubmitMultiplayerPassword(std::string_view password);

/** Mark the authoritative map allocation boundary for renderer cache invalidation. */
void NotifyMapReplaced() noexcept;

/** Clear credentials after OpenTTD has closed a hosted server's network listeners. */
void NotifyHostedServerStopped() noexcept;

/** Publish a native host listener startup failure to the bridge and HUD. */
void NotifyHostedServerStartFailed() noexcept;

/** Mark an invite-only server's coordinator code as unavailable after coordinator failure. */
void NotifyHostedInviteCodeUnavailable() noexcept;

/** Capture a formatted native chat line for the fixed-size bridge snapshot. */
void CaptureMultiplayerChat(uint32_t packed_colour, uint32_t duration, std::string_view message) noexcept;

} // namespace TTD3DBridge

#endif // TTD3D_BRIDGE_H
