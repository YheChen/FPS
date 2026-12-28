#include "game/server/server_game.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

#include <glm/glm.hpp>

#include "game/shared/attachments.h"
#include "game/shared/duel.h"

namespace game {

glm::vec3 ServerGame::pick_spawn(Team team) {
    if (mode() == MatchMode::Duel)
        if (const auto spawn = duel_spawn(team))
            return *spawn;
    const auto occupied = [&](glm::vec3 spawn) {
        for (const auto& p : players_) {
            if (p && p->alive && glm::distance(spawn, p->state.position) < 1.5f)
                return true;
        }
        return false;
    };
    // Small custom maps can run out of free starts. Only then allow
    // sharing a point, retaining the ordinary enemy-distance rule.
    const bool free_start = std::any_of(markers_.spawns.begin(), markers_.spawns.end(),
                                        [&](glm::vec3 spawn) { return !occupied(spawn); });
    // Objective modes use the side's own end of the arena. Prefer an empty
    // spawn near home, then fall back to the ordinary rule on custom maps.
    if (markers_.flags_present.all() &&
        (mode() == MatchMode::Ctf || mode() == MatchMode::Domination ||
         mode() == MatchMode::Search || coop_mode(mode()))) {
        const auto side =
            mode() == MatchMode::Search && round_.attackers == Team::B ? other_team(team) : team;
        const auto home = objectives_.layout.bases[static_cast<std::size_t>(side)];
        const auto away = objectives_.layout.bases[static_cast<std::size_t>(other_team(side))];
        const glm::vec3* choice = nullptr;
        float best_distance = std::numeric_limits<float>::max();
        for (const auto& spawn : markers_.spawns) {
            const float distance = glm::distance(home, spawn);
            if ((free_start && occupied(spawn)) || distance > glm::distance(away, spawn))
                continue;
            if (distance < best_distance) {
                best_distance = distance;
                choice = &spawn;
            }
        }
        if (choice)
            return *choice;
    }
    // Furthest from the nearest LIVING ENEMY. Not "furthest from everyone":
    // spawning next to a teammate is fine and often what you want, and
    // measuring against your own side would scatter a team across the map.
    float best_score = -1.0f;
    const glm::vec3* best = nullptr;
    for (const glm::vec3& candidate : markers_.spawns) {
        if (free_start && occupied(candidate))
            continue;
        float nearest_enemy = std::numeric_limits<float>::max();
        for (const auto& slot : players_) {
            if (!slot || !slot->alive || (!free_for_all(mode()) && slot->team == team)) {
                continue;
            }
            nearest_enemy = std::min(nearest_enemy, glm::distance(candidate, slot->state.position));
        }
        if (nearest_enemy == std::numeric_limits<float>::max()) {
            continue;  // no enemy alive to measure against
        }
        if (nearest_enemy > best_score) {
            best_score = nearest_enemy;
            best = &candidate;
        }
    }
    if (best != nullptr) {
        return *best;
    }
    // Nobody to avoid. Round-robin, which is exactly what every spawn did
    // before teams existed, so a one-team server behaves as it always has.
    for (;;) {
        const auto spawn = markers_.spawns[next_spawn_++ % markers_.spawns.size()];
        if (!free_start || !occupied(spawn))
            return spawn;
    }
}

void ServerGame::mode_join(Player& player, std::uint8_t slot) {
    objectives_.state.rungs[slot] = 0;
    const bool waiting =
        mode() == MatchMode::Zombies && phase_ == MatchPhase::Playing && survival_.wave != 0;
    if (mode() == MatchMode::Zombies)
        reset_zombie_wallet(slot, waiting ? 0u : kZombieStartPoints);
    set_spawn_loadout(player, slot);
    party_join(player);
    if (mode() == MatchMode::Search && phase_ != MatchPhase::Warmup)
        prepare_search_player(player, false);
    // A new arrival watches a teammate until the next round starts.
    if (waiting || (round_mode(mode()) && phase_ != MatchPhase::Warmup &&
                    (round_.phase != RoundPhase::Buy || phase_ != MatchPhase::Playing))) {
        player.observing = true;
        player.alive = false;
        player.health.current = 0.0f;
    }
}

void ServerGame::respawn_player(std::uint8_t player_id, eng::IServerTransport& net) {
    Player& player = *players_[player_id];
    // Carrying the previous life's trail into this one would show a future
    // victim footage from before the killer was even alive.
    if (balance_)
        balance_->first[player_id] = {};
    player.assists = {};
    player.recent_kills = {};
    player.human_streak = 0;
    player.down = {};
    player.life_ticks = 0;
    player.trail.clear();
    player.history = PositionHistory{};
    // A fresh grenade per LIFE, which is the whole of the ammo economy: it is
    // never replenished by time or by pickup, so cooking one is a decision
    // about the only one you have.
    const bool search = mode() == MatchMode::Search && phase_ == MatchPhase::Playing;
    const bool survivor = search && player.alive;
    const auto old_slot = player.loadout.slot;
    const auto armor = player.health.armor;
    player.blind_ticks = 0;
    player.cooking = false;
    player.cook_remaining = 0.0f;
    // A route planned from where the body fell describes a walk from
    // somewhere the bot no longer is.
    player.bot_state.route = BotRoute{};
    player.bot_state.last_seen_id = kNoPlayer;
    player.memory = {};
    player.stride = 0.0f;
    player.alive = false;  // The old life cannot occupy its own spawn.
    const glm::vec3 spawn = pick_spawn(player.team);
    player.state = {};
    player.state.position = spawn;
    player.controller->set_position(spawn);
    player.controller->set_velocity({0.0f, 0.0f, 0.0f});
    player.health = {};
    set_spawn_loadout(player, player_id);
    if (search) {
        if (survivor) {
            player.health.armor = armor;
            player.loadout.slot = old_slot;
        }
        prepare_search_player(player, survivor);
    }
    // A fresh loadout has run no weapon tick at all, so it "includes" every
    // command consumed so far and the client replays only the ones after.
    player.weapon_sequence = player.last_processed_input;
    player.alive = true;
    forget_visibility(player_id);
    if (watchable_)
        observe(encode(PlayerRespawnedMsg{player_id, spawn}));
    // The owner needs its exact spawn for prediction. Enemies still get
    // the life reset, then the new position in their first visible snapshot.
    for (const auto& recipient : players_) {
        if (!recipient || recipient->is_bot)
            continue;
        const bool friendly =
            &*recipient == &player || (!free_for_all(mode()) && recipient->team == player.team);
        net.send(recipient->peer,
                 encode(PlayerRespawnedMsg{player_id, friendly ? spawn : glm::vec3{}}),
                 eng::NetChannel::Reliable, true);
    }
    send_weapon_status(player, net);
}

void ServerGame::restrict_loadout(Player& player) const {
    if (!rules_.grenades) {
        player.grenades = 0;
        player.wallet.tactical = GrenadeKind::Frag;
    }
    auto& loadout = player.loadout;
    const auto weapons = restricted_weapons(loadout.owned, loadout.slot, rules_, arsenal_.size());
    loadout.slot = weapons.slot;
    player.wallet.owned = loadout.owned = weapons.owned;
}

void ServerGame::set_spawn_loadout(Player& player, std::uint8_t id) {
    // Covers both new occupants of a slot and repeat lives. Reconnecting
    // to a reserved life preserves the ongoing exchange.
    clear_exchange(id);
    player.repairing.reset();
    player.repair_ticks = 0;
    player.loadout.zombie_perks = mode() == MatchMode::Zombies ? economy_.perks[id] : 0;
    player.loadout.upgrades = mode() == MatchMode::Zombies ? economy_.upgrades[id] : 0;
    player.state.infected = mode() == MatchMode::Infected && player.team == Team::B;
    const bool fixed = player.state.infected || mode() == MatchMode::Oitc ||
                       mode() == MatchMode::Duel || mode() == MatchMode::GunGame;
    player.active_class = fixed ? PlayerClass{} : player.selected;
    // CTF runners and escorts fight while following routes timed around
    // the stock weapons. Preserve their accuracy, ADS time and hearing
    // across rotations without changing the class a human selected.
    if (player.is_bot && mode() == MatchMode::Ctf) {
        player.active_class.primary_parts = {};
        player.active_class.secondary_parts = {};
    }
    player.arsenal = effective_arsenal(arsenal_, player.active_class);
    const float base_health = player.state.infected ? static_cast<float>(kInfectedHealth) : 100.0f;
    player.health.max = player.health.current =
        base_health * rules_.health_scale +
        (has_zombie_perk(player.loadout.zombie_perks, ZombiePerk::Hull) ? kZombieHullBonus : 0.0f);
    if (player.state.infected || mode() == MatchMode::Oitc) {
        auto& loadout = player.loadout;
        loadout = {};
        reset_loadout(loadout, arsenal_);
        loadout.chamber = mode() == MatchMode::Oitc;
        loadout.owned = loadout.chamber ? kChamberWeapons : kInfectedWeapons;
        loadout.slot = loadout.chamber ? kPistolSlot : kKnifeSlot;
        loadout.weapons[kPistolSlot].ammo = loadout.chamber ? 1 : 0;
        player.wallet.owned = loadout.owned;
        player.wallet.tactical = GrenadeKind::Frag;
        player.grenades = 0;
        player.perk = Perk::None;
        return;
    }
    if (mode() == MatchMode::Duel) {
        auto& loadout = player.loadout;
        loadout = {};
        reset_loadout(loadout, arsenal_);
        const auto weapon = arsenal_.clamp_slot(duel_weapon(round_.number, rules_.weapons));
        loadout.owned = duel_owned(weapon);
        loadout.slot = weapon;
        player.wallet.owned = loadout.owned;
        player.wallet.tactical = GrenadeKind::Frag;
        player.grenades = 0;
        player.perk = Perk::None;
        restrict_loadout(player);
        return;
    }
    if (mode() == MatchMode::GunGame) {
        equip_rung(player.loadout, arsenal_, objectives_.state.rungs[id]);
        player.wallet.owned = player.loadout.owned;
        player.wallet.tactical = GrenadeKind::Frag;
        player.grenades = 0;
        player.perk = Perk::None;
        return;
    }
    reset_loadout(player.loadout, player.arsenal);
    player.perk = player.selected.perk;
    player.loadout.quickdraw = player.perk == Perk::Quickdraw;
    // During live Search rounds the shop supplies every item.
    if (mode() == MatchMode::Search && phase_ != MatchPhase::Warmup)
        return;
    player.wallet.owned =
        static_cast<std::uint8_t>(class_weapons(player.selected) | player.loadout.upgrades);
    player.loadout.owned = player.wallet.owned;
    player.loadout.slot = arsenal_.clamp_slot(player.selected.primary);
    player.wallet.tactical = player.selected.tactical;
    player.grenades = kGrenadesPerLife;
    restrict_loadout(player);
}

}  // namespace game
