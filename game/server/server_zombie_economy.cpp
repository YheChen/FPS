#include "game/server/server_game.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include "game/shared/hitscan.h"
#include "game/shared/player_movement.h"
#include "game/shared/weapon.h"
#include "game/shared/zombie_economy.h"

namespace game {
namespace {

constexpr std::uint8_t kRepairTicks = 45;
constexpr std::uint8_t kPaidRepairsPerRound = 10;
constexpr std::uint32_t kRepairPoints = 10;

}  // namespace

void ServerGame::refresh_routes() {
    // Nav blocking starts from permanent geometry. Every rebuild must see
    // both sets of switched boxes, whichever one just changed.
    if (mode() == MatchMode::Zombies)
        block_zombie_routes(nav_, markers_, cover_.broken, economy_.opened);
    else
        nav_.block_breakables(markers_.breakables, cover_.broken);
    invalidate_routes();
}

void ServerGame::invalidate_routes() {
    flow_.unlink();
    for (auto& player : players_)
        if (player && player->is_bot)
            player->bot_state.route = {};
}

void ServerGame::reset_zombie_economy() {
    economy_ = {};
    perk_order_ = {};
    paid_repairs_ = {};
    for (std::size_t i = 0; i < players_.size(); ++i)
        if (players_[i])
            economy_.points[i] = kZombieStartPoints;
    std::fill_n(economy_.boards.begin(), std::min(markers_.windows.size(), economy_.boards.size()),
                kWindowBoards);
    barrier_collision_.apply(world_, 0);
    refresh_routes();
    flow_.prepare(nav_);
}

void ServerGame::reset_zombie_wallet(std::uint8_t id, std::uint32_t points) {
    economy_.points[id] = points;
    economy_.perks[id] = 0;
    economy_.upgrades[id] = 0;
    paid_repairs_[id] = 0;
    perk_order_[id].clear();
}

void ServerGame::lose_latest_perk(std::uint8_t id, eng::IServerTransport& net) {
    auto& order = perk_order_[id];
    if (order.empty())
        return;
    const auto lost = order.back();
    order.pop_back();
    auto& player = *players_[id];
    auto& perks = economy_.perks[id];
    perks = static_cast<std::uint8_t>(perks & ~zombie_perk_bit(lost));
    player.loadout.zombie_perks = perks;
    if (lost == ZombiePerk::Hull)
        player.health.max -= kZombieHullBonus;
    send_weapon_status(player, net);
}

void ServerGame::give_points(std::uint8_t id, std::uint32_t amount) {
    auto& total = economy_.points[id];
    total = std::min(total + amount, kMaxZombiePoints);
}

void ServerGame::step_zombie_traps(eng::IServerTransport& net) {
    // Twelve half-second pulses. Resolve the last pulse before dropping
    // credit. Players take environmental damage even if the buyer is a friend.
    constexpr std::uint16_t interval = 30;
    for (std::size_t i = 0; i < markers_.traps.size(); ++i) {
        auto& trap = economy_.traps[i];
        if (trap.cooldown_ticks)
            --trap.cooldown_ticks;
        if (!trap.active_ticks || --trap.active_ticks % interval != 0)
            continue;

        const auto& box = markers_.traps[i];
        for (std::size_t index = 0; index < zombies_.size(); ++index) {
            const auto& z = zombies_[index];
            if (z && zombie_inside(z->position, box.center, box.size))
                damage_zombie(index, trap.buyer, 150.0f, HitZone::Torso, net);
        }
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            const auto& player = players_[id];
            if (player && player->alive &&
                zombie_inside(player->state.position, box.center, box.size))
                damage_player(id, kNoPlayer, 20.0f, HitZone::Torso, net, KillSource::Zombie);
        }
        if (!trap.active_ticks) {
            trap.buyer = kNoPlayer;
            trap.cooldown_ticks = kZombieTrapCooldownTicks;
        }
    }
}

