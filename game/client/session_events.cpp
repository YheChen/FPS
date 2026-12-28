#include "game/client/session_events.h"

#include <optional>
#include <string>
#include <utility>

#include "engine/core/log.h"
#include "game/client/client_args.h"
#include "game/client/highlight_playback.h"
#include "game/client/map_editor.h"
#include "game/client/menu.h"
#include "game/client/net_client.h"
#include "game/client/settings.h"
#include "game/client/settings_store.h"
#include "game/client/update_retry.h"
#include "game/shared/map_markers.h"

namespace game {

bool SessionEvents::party(NetClient& net, const SessionMenu& view, bool local, bool party_lobby,
                          MatchPhase previous_phase) {
    if (net.take_party_return()) {
        reconnect.stop_waiting();
        return false;
    }
    if (!local && !net.spectator() && net.state() == NetClient::State::InGame) {
        bool changed = false;
        for (const auto& [id, other] : net.players()) {
            if (id >= recent_peers.size() || id == net.my_id() || other.bot || !other.peer ||
                recent_peers[id] == other.peer || other.name.empty())
                continue;
            recent_peers[id] = other.peer;
            changed |= settings.remember_player(other.name);
        }
        if (changed)
            save_settings(settings);
    }
    if (!party_lobby && net.party().in_lobby) {
        menu.reset();
        menu.open_party();
        view.open = true;
        view.chat = false;
        view.debug = false;
    } else if (party_lobby && !net.party().in_lobby && menu.showing_party()) {
        menu.reset();
        view.open = false;
    }
    if (party_lobby != net.party().in_lobby || previous_phase != net.match_phase())
        view.sync_cursor();
    return true;
}

bool SessionEvents::room_reset(NetClient& net, const SessionMenu& view, const char* menu_ip,
                               MenuAction& library_intent, const MapEditor& editor) {
    if (const auto info = net.take_room_info()) {
        reconnect.hello.room = info->code;
        menu.update_room(*info, invite_link(info->code, menu_ip));
        if (settings.remember_room(info->code))
            save_settings(settings);
        if (std::exchange(join_party, false) && !net.spectator()) {
            net.party_action(PartyAction::Join);
            if (!info->owner) {
                menu.open_party();
                view.open = true;
                view.sync_cursor();
            }
        }
    }
    if (library_intent != MenuAction::None && net.state() == NetClient::State::InGame &&
        net.room_owner()) {
        const auto intent = std::exchange(library_intent, MenuAction::None);
        menu.open_library(net, intent == MenuAction::Publish ? &editor.publication() : nullptr,
                          true);
        view.open = true;
        view.sync_cursor();
    }
    return net.take_room_reset();
}

bool SessionEvents::rotate(NetClient& net, const LoadMap& load, HighlightPlayback& highlight,
                           std::string& menu_error) {
    const auto next_map = net.take_map_change();
    if (!next_map)
        return true;
    highlight = {};
    if (!load(*next_map)) {
        menu_error = "server rotated to " + *next_map + ", which this client cannot load";
        reconnect.stop_waiting();
        return false;
    }
    eng::log::info("Rotated to '{}'", *next_map);
    return true;
}

bool SessionEvents::connected(NetClient& net, const LoadMap& load, const std::string& map_path,
                              const MapMarkers& arena_markers, bool local, bool was_connecting,
                              bool was_member, std::string& menu_error) {
    // A late joiner can receive a welcome for a different map without ever
    // receiving a rotation. Load it before checking mode markers and doors.
    const bool map_differs = net.state() == NetClient::State::InGame && !net.server_map().empty() &&
                             net.server_map() != map_path;
    std::optional<std::string> map_error;
    if (map_differs) {
        const std::string wanted = net.server_map();
        if (load(wanted)) {
            eng::log::info("Server is on '{}'; loaded it and joined", wanted);
        } else {
            map_error = "server is on " + wanted + ", which this client cannot load";
        }
    }
    // A snapshot can cross the reliable map/mode change in flight.
    // Only compare markers once the two channels agree on a mode.
    if (!map_error && net.state() == NetClient::State::InGame &&
        net.match_phase() == MatchPhase::Playing && net.match_mode() == net.objectives().mode) {
        if (const auto issue = marker_error(arena_markers, net.match_mode())) {
            map_error = map_path + ": " + *issue;
        }
    }
    if (!map_error && net.state() == NetClient::State::InGame &&
        !valid_door_mask(net.open_doors(), arena_markers.traversal.doors.size()))
        map_error = "Server sent a door outside the current map.";
    // Made it in: whatever we were waiting out is over.
    if (net.state() == NetClient::State::InGame && reconnect.waiting()) {
        eng::log::info("Reconnected after {} attempt(s)", reconnect.attempts);
        reconnect.stop_waiting();
    }
    // Server gone or refused us: back to the menu.
    const bool rejected = net.state() == NetClient::State::Rejected;
    const bool disconnected = net.state() == NetClient::State::Disconnected;
    const bool no_welcome = was_connecting && (net.state() != NetClient::State::InGame) && !local &&
                            reconnect.handshake <= 0;
    if (map_error || disconnected || rejected || no_welcome) {
        const auto reason = rejected ? std::optional{net.reject_reason()} : std::nullopt;
        if (!net.moderation().removal().empty()) {
            reconnect.stop_waiting();
            menu_error = net.moderation().removal();
        } else if (map_error) {
            reconnect.stop_waiting();
            eng::log::error("{}", *map_error);
            menu_error = *map_error;
        } else if (local) {
            reconnect.stop_waiting();
            menu_error = "Local match stopped. Restart the bot match.";
        } else if (disconnected && !was_connecting && !net.lost_connection()) {
            reconnect.stop_waiting();
            menu_error = "The server sent an invalid map. Try a different room.";
        } else if (!reconnect.handle_failure(menu_error, net.updating(), reason,
                                             net.lost_connection())) {
            menu_error = rejected ? net.rejection_message()
                                  : offline_message(reconnect.host.starts_with("wss://"));
        } else if (reconnect.kind == RetryKind::Temporary && was_member) {
            join_party = true;
        }
        return false;
    }
    return true;
}

}  // namespace game
