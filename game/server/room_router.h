#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "engine/net/transport.h"
#include "game/server/server_game.h"
#include "game/server/stats_store.h"
#include "game/shared/bot.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

// The dedicated server polls the real transport once. A peer belongs to
// exactly one game from its first valid hello until it disconnects.
class RoomRouter {
public:
    RoomRouter(std::vector<MapGeometry> rotation, Arsenal arsenal, std::size_t max_rooms = 4,
               int bots = 0, BotConfig config = {}, StatsStore* stats = nullptr,
               std::optional<std::filesystem::path> record = std::nullopt);

    void handle_event(const eng::NetEvent& event, eng::IServerTransport& net);
    void tick(eng::IServerTransport& net);
    std::string status_json() const;
    std::size_t player_count() const;

    // The permanent public room owns the recording and supplies the process tick.
    ServerGame& first() { return *rooms_.front().game; }

private:
    struct Room {
        std::unique_ptr<ServerGame> game;
        std::set<std::uint32_t> peers;  // humans only
        std::size_t number = 0;         // stable in logs, never the invite code
        std::uint32_t empty_ticks = 0;
        std::string code;  // empty for a public match
        std::optional<std::uint32_t> owner;
        RoomSettingsMsg settings;
        std::optional<std::uint32_t> changed_at;

        void send_info(std::uint32_t peer, eng::IServerTransport& net) const;
    };

    Room& open_public(const std::optional<std::filesystem::path>& record);
    Room* select_room(const ClientHello& hello, std::uint32_t peer);
    bool configure(Room& room, const RoomSettingsMsg& settings, eng::IServerTransport& net);

    std::vector<MapGeometry> rotation_;
    Arsenal arsenal_;
    std::size_t max_rooms_;
    int bots_;
    BotConfig config_;
    StatsStore* stats_;
    std::size_t next_number_ = 1;
    std::vector<Room> rooms_;
    std::set<std::uint32_t> awaiting_hello_;
};

}  // namespace game