void ServerGame::zombie_use(std::uint8_t id, bool held, eng::IServerTransport& net) {
    auto& player = *players_[id];
    ZombieTarget target{};
    if (player.alive && held) {
        const auto feet = player.state.position;
        target = zombie_target(markers_, economy_, feet,
                               view_direction(player.view_yaw, player.view_pitch),
                               eye_height_for(player.state));
        // A revive hold may not be consumed if somebody else reaches the
        // casualty first. Recheck the actual target after movement too.
        if (player.is_bot && target.kind != ZombieUse::WallGun && target.kind != ZombieUse::Window)
            target = {};
        if (target.kind != ZombieUse::None && !zombie_sight(world_, feet, target))
            target = {};
    }

    // Leaving a window, changing targets or losing Use to a revive cancels
    // this board. Completed boards and repair credit belong to the run.
    if (target.kind != ZombieUse::Window || player.repairing != target.index) {
        player.repairing.reset();
        player.repair_ticks = 0;
    }
    if (target.kind == ZombieUse::Window) {
        auto& boards = economy_.boards[target.index];
        if (boards >= kWindowBoards) {
            player.repair_ticks = 0;
            return;
        }
        player.repairing = target.index;
        if (++player.repair_ticks >= kRepairTicks) {
            player.repair_ticks = 0;
            ++boards;
            if (paid_repairs_[id] < kPaidRepairsPerRound) {
                ++paid_repairs_[id];
                give_points(id, kRepairPoints);
            }
        }
        return;
    }

    // A held button must never spend twice, including when a target changes.
    if (!player.use_pressed)
        return;
    auto& points = economy_.points[id];
    auto& loadout = player.loadout;
    const auto available = [&](std::uint8_t slot) {
        return slot < arsenal_.size() && owns_weapon(rules_.weapons, slot) &&
               !player.arsenal.at(slot).melee;
    };
    const auto refill_gun = [&](std::uint8_t slot) {
        player.wallet.owned |= static_cast<std::uint8_t>(1u << slot);
        loadout.owned = player.wallet.owned;
        // Keep the draw timer, trigger state and fire cooldown intact.
        auto& weapon = loadout.weapons[slot];
        weapon.ammo = weapon_capacity(player.arsenal.at(slot), owns_weapon(loadout.upgrades, slot));
        weapon.reload_remaining_seconds = 0.0f;
        send_weapon_status(player, net);
    };

    if (target.kind == ZombieUse::Power) {
        economy_.power = true;
    } else if (target.kind == ZombieUse::Trap) {
        auto& trap = economy_.traps[target.index];
        if (!economy_.power || trap.active_ticks || trap.cooldown_ticks ||
            points < kZombieTrapPrice)
            return;
        points -= kZombieTrapPrice;
        trap.active_ticks = kZombieTrapActiveTicks;
        trap.buyer = id;
        balance_objective("trap", id, Team::A, static_cast<std::uint16_t>(target.index));
    } else if (target.kind == ZombieUse::Beacon) {
        call_zombie_exfil(id, net);
    } else if (target.kind == ZombieUse::Perk) {
        auto& order = perk_order_[id];
        auto& perks = economy_.perks[id];
        const auto perk = markers_.perk_machines[target.index].perk;
        const auto price = zombie_perk_price(perk);
        if (!economy_.power || points < price || order.size() >= 4 || has_zombie_perk(perks, perk))
            return;
        points -= price;
        order.push_back(perk);
        perks |= zombie_perk_bit(perk);
        loadout.zombie_perks = perks;
        if (perk == ZombiePerk::Hull) {
            player.health.max += kZombieHullBonus;
            player.health.current += kZombieHullBonus;
        }
        send_weapon_status(player, net);
    } else if (target.kind == ZombieUse::Bench) {
        const auto slot = loadout.slot;
        if (!economy_.power || points < kZombieBenchPrice || !available(slot) ||
            !owns_weapon(loadout.owned, slot) || owns_weapon(loadout.upgrades, slot))
            return;
        points -= kZombieBenchPrice;
        economy_.upgrades[id] |= static_cast<std::uint8_t>(1u << slot);
        loadout.upgrades = economy_.upgrades[id];
        refill_gun(slot);
    } else if (target.kind == ZombieUse::Crate) {
        if (points < kZombieCratePrice)
            return;
        // Offer a new gun while there is one. A complete collection
        // draws from the same pool for a refill, preserving upgrades.
        std::uint8_t allowed = 0;
        for (std::uint8_t slot = 0; slot < kMaxWeapons; ++slot)
            if (available(slot))
                allowed |= static_cast<std::uint8_t>(1u << slot);
        const auto unowned = static_cast<std::uint8_t>(allowed & ~loadout.owned);
        const auto draw = zombie_crate_draw(tick_, id, unowned ? unowned : allowed);
        if (draw == kNoPlayer)
            return;
        points -= kZombieCratePrice;
        refill_gun(draw);
        if (++economy_.crate_uses >= kCrateUses) {
            economy_.crate_uses = 0;
            economy_.crate =
                zombie_crate_move(tick_, id, economy_.crate, markers_.random_crates.size());
        }
    } else if (target.kind == ZombieUse::Barrier) {
        const auto price = markers_.barriers[target.index].price;
        if (points < price)
            return;
        points -= price;
        economy_.opened |= static_cast<std::uint16_t>(1u << target.index);
        barrier_collision_.apply(world_, economy_.opened);
        refresh_routes();
    } else if (target.kind == ZombieUse::WallGun) {
        const auto& gun = markers_.wallguns[target.index];
        if (!available(gun.weapon))
            return;
        const bool refill = owns_weapon(player.wallet.owned, gun.weapon);
        const auto price = refill ? gun.ammo_price : gun.price;
        const auto capacity = weapon_capacity(player.arsenal.at(gun.weapon),
                                              owns_weapon(loadout.upgrades, gun.weapon));
        if (points < price || (refill && loadout.weapons[gun.weapon].ammo >= capacity))
            return;
        points -= price;
        refill_gun(gun.weapon);
    }
}

}  // namespace game
