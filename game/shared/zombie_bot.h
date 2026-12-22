#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>

#include <glm/glm.hpp>

#include "game/shared/bot.h"
#include "game/shared/hitscan.h"
#include "game/shared/input_command.h"
#include "game/shared/map_markers.h"
#include "game/shared/nav.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/rng.h"
#include "game/shared/weapon.h"
#include "game/shared/zombie_economy.h"
#include "game/shared/zombies.h"

namespace game {

// Compare the middle and four inset corners. Face the horde from a
// walkable part of the pad away from the nearest active window, where
// killing an emerging bloater is less likely to catch the whole squad.
inline glm::vec3 zombie_landing_goal(const ZombieZone& zone, const MapMarkers& map,
                                     const NavGrid& nav, std::uint16_t opened) {
    const auto floor = zone.center - glm::vec3{0, zone.size.y * 0.5f, 0};
    const auto distance = [&](glm::vec3 point) {
        float closest = 9.0f;
        for (const auto& window : map.windows) {
            if (window.area > 16 || (window.area && !(opened & (1u << (window.area - 1u)))))
                continue;
            closest =
                std::min(closest, glm::distance(point, window.position + 1.25f * window.inward));
        }
        return closest;
    };
    const auto middle = nav.cell_of(floor);
    auto goal = floor;
    float best = middle && nav.walkable(*middle) ? distance(goal) : -1.0f;
    for (float dx : {-1.0f, 1.0f}) {
        for (float dz : {-1.0f, 1.0f}) {
            const auto candidate = floor + glm::vec3{dx, 0, dz} * zone.size / 3.0f;
            const auto cell = nav.cell_of(candidate);
            if (!cell || !nav.walkable(*cell) ||
                !zombie_inside(nav.center_of(*cell), zone.center, zone.size))
                continue;
            const float clearance = distance(candidate);
            if (clearance > best) {
                best = clearance;
                goal = candidate;
            }
        }
    }
    return goal;
}

// A low score wins. Protect the nearest human too. A spitter already
// winding up can be a bigger danger than a walker a few metres closer.
inline float zombie_threat(const Zombie& enemy, float distance, float to_human) {
    const bool attacking =
        enemy.state == ZombieState::WindUp || enemy.state == ZombieState::Charging;
    const bool fast = enemy.kind == ZombieKind::Runner || enemy.kind == ZombieKind::Bloater;
    const float range = std::min(distance, to_human + 1.0f);
    if (attacking)
        return range * 0.4f;
    if (fast || enemy.kind == ZombieKind::Spitter)
        return range * 0.7f;
    return range;
}

// Prefer sustained fire. A second long gun is a useful upgrade over
// the pistol when the main gun runs dry in an active fight.
inline constexpr std::array kHordeGuns{kLmgSlot,     kRifleSlot,  kSmgSlot,
                                       kShotgunSlot, kSniperSlot, kPistolSlot};

inline std::uint8_t zombie_bot_weapon(const Loadout& loadout, bool fighting) {
    auto best = loadout.slot;
    bool found = false;
    for (const auto slot : kHordeGuns) {
        if (!owns_weapon(loadout.owned, slot))
            continue;
        if (!found) {
            best = slot;
            found = true;
        }
        if (!fighting || loadout.weapons[slot].ammo > 0)
            return slot;
    }
    // All empty. Finish the best gun's reload instead of swapping forever.
    return best;
}

inline bool zombie_bot_wants_gun(const WallGun& gun, const Loadout& loadout, const Arsenal& arsenal,
                                 std::uint8_t allowed, std::uint32_t points) {
    if (gun.weapon >= arsenal.size() || !owns_weapon(allowed, gun.weapon))
        return false;
    if (owns_weapon(loadout.owned, gun.weapon)) {
        const auto& config = arsenal.at(gun.weapon);
        return !config.melee && !config.rocket && points >= gun.ammo_price &&
               loadout.weapons[gun.weapon].ammo <= config.magazine_size / 3;
    }
    if (points < gun.price)
        return false;
    unsigned better = 0;
    for (const auto slot : kHordeGuns) {
        if (slot == gun.weapon)
            return better < 2;
        if (owns_weapon(loadout.owned, slot))
            ++better;
    }
    return false;
}

// Recompute this when a new zombie approaches either end of a rescue.
// A fall on the floor above, or a creature still outside at a window,
// should not prevent a revive inside.
inline bool zombie_blocks_revive(const Zombie& enemy, glm::vec3 helper, glm::vec3 casualty) {
    if (enemy.state == ZombieState::Dying || (enemy.window && enemy.state != ZombieState::Climb))
        return false;
    const auto close = [&](glm::vec3 feet) {
        return std::abs(enemy.position.y - feet.y) < 2.0f &&
               glm::distance(enemy.position, feet) < 5.0f;
    };
    return close(helper) || close(casualty);
}

inline bool aim_zombie_bot(InputCommand& command, const BotConfig& config, const Loadout& loadout,
                           glm::vec3 target, std::uint32_t tick, std::uint8_t id) {
    // Cooperators need to turn through a full crowd quickly. Limit the
    // turn and keep the selected skill's sway, scaled for head-sized marks.
    const float max_turn = std::max(0.0f, config.turn_speed) * 4.0f * kTickSeconds;
    const float error = config.aim_error_radians * 0.10f;
    const float phase = hash_float01(hash_combine(tick / 15u, id)) * 2.0f - 1.0f;
    const auto kick = command.weapon_slot == kSniperSlot ? 0.0f : 1.0f;
    const auto yaw = std::atan2(target.x, -target.z) - kick * loadout.recoil.yaw + error * phase;
    const auto pitch =
        std::atan2(target.y, std::hypot(target.x, target.z)) - kick * loadout.recoil.pitch;
    const float turn = shortest_angle_delta(command.yaw, yaw);
    command.yaw += std::clamp(turn, -max_turn, max_turn);
    command.yaw = std::remainder(command.yaw, glm::radians(360.0f));
    command.pitch = std::clamp(pitch, -glm::radians(89.0f), glm::radians(89.0f));
    return std::abs(turn) <= max_turn + 0.01f;
}

// Try the intended direction first, then either flank. Without this a
// survivor backing up from an attacker can spend a whole fight in a corner.
inline void evade_zombie(InputCommand& cmd, const NavGrid& nav, glm::vec3 feet, glm::vec3 danger,
                         glm::vec3 anchor, std::uint32_t tick, std::uint8_t id) {
    const float sign = (hash_combine(tick / 54u, id) & 1u) ? 1.0f : -1.0f;
    const glm::vec2 delta{feet.x - danger.x, feet.z - danger.z};
    const float gap = glm::length(delta);
    const auto away = gap > 0.01f ? delta / gap : glm::vec2{sign, 0.0f};
    const auto across = glm::vec2{-away.y, away.x} * sign;
    const glm::vec2 rally{anchor.x - feet.x, anchor.z - feet.z};
    auto wish = across;
    if (gap < 4.0f)
        wish += away * 1.7f;
    else if (glm::length(rally) > 3.0f)
        wish += glm::normalize(rally) * 1.4f;
    const auto cell = nav.cell_of(feet);
    for (const auto candidate : std::array{wish, across, -across, away, -away}) {
        const auto direction = glm::normalize(candidate);
        if (cell && nav.walkable(*cell)) {
            const auto to = nav.cell_of(feet + glm::vec3{direction.x, 0, direction.y} * 1.2f);
            if (!to || !nav.walkable(*to) || !straight_walk_clear(nav, *cell, *to))
                continue;
        }
        press_toward(cmd, direction, cmd.yaw);
        return;
    }
}

}  // namespace game
