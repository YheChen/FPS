#include "game/server/server_game.h"

#include <cstddef>
#include <cstdint>

#include "game/shared/search.h"

namespace game {

void ServerGame::prepare_search_player(Player& player, bool survived) {
    if (!survived) {
        player.grenades = 0;
        player.wallet.tactical = GrenadeKind::Frag;
        player.wallet.owned = Wallet{}.owned;
        player.loadout.slot = arsenal_.clamp_slot(4);
    }
    player.loadout.owned = player.wallet.owned;
    restrict_loadout(player);
    player.observing = false;
    player.last_command = {};
    player.bot_state = {};
}

void ServerGame::purchase(Player& player, BuyItem item, eng::IServerTransport& net) {
    if (!allowed_purchase(item, rules_) ||
        !buy(player.wallet, item, player.health, player.grenades, player.arsenal))
        return;
    player.loadout.owned = player.wallet.owned;
    if (const auto slot = purchase_slot(item))
        player.loadout.slot = *slot;
    player.weapon_sequence = player.last_processed_input;
    send_weapon_status(player, net);
}

void ServerGame::release_bomb(std::uint8_t player_id) {
    if (round_.carrier == player_id) {
        if (round_.phase == RoundPhase::Live)
            balance_objective("bomb_dropped", player_id, players_[player_id]->team, round_.number);
        round_.carrier = kNoPlayer;
        round_.bomb = players_[player_id]->state.position;
    }
    if (round_.actor == player_id) {
        round_.actor = kNoPlayer;
        round_.progress = 0;
    }
}

void ServerGame::step_search(eng::IServerTransport& net) {
    const auto inputs = hold_inputs();
    const auto before = round_.phase;
    // The buy phase assigns a provisional carrier. Possession begins
    // when the round goes live.
    const auto carrier = before == RoundPhase::Live ? round_.carrier : kNoPlayer;
    advance_round(round_, markers_.sites, contestants(), inputs);
    if (round_.carrier != carrier && round_.phase == RoundPhase::Live) {
        // A teammate can recover a dropped bomb on the same tick.
        if (carrier < kMaxPlayers && players_[carrier])
            balance_objective("bomb_dropped", carrier, players_[carrier]->team, round_.number);
        if (round_.carrier < kMaxPlayers && players_[round_.carrier])
            balance_objective("bomb_taken", round_.carrier, players_[round_.carrier]->team,
                              round_.number);
    }
    if (before == RoundPhase::Result) {
        if (round_.ticks != 0)
            return;
        rally_ = {};
        bomb_spotted_ = false;
        // Reuse the overtime pair numbers before the byte wraps. Scores
        // count every win independently and control when the match ends.
        const auto next = round_.number == 254 ? 2 * objectives_.goal - 1 : round_.number + 1;
        restore_cover();
        set_open_doors(0);
        start_round(round_, static_cast<std::uint8_t>(next), rules_.score_limit);
        if (balance_)
            balance_->first = {};  // Includes reserved seats that missed the round.
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (players_[id])
                respawn_player(id, net);
        }
        broadcast_reliable(encode(match_state()), net);
        return;
    }
    if (before == round_.phase)
        return;
    if (round_.actor < kMaxPlayers && players_[round_.actor] &&
        (round_.phase == RoundPhase::Planted || round_.reason == RoundReason::Defused)) {
        ++players_[round_.actor]->stats.objectives;
        balance_objective(round_.phase == RoundPhase::Planted ? "bomb_planted" : "bomb_defused",
                          round_.actor, players_[round_.actor]->team, round_.number);
        challenge_event(
            round_.actor, net,
            {{round_.phase == RoundPhase::Planted ? Metric::BombPlant : Metric::BombDefuse}});
        highlight_.objective(tick_, round_.actor);
        record_mark(false, round_.actor);
        pay(players_[round_.actor]->wallet, 300);
    }
    if (round_.phase == RoundPhase::Result) {
        balance_objective("round_won", kNoPlayer, round_.winner, round_.number);
        if (round_.reason == RoundReason::Detonated) {
            balance_objective("bomb_detonated", kNoPlayer, round_.winner, round_.number);
            explode_cover(round_.bomb, kGrenadeBlastRadius, kGrenadeDamage);
            broadcast_reliable(
                encode(GrenadeExplodedMsg{next_grenade_id_++, kNoPlayer, round_.bomb}), net);
        }
        grenades_.clear();
        rockets_.clear();
        smoke_.clear();
        strikes_ = {};
        sentries_ = {};
        for (auto& slot : players_) {
            if (slot && !slot->observing) {
                pay_round(slot->wallet, slot->team == round_.winner);
                slot->streak.uav_ticks = 0;
            }
        }
        auto& wins = objectives_.scores[static_cast<std::size_t>(round_.winner)];
        ++wins;
        if (search_finished(objectives_.scores[0], objectives_.scores[1], overtime_,
                            rules_.score_limit)) {
            pause_team_ = kNoPlayer;
            end_match(net);
            return;
        }
        if (pause_team_ != kNoPlayer && !pause_ticks_)
            begin_pause(static_cast<Team>(pause_team_));
    }
    broadcast_reliable(encode(match_state()), net);
}

}  // namespace game
