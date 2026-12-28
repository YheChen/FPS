#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>

#include "game/shared/protocol.h"

namespace game {

class HighlightPlayback;
class MapEditor;
struct MapMarkers;
class Menu;
enum class MenuAction;
class NetClient;
struct Reconnect;
struct Settings;

// Changed by the lobby before input runs. Capture depends on the new state.
struct SessionMenu {
    bool& open;
    bool& chat;
    bool& debug;
    std::function<void()> sync_cursor;
};

struct SessionEvents {
    Menu& menu;
    Settings& settings;
    Reconnect& reconnect;
    bool join_party;
    std::array<std::uint32_t, kMaxPlayers> recent_peers{};

    // False means the server has sent the party back to the main menu.
    bool party(NetClient& net, const SessionMenu& view, bool local, bool party_lobby,
               MatchPhase previous_phase);
    // Process an invitation and any pending library action before a room reset.
    bool room_reset(NetClient& net, const SessionMenu& view, const char* menu_ip,
                    MenuAction& library_intent, const MapEditor& editor);

    // Both a reliable rotation and a welcome can change the map. The owner
    // of the physics world rebuilds prediction on every successful load.
    using LoadMap = std::function<bool(const std::string&)>;
    bool rotate(NetClient& net, const LoadMap& load, HighlightPlayback& highlight,
                std::string& menu_error);
    bool connected(NetClient& net, const LoadMap& load, const std::string& map_path,
                   const MapMarkers& arena_markers, bool local, bool was_connecting,
                   bool was_member, std::string& menu_error);
};

}  // namespace game
