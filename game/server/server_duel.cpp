#include "game/server/server_game.h"

#include <cstddef>
#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "game/shared/duel.h"

namespace game {

std::optional<glm::vec3> ServerGame::duel_spawn(Team team) const {
    const auto starts = duel_starts(markers_.spawns);
    if (!starts)
        return std::nullopt;
    // Sides swap every round, so neither player keeps the better end.
    const bool swap = (round_.number % 2 == 0) != (team == Team::B);
    return swap ? starts->second : starts->first;
}

void ServerGame::step_duel(eng::IServerTransport& net) {
    const auto before = round_.phase;
    advance_duel(round_, contestants());
    if (before == RoundPhase::Result) {
        if (round_.ticks != 0)
            return;
        restore_cover();
        set_open_doors(0);
        start_duel_round(round_, next_duel_round(round_.number));
        grenades_.clear();
        rockets_.clear();
        smoke_.clear();
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (!players_[id])
                continue;
            players_[id]->observing = false;
            respawn_player(id, net);
        }
        broadcast_reliable(encode(match_state()), net);
        return;
    }
    if (before == round_.phase)
        return;
    if (duel_scored(round_)) {
        balance_objective("round_won", kNoPlayer, round_.winner, round_.number);
        auto& wins = objectives_.scores[static_cast<std::size_t>(round_.winner)];
        ++wins;
        for (auto& slot : players_)
            if (slot && slot->team == round_.winner)
                ++slot->stats.objectives;
        if (duel_finished(objectives_.scores[0], objectives_.scores[1], rules_.score_limit)) {
            end_match(net);
            return;
        }
    }
    broadcast_reliable(encode(match_state()), net);
}

}  // namespace game
