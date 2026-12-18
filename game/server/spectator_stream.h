#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "engine/net/transport.h"
#include "game/shared/protocol.h"

namespace game {
class ServerGame;

// A single timeline per room, regardless of the number of viewers.
// Never bootstrap a late viewer from the live scoreboard or roster.
class SpectatorStream {
public:
    static constexpr std::uint32_t kDelay = 30 * 60;
    void tick(const std::set<std::uint32_t>& spectators, ServerGame& game,
              eng::IServerTransport& net, std::string_view private_layout = {});
    void competition(const CompetitionStateMsg& state) { competition_ = state; }
    void reset() { *this = {}; }
    void join(std::uint32_t peer) { welcomed_.erase(peer); }
    void leave(std::uint32_t peer) { welcomed_.erase(peer); }

private:
    using Packet = std::vector<std::uint8_t>;
    struct Frame {
        std::uint32_t tick = 0;
        std::string map;
        // Share the exact validated bytes across frames and retain them for
        // late viewers even if a moderator removes the map during the delay.
        std::shared_ptr<const std::string> shared_json;
        MatchMode mode = MatchMode::Tdm;
        std::array<Packet, kMaxPlayers> names;
        std::array<Packet, kMaxPlayers> scores, profiles;
        Packet match, summary, snapshot, grenades, competition;
    };
    struct Batch {
        std::uint32_t tick;
        std::vector<Packet> events;
        std::optional<Frame> frame;
    };
    std::optional<CompetitionStateMsg> competition_;
    std::uint32_t elapsed_ = 0;
    std::deque<Batch> queue_;
    std::optional<Frame> displayed_;
    std::set<std::uint32_t> welcomed_;
};
}  // namespace game
