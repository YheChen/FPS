#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "engine/net/loopback.h"
#include "game/server/server_game.h"

namespace game {
struct ReplayActor {
    bool active = false;
    bool alive = false;
    Team team = Team::A;
    PlayerState state{};
    float yaw = 0;
    float pitch = 0;
    Health health{};
    Loadout loadout{};
    MatchRow stats{};
    PlayerClass active_class{};
};

// A replay drives the same server as a public match, but there is only
// one output: the local observer. Private unicast messages are discarded.
// Map geometry and the recording outlive this cursor.
class MatchReplay {
public:
    MatchReplay(const MapGeometry& map, const Replay& replay);
    void restart();
    bool finished() const { return tick() >= replay_.end_tick; }
    std::uint32_t tick() const { return game_->timeline_tick(); }
    std::uint32_t checksum() const { return game_->replay_checksum(); }
    const ServerGame& game() const { return *game_; }
    std::uint32_t open_doors() const { return game_->open_doors(); }
    void step();
    // Read the loopback broadcasts before the next step.
    std::span<const eng::NetEvent> messages() const { return messages_; }
    ReplayActor actor(std::uint8_t id) const;
    std::array<std::string, kMaxPlayers> names() const;
    MatchStateMsg score() const { return game_->match_state(); }
    const ObjectiveState& objectives() const { return game_->objectives_.state; }
    MatchMode match_mode() const { return game_->mode(); }
    MatchPhase match_phase() const { return game_->phase(); }
    bool has_pickup_state(std::size_t count) const { return game_->pickup_ticks_.size() == count; }
    const std::vector<std::uint16_t>& pickup_ticks() const { return game_->pickup_ticks_; }
    std::span<const SmokeCloud> smoke_clouds() const { return game_->smoke_; }
    std::vector<SentryView> sentries() const {
        std::vector<SentryView> out;
        for (const auto& s : game_->sentries_)
            if (s)
                out.push_back(s->view);
        return out;
    }
    const RoundView& round() const { return game_->round_; }
    std::span<const GrenadeState> grenades() const { return game_->grenades_; }
    std::span<const RocketState> rockets() const { return game_->rockets_; }

private:
    void pump();
    const MapGeometry& map_;
    const Replay& replay_;
    std::size_t next_ = 0;
    std::unique_ptr<ServerGame> game_;
    eng::LoopbackPair pair_;
    std::vector<eng::NetEvent> messages_;
};
}  // namespace game
