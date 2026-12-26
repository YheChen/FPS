#include "game/server/server_game.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>

#include "engine/net/byte_buffer.h"
#include "game/shared/challenges.h"
#include "game/shared/player_movement.h"
#include "game/shared/profile.h"

namespace game {

bool ServerGame::has_profile(std::string_view profile) const {
    return !profile.empty() &&
           std::any_of(players_.begin(), players_.end(),
                       [&](const auto& player) { return player && player->profile == profile; });
}

bool ServerGame::reserved(std::string_view profile) const {
    return !profile.empty() &&
           std::any_of(held_.begin(), held_.end(), [&](const Reservation& entry) {
               return entry.saved && entry.saved->profile == profile;
           });
}

std::size_t ServerGame::reservation_count() const {
    return static_cast<std::size_t>(
        std::count_if(held_.begin(), held_.end(),
                      [](const Reservation& entry) { return entry.saved != nullptr; }));
}

// Apply the same capacity to incoming players and operator-added bots.
// A vote already shown to the room must still be playable at handover.
std::size_t ServerGame::roster_limit() const {
    const auto offered = [&](MatchMode candidate) {
        return phase_ == MatchPhase::Ended &&
               std::ranges::any_of(tally_.choices,
                                   [&](const auto& choice) { return choice.mode == candidate; });
    };
    if (mode() == MatchMode::Duel || offered(MatchMode::Duel))
        return 2;
    if (mode() == MatchMode::Zombies || offered(MatchMode::Zombies))
        return kMaxZombiePlayers;
    // A featured map can disappear at any tick. Retain enough seats for
    // at least one permanent map even when its co-op roster is capped.
    std::size_t limit = offered(MatchMode::Survival) ? kMaxPlayers - 1 : kMaxPlayers;
    if (shared_json_ && operator_maps_ != 0) {
        std::size_t fallback = 0;
        for (std::size_t i = 0; i < operator_maps_; ++i) {
            const auto candidate = rotation_[i].mode;
            std::size_t seats = kMaxPlayers;
            if (candidate == MatchMode::Duel)
                seats = 2;
            else if (candidate == MatchMode::Zombies)
                seats = kMaxZombiePlayers;
            else if (candidate == MatchMode::Survival)
                seats = kMaxPlayers - 1;
            fallback = std::max(fallback, seats);
        }
        limit = std::min(limit, fallback);
    }
    return limit;
}

std::uint8_t ServerGame::next_slot(std::string_view profile) const {
    if (!profile.empty()) {
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
            if (held_[id].saved && held_[id].saved->profile == profile)
                return id;
    }
    if (mode() == MatchMode::Survival) {
        // Even a full squad needs a slot to spawn the next enemy.
        const auto allies = std::count_if(players_.begin(), players_.end(), [](const auto& slot) {
            return slot && slot->team == Team::A;
        });
        if (static_cast<std::size_t>(allies) + reservation_count() >= kMaxPlayers - 1)
            return kNoPlayer;
    }
    if (player_count() + reservation_count() >= roster_limit())
        return kNoPlayer;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
        if (!players_[id] && !held_[id].saved)
            return id;
    return kNoPlayer;
}

void ServerGame::prevent_rejoin(std::uint32_t peer) {
    if (const auto id = find_player_by_peer(peer))
        players_[*id]->allow_resume = false;
}

void ServerGame::expire_reservations() {
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        auto& entry = held_[id];
        if (entry.saved && tick_ - entry.since >= static_cast<std::uint32_t>(60 * kTickRate)) {
            balance_depart(id);
            forfeit(id);
            reset_zombie_wallet(id, 0);
            entry = {};
        }
    }
}

void ServerGame::restore_player(Player& player, Reservation& entry, std::uint8_t id) {
    // Restore gameplay state only. The connection starts with a fresh input
    // sequence, voice budget, visibility history and prediction baseline.
    const auto& saved = *entry.saved;
    // A second disconnect can settle the rating from this cached entrant
    // alone. Use the new connection's moderated name even on a forfeit.
    if (auto& entrant = entrants_[id]; entrant && entrant->id == id)
        entrant->name = player.name;
    player.team = saved.team;
    player.stats = saved.stats;
    player.human_streak = saved.human_streak;
    player.recent_kills = saved.recent_kills;
    player.human_kill = saved.human_kill;
    player.damage_dealt = saved.damage_dealt;
    player.streak = saved.streak;
    player.life_ticks = saved.life_ticks;
    player.wallet = saved.wallet;
    player.selected = saved.selected;
    player.active_class = saved.active_class;
    player.arsenal = saved.arsenal;
    player.perk = saved.perk;
    player.last_class_choice = saved.last_class_choice;
    player.ping_budget = saved.ping_budget;
    player.last_equip = saved.last_equip;
    player.last_spray_attempt = saved.last_spray_attempt;
    player.last_spray = saved.last_spray;
    player.loadout = saved.loadout;
    player.health = saved.health;
    player.hurt_tick = saved.hurt_tick;
    player.alive = saved.alive;
    player.observing = saved.observing;
    player.respawn_remaining = saved.respawn_remaining;
    player.grenades = saved.grenades;
    player.cooking = saved.cooking;
    player.cook_remaining = saved.cook_remaining;
    player.blind_ticks = saved.blind_ticks;
    player.state = saved.state;
    player.view_yaw = saved.view_yaw;
    player.view_pitch = saved.view_pitch;
    if (round_mode(mode()) && round_.number != entry.round) {
        // A missed round cannot be used to enter a live round behind the
        // enemy. Keep the wallet and weapons for the next buy phase.
        player.state = {};
        player.state.position = pick_spawn(player.team);
        player.cooking = false;
        player.health = {};
        player.health.max = player.health.current = 100.0f * rules_.health_scale;
        // A duel's weapon belongs to this round, not to the saved life.
        if (mode() == MatchMode::Duel)
            set_spawn_loadout(player, id);
        player.alive = round_.phase == RoundPhase::Buy;
        player.observing = !player.alive;
        if (!player.alive)
            player.health.current = 0;
    }
    entry = {};
}

