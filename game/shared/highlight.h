#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>

#include "game/shared/protocol.h"

namespace game {

// Presentation history only. The deterministic replay recorder continues
// to store inputs, independently of what the director picks for playback.
class HighlightRecorder {
public:
    void sample(std::uint32_t tick, std::uint8_t id, const std::string& name, Team team,
                HighlightSample pose);
    void fire(std::uint32_t tick, const FireEventMsg& shot);
    void objective(std::uint32_t tick, std::uint8_t id);
    void kill(std::uint32_t tick, std::uint8_t actor, std::uint8_t victim, bool headshot);
    void finish_tick(std::uint32_t tick);
    const std::optional<HighlightMsg>& best() const { return best_; }
    void forget(std::uint8_t id);
    void clear();

private:
    template <class T>
    struct Timed {
        std::uint32_t tick;
        T value;
    };
    struct Player {
        std::string name;
        Team team = Team::A;
        std::deque<Timed<HighlightSample>> poses;
    };
    struct Credit {
        std::uint8_t actor;
        bool kill;
        bool headshot;
    };
    std::array<Player, kMaxPlayers> players_;
    std::deque<Timed<HighlightEvent>> events_;
    std::deque<Timed<Credit>> credits_;
    std::optional<HighlightMsg> best_;
    std::uint32_t best_score_ = 0;
    std::optional<std::uint8_t> candidate_;
};

}  // namespace game
