#include "game/server/server_game.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "engine/core/log.h"
#include "engine/net/byte_buffer.h"
#include "game/shared/rng.h"
#include "game/shared/survival.h"
#include "game/shared/weapon.h"

namespace game {
namespace {
template <class Message>
std::vector<std::uint8_t> reliable_bytes(const Message& message) {
    eng::ByteWriter w;
    write(w, message);
    return {w.data().begin(), w.data().end()};
}
}  // namespace

SurvivalView ServerGame::survival_view(const std::bitset<kMaxPlayers>& visible) const {
    auto view = survival_;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id] || !visible.test(id))
            continue;
        const auto bit = static_cast<std::uint16_t>(1u << id);
        const auto& player = *players_[id];
        if (player.invader && player.invader->boss)
            view.boss_mask |= bit;
        if (player.down.bleed_ticks) {
            view.down_mask |= bit;
            view.bleed_ticks[id] = player.down.bleed_ticks;
            view.revive_ticks[id] = player.down.revive_ticks;
        }
    }
    return view;
}

void ServerGame::start_wave(eng::IServerTransport& net) {
    ++survival_.wave;
    balance_objective("wave_started", kNoPlayer, Team::A, survival_.wave);
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
        if (players_[id] && players_[id]->team == Team::A)
            challenge_event(id, net, {{Metric::SurvivalWave, survival_.wave}});
    survival_.remaining = survival_wave_size(survival_.wave);
    spawned_ = 0;
    next_invader_tick_ = tick_;
    eng::log::info("Survival wave {}: {} enemies", survival_.wave, survival_.remaining);
    broadcast_reliable(reliable_bytes(match_state()), net);
}

bool ServerGame::send_invader(eng::IServerTransport& net) {
    // Reserve reconnect seats, but allow enemies to use the last seat.
    std::uint8_t slot = kNoPlayer;
    std::vector<glm::vec3> allies, enemies;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id]) {
            if (slot == kNoPlayer && !held_[id].saved)
                slot = id;
            continue;
        }
        const auto& player = *players_[id];
        if (player.team == Team::A)
            allies.push_back(player.state.position);
        else
            enemies.push_back(player.state.position);
    }
    if (slot == kNoPlayer || allies.empty())
        return false;
    const auto spawn = survival_spawn(world_, nav_, markers_.spawns, allies, enemies,
                                      hash_combine(survival_.wave, tick_), move_);
    if (!spawn)
        return false;
    auto enemy = survival_enemy(survival_.wave, spawned_);
    if (enemy.weapon >= arsenal_.size())
        enemy.weapon = kRifleSlot;
    Player p;
    p.is_bot = true;
    p.team = Team::B;
    p.invader = enemy;
    p.name = (enemy.boss ? "Boss " : "Raider ") + std::to_string(spawned_ + 1);
    if (enemy.weapon == kPistolSlot || enemy.weapon == kRocketSlot)
        p.selected.secondary = enemy.weapon;
    else
        p.selected.primary = enemy.weapon;
    if (enemy.boss) {
        p.health.armor = kMaxArmor;
        p.selected.perk = Perk::FlakJacket;
    }
    p.state.position = *spawn;
    p.controller = std::make_unique<eng::CharacterController>(world_, *spawn);
    set_spawn_loadout(p, slot);
    if (owns_weapon(p.loadout.owned, enemy.weapon))
        p.loadout.slot = enemy.weapon;
    p.grenades = 0;
    p.wallet.tactical = GrenadeKind::Frag;
    players_[slot] = std::move(p);
    reset_aim(slot, true);
    ++spawned_;
    forget_visibility(slot);
    const auto& bot = *players_[slot];
    broadcast_reliable(reliable_bytes(PlayerJoined{slot, bot.name, Team::B, true}), net);
    return true;
}

