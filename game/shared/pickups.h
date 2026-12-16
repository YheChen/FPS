#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>

#include <glm/glm.hpp>

#include "game/shared/health.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

enum class PickupKind : std::uint8_t { SmallHealth, LargeHealth, Armor, Ammo };

struct PickupSpawn {
    PickupKind kind;
    glm::vec3 position;  // feet on the walkable surface
    std::uint16_t respawn_ticks;
};

// Index is the wire identity. Each side has one of each, mirrored around
// the arena centre, with the second arena's armor up on the galleries.
inline std::array<PickupSpawn, kPickupCount> pickup_layout(std::string_view map) {
    constexpr std::uint16_t armor = 20 * 60;
    constexpr std::uint16_t small = 10 * 60;
    constexpr std::uint16_t large = 20 * 60;
    constexpr std::uint16_t ammo = 12 * 60;
    if (map.ends_with("arena02.glb")) {
        return {{{PickupKind::Armor, {-17, 1.5f, 6}, armor},
                 {PickupKind::Armor, {17, 1.5f, -6}, armor},
                 {PickupKind::SmallHealth, {-16, 0, -12}, small},
                 {PickupKind::SmallHealth, {16, 0, 12}, small},
                 {PickupKind::LargeHealth, {-6, 0, 11}, large},
                 {PickupKind::LargeHealth, {6, 0, -11}, large},
                 {PickupKind::Ammo, {-7, 0, -4}, ammo},
                 {PickupKind::Ammo, {7, 0, 4}, ammo}}};
    }
    return {{{PickupKind::Armor, {-12, 0, -6}, armor},
             {PickupKind::Armor, {12, 0, 6}, armor},
             {PickupKind::SmallHealth, {-14, 0, 8}, small},
             {PickupKind::SmallHealth, {14, 0, -8}, small},
             {PickupKind::LargeHealth, {-5, 0, -12}, large},
             {PickupKind::LargeHealth, {5, 0, 12}, large},
             {PickupKind::Ammo, {-7, 0, 4}, ammo},
             {PickupKind::Ammo, {7, 0, -4}, ammo}}};
}

// Only a successful collection starts a respawn timer. A full player can
// walk across the item and leave it for a teammate on the same tick.
inline bool collect_pickup(PickupKind kind, Health& health, Loadout& loadout,
                           const Arsenal& arsenal) {
    if (!health.alive()) {
        return false;
    }
    switch (kind) {
        case PickupKind::SmallHealth:
        case PickupKind::LargeHealth:
            if (health.current >= health.max) {
                return false;
            }
            health.current = std::min(
                health.max, health.current + (kind == PickupKind::SmallHealth ? 25.0f : 50.0f));
            return true;
        case PickupKind::Armor:
            if (health.armor >= kMaxArmor) {
                return false;
            }
            health.armor = std::min(kMaxArmor, health.armor + 50.0f);
            return true;
        case PickupKind::Ammo: {
            bool filled = false;
            for (std::size_t i = 0; i < std::min(arsenal.size(), kMaxWeapons); ++i) {
                const auto& config = arsenal.weapons[i];
                auto& weapon = loadout.weapons[i];
                if (!config.melee && weapon.ammo < config.magazine_size) {
                    weapon.ammo = config.magazine_size;
                    weapon.reload_remaining_seconds = 0.0f;
                    filled = true;
                }
            }
            return filled;
        }
    }
    return false;
}

// Route to a useful supply only when the bot needs it. Map order breaks
// distance ties, and the zero timer is the same availability the HUD sees.
inline std::optional<glm::vec3> pickup_goal(glm::vec3 position, const Health& health,
                                            const Loadout& loadout, const Arsenal& arsenal,
                                            const std::array<PickupSpawn, kPickupCount>& spawns,
                                            const std::array<std::uint16_t, kPickupCount>& timers) {
    if (!health.alive()) {
        return std::nullopt;
    }
    const bool hurt = health.current <= 0.75f * health.max;
    const auto slot = loadout.slot;
    const bool low_ammo = slot < kMaxWeapons && slot < arsenal.size() && !arsenal.at(slot).melee &&
                          loadout.weapons[slot].ammo <= arsenal.at(slot).magazine_size / 4;
    std::optional<glm::vec3> goal;
    float nearest = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < spawns.size(); ++i) {
        const auto& spawn = spawns[i];
        if (timers[i] != 0 || (spawn.kind == PickupKind::Ammo ? !low_ammo : !hurt) ||
            (spawn.kind == PickupKind::Armor && health.armor >= kMaxArmor)) {
            continue;
        }
        const float distance = glm::distance(position, spawn.position);
        if (distance < nearest) {
            nearest = distance;
            goal = spawn.position;
        }
    }
    return goal;
}

}  // namespace game
