#include "game/server/server_game.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/shared/party.h"

namespace game {

// Late entrants cannot buy three new lives by reconnecting. Profile
// reservations restore the life already in progress instead.
void ServerGame::party_join(Player& player) {
    if (mode() == MatchMode::Oitc && party_started_) {
        player.stats.deaths = kChamberLives;
        player.observing = true;
        player.alive = false;
        player.health.current = 0;
    }
}

void ServerGame::infect(std::uint8_t id, eng::IServerTransport& net) {
    auto& player = *players_[id];
    player.team = Team::B;
    balance_objective("infected", id, player.team);
    // Change the inventory even while dead, before the next owner snapshot.
    set_spawn_loadout(player, id);
    player.health.current = 0;
    player.weapon_sequence = player.last_processed_input;
    forget_visibility(id);
    broadcast_reliable(
        encode(PlayerJoined{id, player.name, player.team, player.is_bot, player.peer}), net);
    send_weapon_status(player, net);
}

void ServerGame::start_party(eng::IServerTransport& net) {
    std::vector<std::uint8_t> roster;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
        if (players_[id])
            roster.push_back(id);
    if (roster.size() < 2)
        return;
    party_started_ = true;
    if (mode() != MatchMode::Infected)
        return;

    // The roster is fixed after the warmup replay boundary. Replay and
    // server both run this code before consuming the first live command.
    const auto first = first_infected(tick_, roster);
    balance_objective("first_infected", first, Team::B);
    for (const auto id : roster) {
        auto& player = *players_[id];
        player.team = id == first ? Team::B : Team::A;
        player.health = {};
        set_spawn_loadout(player, id);
        player.weapon_sequence = player.last_processed_input;
        broadcast_reliable(
            encode(PlayerJoined{id, player.name, player.team, player.is_bot, player.peer}), net);
        send_weapon_status(player, net);
    }
}

void ServerGame::step_party(eng::IServerTransport& net) {
    if (!party_started_)
        return;
    if (mode() == MatchMode::Oitc) {
        // A player waiting for a respawn still counts as a contender.
        std::uint8_t last = kNoPlayer;
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (!players_[id] || !lives_left(players_[id]->stats.deaths))
                continue;
            if (last != kNoPlayer)
                return;
            last = id;
        }
        party_winner_ = last;
        end_match(net);
        return;
    }

    std::array<std::uint16_t, 2> counts{};
    for (const auto& p : players_)
        if (p)
            ++counts[static_cast<std::size_t>(p->team)];
    const bool changed = objectives_.scores != counts;
    objectives_.scores = counts;
    --infection_ticks_;
    if (!counts[0] || !counts[1] || !infection_ticks_) {
        party_winner_ = static_cast<std::uint8_t>(counts[0] ? Team::A : Team::B);
        end_match(net);
        return;
    }
    if (changed)
        broadcast_reliable(encode(match_state()), net);
    if (counts[0] != 1)
        lone_ticks_ = 0;
    for (auto& p : players_)
        if (p && p->team == Team::B)
            p->streak.uav_ticks = counts[0] == 1 ? infection_reveal(lone_ticks_) : 0;
    if (counts[0] == 1)
        ++lone_ticks_;
}

}  // namespace game
