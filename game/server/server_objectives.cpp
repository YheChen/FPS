#include "game/server/server_game.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace game {

Contestants ServerGame::contestants() const {
    Contestants active{};
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (players_[id]) {
            const auto& p = *players_[id];
            active[id] = {p.team, p.state.position, p.alive};
        }
    }
    return active;
}

void ServerGame::ladder_kill(std::uint8_t killer, std::uint8_t victim, std::uint8_t weapon,
                             eng::IServerTransport& net) {
    if (gun_winner_ != kNoPlayer)
        return;

    auto& rungs = objectives_.state.rungs;
    const auto before = rungs[killer];
    const auto previous = rungs[victim];
    // Use the weapon on the shot, even for a delayed blast or a second
    // victim of the same shotgun spread.
    if (gun_game_kill(rungs[killer], rungs[victim], weapon))
        gun_winner_ = killer;
    const auto change = [&](std::uint8_t id, ObjectiveKind kind) {
        auto& player = *players_[id];
        // Changing rungs does not start a fresh life or reset health.
        equip_rung(player.loadout, arsenal_, rungs[id]);
        player.wallet.owned = player.loadout.owned;
        player.weapon_sequence = player.last_processed_input;
        send_weapon_status(player, net);
        const ObjectiveEventMsg event{kind, rungs[id], id, player.team};
        balance_objective(event);
        broadcast_reliable(encode(event), net);
    };
    if (before != rungs[killer])
        change(killer, ObjectiveKind::Promoted);
    if (previous != rungs[victim])
        change(victim, ObjectiveKind::Demoted);
}

void ServerGame::step_objectives(eng::IServerTransport& net) {
    if (rules_.score_limit && (mode() == MatchMode::Tdm || mode() == MatchMode::Ffa)) {
        // Resolve all damage for this tick before declaring the winner, even
        // when a single blast credits several kills.
        const bool won = mode() == MatchMode::Tdm
                             ? std::max(team_kills_[0], team_kills_[1]) >= rules_.score_limit
                             : std::any_of(players_.begin(), players_.end(), [&](const auto& slot) {
                                   return slot && slot->stats.kills >= rules_.score_limit;
                               });
        if (won)
            end_match(net);
        return;
    }
    if (mode() == MatchMode::GunGame && gun_winner_ != kNoPlayer) {
        end_match(net);
        return;
    }
    if (mode() != MatchMode::Ctf && mode() != MatchMode::Domination &&
        mode() != MatchMode::Hardpoint && mode() != MatchMode::KillConfirmed)
        return;

    const auto active = contestants();
    const auto previous = objectives_.scores;
    const auto hill = objectives_.state.hill;
    for (const auto& event : objectives_.advance(active)) {
        balance_objective(event);
        if (event.player < kMaxPlayers && players_[event.player] &&
            (event.kind == ObjectiveKind::Captured || event.kind == ObjectiveKind::Returned ||
             event.kind == ObjectiveKind::PointCaptured || event.kind == ObjectiveKind::Confirmed ||
             event.kind == ObjectiveKind::Denied)) {
            ++players_[event.player]->stats.objectives;
            if (event.kind == ObjectiveKind::Captured)
                challenge_event(event.player, net, {{Metric::FlagCapture}});
            else if (event.kind == ObjectiveKind::Returned)
                challenge_event(event.player, net, {{Metric::FlagReturn}});
            else if (event.kind == ObjectiveKind::PointCaptured)
                challenge_event(event.player, net, {{Metric::PointCapture}});
            else if (event.kind == ObjectiveKind::Confirmed)
                challenge_event(event.player, net, {{Metric::TagConfirm}});
            if (event.kind == ObjectiveKind::Captured || event.kind == ObjectiveKind::Confirmed)
                highlight_.objective(tick_, event.player);
        }
        broadcast_reliable(encode(event), net);
    }
    if (mode() == MatchMode::Hardpoint || mode() == MatchMode::Domination) {
        for (std::size_t side = 0; side < previous.size(); ++side)
            if (objectives_.scores[side] != previous[side])
                balance_objective("points", kNoPlayer, static_cast<Team>(side),
                                  objectives_.scores[side]);
    }
    // Rotation and a point can coincide. Credit the occupants of the
    // scoring hill, even when the snapshot now shows the next one.
    if (mode() == MatchMode::Hardpoint && previous != objectives_.scores) {
        for (std::size_t id = 0; id < active.size(); ++id) {
            const auto team = static_cast<std::size_t>(active[id].team);
            if (active[id].alive && previous[team] != objectives_.scores[team] &&
                in_zone(active[id].position, hill))
                ++players_[id]->stats.objectives;
        }
    }
    if (objectives_.won())
        end_match(net);
    else if (previous != objectives_.scores)
        broadcast_reliable(encode(match_state()), net);
}

}  // namespace game
