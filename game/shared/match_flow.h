#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/shared/protocol.h"

namespace game {

class Warmup {
public:
    bool advance(bool human_a, bool human_b);
    std::uint16_t seconds() const;

private:
    int elapsed_ = 0;
    int countdown_ = 0;
};

// Per victim. Coalesce pellets within one tick, but let each tick expire
// independently so a single late hit cannot renew earlier damage.
class AssistTracker {
public:
    void hit(std::uint8_t attacker, float damage, std::uint32_t tick);
    bool earned(std::uint8_t attacker, std::uint32_t tick) const;
    void forget(std::uint8_t attacker) { hits_[attacker].clear(); }

private:
    struct Hit {
        std::uint32_t tick;
        float damage;
    };
    std::array<std::vector<Hit>, kMaxPlayers> hits_;
};

void award_accolades(MatchSummaryMsg& summary);
// Next rotation entry first, then a deterministic permutation. The caller
// skips duplicate map/mode pairs until it has up to three choices.
std::vector<std::size_t> vote_options(std::size_t count, std::size_t current, std::uint32_t tick);
std::size_t winning_option(const VoteTallyMsg& tally);

}  // namespace game