void ServerGame::revive(std::uint8_t id, eng::IServerTransport& net) {
    auto& p = *players_[id];
    const auto feet = p.state.position;
    p.down = {};
    p.alive = true;
    p.health = {};
    p.health.max *= rules_.health_scale;
    if (has_zombie_perk(p.loadout.zombie_perks, ZombiePerk::Hull))
        p.health.max += kZombieHullBonus;
    p.health.current = p.health.max * 0.5f;
    clear_exchange(id);
    p.assists = {};
    p.history = {};
    p.trail.clear();
    p.life_ticks = 0;
    p.blind_ticks = 0;
    p.state = {};
    p.state.position = feet;
    p.controller->set_position(feet);
    p.controller->set_velocity({});
    p.weapon_sequence = p.last_processed_input;
    p.bot_state = {};
    p.memory = {};
    forget_visibility(id);
    broadcast_reliable(reliable_bytes(PlayerRespawnedMsg{id, feet}), net);
    send_weapon_status(p, net);
}

void ServerGame::between_waves(eng::IServerTransport& net) {
    balance_objective("wave_cleared", kNoPlayer, Team::A, survival_.wave);
    if (survival_.wave == kMaxSurvivalWave) {
        end_match(net);
        return;
    }
    survival_.break_ticks = kSurvivalBreakTicks;
    grenades_.clear();
    rockets_.clear();
    smoke_.clear();
    strikes_ = {};
    sentries_ = {};
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        // A reconnect after a cleared wave must not restore a corpse.
        if (held_[id].saved) {
            auto& saved = *held_[id].saved;
            saved.down = {};
            saved.cooking = false;
            saved.blind_ticks = 0;
            if (!saved.alive) {
                saved.alive = true;
                saved.health = {};
                saved.state = {};
                saved.state.position = pick_spawn(Team::A);
                set_spawn_loadout(saved, id);
            } else {
                const auto slot = saved.loadout.slot;
                reset_loadout(saved.loadout, saved.arsenal);
                saved.loadout.slot = slot;
                saved.health.current = saved.health.max;
            }
            pay(saved.wallet, 1000);
        }
        if (!players_[id])
            continue;
        auto& p = *players_[id];
        if (!p.alive)
            respawn_player(id, net);
        else {
            // Surviving a wave keeps purchases. Refill ammunition but let
            // the shop supply armour, grenades and extra weapons.
            const auto slot = p.loadout.slot;
            reset_loadout(p.loadout, p.arsenal);
            p.loadout.slot = slot;
            p.health.current = p.health.max;
            p.cooking = false;
            p.blind_ticks = 0;
            send_weapon_status(p, net);
        }
        pay(p.wallet, 1000);
    }
    eng::log::info("Survival wave {} cleared", survival_.wave);
    broadcast_reliable(reliable_bytes(match_state()), net);
}

void ServerGame::step_survival(eng::IServerTransport& net) {
    // Complete combat before reclaiming dead enemies. A blast can affect
    // several slots in the same tick, and may still refer to its owner.
    bool standing = false;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id])
            continue;
        const auto& p = *players_[id];
        if (p.invader && !p.alive) {
            drop_player(id, net);
            --survival_.remaining;
        } else if (p.team == Team::A && p.alive) {
            standing = true;
        }
    }
    if (!standing) {
        if (survival_.wave != 0)
            end_match(net);
        return;
    }
    if (survival_.wave == 0) {
        start_wave(net);
    } else if (survival_.break_ticks) {
        if (--survival_.break_ticks)
            return;
        start_wave(net);
    }

    auto inputs = hold_inputs();
    const auto roster = contestants();
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id] || !players_[id]->down.bleed_ticks || players_[id]->down_tick == tick_)
            continue;
        auto& casualty = *players_[id];
        const auto helper = casualty.down.reviver;
        const auto result = advance_revive(casualty.down, casualty.state.position, roster, inputs);
        if (result == ReviveResult::Revived) {
            if (helper < kMaxPlayers && players_[helper])
                ++players_[helper]->stats.objectives;
            balance_objective("revive", helper, Team::A, survival_.wave);
            revive(id, net);
        }
    }
    if (survival_.remaining == 0) {
        between_waves(net);
        return;
    }
    // Stagger entries to avoid a single synchronized volley. Failed
    // attempts never consume an ordinal, including a full or exposed map.
    if (spawned_ < survival_wave_size(survival_.wave) && tick_ >= next_invader_tick_) {
        next_invader_tick_ = tick_ + (send_invader(net) ? 30u : 12u);
    }
}

}  // namespace game
