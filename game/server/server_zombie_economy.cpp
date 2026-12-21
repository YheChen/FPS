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
    flow_.unlink();
    for (auto& player : players_)
        if (player && player->is_bot)
            player->bot_state.route = {};
}

void ServerGame::reset_zombie_economy() {
    economy_ = {};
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

void ServerGame::give_points(std::uint8_t id, std::uint32_t amount) {
    auto& total = economy_.points[id];
    total = std::min(total + amount, kMaxZombiePoints);
}

void ServerGame::zombie_use(std::uint8_t id, bool held, eng::IServerTransport& net) {
    auto& player = *players_[id];
    ZombieTarget target{};
    if (player.alive && held) {
        const auto feet = player.state.position;
        target = zombie_target(markers_, economy_, feet,
                               view_direction(player.view_yaw, player.view_pitch),
                               eye_height_for(player.state));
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
    if (target.kind == ZombieUse::Barrier) {
        const auto price = markers_.barriers[target.index].price;
        if (points < price)
            return;
        points -= price;
        economy_.opened |= static_cast<std::uint16_t>(1u << target.index);
        barrier_collision_.apply(world_, economy_.opened);
        refresh_routes();
    } else if (target.kind == ZombieUse::WallGun) {
        const auto& gun = markers_.wallguns[target.index];
        if (gun.weapon >= arsenal_.size() || !owns_weapon(rules_.weapons, gun.weapon))
            return;
        const auto& config = arsenal_.at(gun.weapon);
        const bool refill = owns_weapon(player.wallet.owned, gun.weapon);
        const auto price = refill ? gun.ammo_price : gun.price;
        auto& weapon = player.loadout.weapons[gun.weapon];
        if (points < price || config.melee || (refill && weapon.ammo >= config.magazine_size))
            return;
        points -= price;
        player.wallet.owned |= static_cast<std::uint8_t>(1u << gun.weapon);
        player.loadout.owned = player.wallet.owned;
        // Keep the draw timer, trigger state and fire cooldown intact.
        weapon.ammo = config.magazine_size;
        weapon.reload_remaining_seconds = 0.0f;
        send_weapon_status(player, net);
    }
}

}  // namespace game