ProfileProgressMsg ServerGame::profile_progress(std::uint8_t id, bool level_up) const {
    const auto* record = cosmetic_store_->find_profile(players_[id]->profile);
    if (!record)
        return ProfileProgressMsg{id};
    return {id,
            record->xp,
            level_up,
            record->best_wave,
            rank_tier(record->rating),
            challenge_badge(record->challenges),
            record->equipped,
            record->owned,
            record->best_round};
}

void ServerGame::send_profiles(std::uint8_t newcomer, eng::IServerTransport& net) const {
    if (!cosmetic_store_)
        return;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        const auto& player = players_[id];
        if (!player || player->profile.empty())
            continue;
        eng::ByteWriter writer;
        write(writer, profile_progress(id));
        for (std::uint8_t recipient = 0; recipient < kMaxPlayers; ++recipient) {
            if ((id == newcomer || recipient == newcomer) && players_[recipient] &&
                !players_[recipient]->is_bot)
                net.send(players_[recipient]->peer, writer.data(), eng::NetChannel::Reliable, true);
        }
    }
    send_challenges(newcomer, net);
}

void ServerGame::credit_profiles(eng::IServerTransport& net) {
    if (!stats_)
        return;
    const bool survival = coop_mode(mode());
    const auto wave = mode() == MatchMode::Survival ? match_state().score_a : std::uint16_t{0};
    const auto round = mode() == MatchMode::Zombies ? match_state().score_a : std::uint16_t{0};
    const bool zombies = mode() == MatchMode::Zombies;
    const auto squad =
        zombies ? std::count_if(summary_.rows.begin(), summary_.rows.end(),
                                [&](const MatchRow& row) {
                                    return row.team == Team::A && !players_[row.id]->observing;
                                })
                : 0;
    // A disconnect just before pickup still leaves the player's seat
    // reserved. The others cannot earn a whole-squad pickup without them.
    const bool together =
        squad > 1 && std::popcount(summary_.escaped_mask) == squad &&
        std::none_of(held_.begin(), held_.end(), [](const Reservation& seat) {
            return seat.saved && !seat.saved->observing && seat.saved->team == Team::A;
        });
    for (const auto& row : summary_.rows) {
        const auto& player = *players_[row.id];
        if (player.profile.empty() || (mode() == MatchMode::Oitc && player.observing) ||
            (survival && (player.team != Team::A || player.is_bot || player.observing)))
            continue;
        const bool won =
            zombies ? zombie_escaped(summary_.escaped_mask, row.id)
                    : summary_.winner ==
                          (free_for_all(mode()) ? row.id : static_cast<std::uint8_t>(player.team));
        const bool flawless = won && !row.deaths && player.human_kill;
        challenge_event(row.id, net,
                        {{Metric::Match},
                         {Metric::Win, static_cast<std::uint16_t>(won)},
                         {Metric::FlawlessWin, static_cast<std::uint16_t>(flawless)},
                         {Metric::ZombieEscape, static_cast<std::uint16_t>(zombies && won)},
                         {Metric::ZombieSquadEscape, static_cast<std::uint16_t>(won && together)}});
        const auto* previous = stats_->find_profile(player.profile);
        const auto level = profile_level(previous ? previous->xp : 0u);
        auto objectives = row.objectives;
        if (mode() == MatchMode::GunGame)
            objectives = 0;  // Ladder kills have already earned XP.
        if (mode() == MatchMode::Hardpoint)
            objectives /= 10;  // One objective per ten seconds held.
        // A partial pickup pays the win bonus only to the players on the pad.
        const auto award = mode() == MatchMode::Zombies
                               ? zombies_xp(row.kills, row.objectives, round, won)
                               : profile_xp(row.kills, row.assists, objectives, won, true);
        stats_->record_match(player.name, player.profile, award, wave, round, zombies && won);
        if (const auto* updated = stats_->find_profile(player.profile)) {
            eng::ByteWriter writer;
            write(writer, profile_progress(row.id, profile_level(updated->xp) > level));
            broadcast_reliable({writer.data().begin(), writer.data().end()}, net);
        }
    }
}

}  // namespace game
