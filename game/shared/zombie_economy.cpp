#include "game/shared/zombie_economy.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/assets/surface.h"
#include "game/shared/breakables.h"
#include "game/shared/nav.h"
#include "game/shared/rng.h"
#include "game/shared/weapon.h"

namespace game {

std::uint8_t zombie_crate_draw(std::uint32_t tick, std::uint8_t player, std::uint8_t allowed) {
    // Rifle, SMG, shotgun, sniper, knife, pistol, LMG, launcher. A restricted
    // arsenal removes its weights entirely, so a paid draw never needs retries.
    constexpr std::array<unsigned, kMaxWeapons> weights{3, 3, 5, 4, 0, 1, 7, 6};
    unsigned total = 0;
    for (std::uint8_t slot = 0; slot < weights.size(); ++slot)
        if (owns_weapon(allowed, slot))
            total += weights[slot];
    if (total == 0)
        return kNoPlayer;
    auto ticket = hash_combine(tick, player) % total;
    for (std::uint8_t slot = 0; slot < weights.size(); ++slot) {
        if (!owns_weapon(allowed, slot))
            continue;
        if (ticket < weights[slot])
            return slot;
        ticket -= weights[slot];
    }
    return kNoPlayer;
}

std::uint8_t zombie_crate_move(std::uint32_t tick, std::uint8_t player, std::uint8_t current,
                               std::size_t count) {
    if (count <= 1 || count > 16 || current >= count)
        return 0;
    // Draw from the other N-1 pads with an independent stream.
    const auto slot = hash_combine(hash_combine(tick, player), 0xc4a7eu) % (count - 1);
    return static_cast<std::uint8_t>(slot >= current ? slot + 1 : slot);
}

ZombieTarget zombie_target(const MapMarkers& map, const ZombieEconomy& economy, glm::vec3 feet,
                           glm::vec3 forward, float eye_height) {
    ZombieTarget result;
    const float length = glm::length(forward);
    if (!(length > 0.0f) || !std::isfinite(length))
        return result;
    forward /= length;
    const glm::vec3 eye = feet + glm::vec3{0, eye_height, 0};
    float nearest = 2.5f;
    const auto consider = [&](ZombieUse kind, std::size_t index, glm::vec3 point) {
        const glm::vec3 offset = point - eye;
        const float distance = glm::length(offset);
        if (!(distance > 0.001f && distance <= nearest) ||
            glm::dot(forward, offset) < 0.65f * distance)
            return;
        if (distance == nearest && result.kind != ZombieUse::None)
            return;  // stable tie by type, then marker order
        nearest = distance;
        result = {kind, index, point, eye_height};
    };
    for (std::size_t i = 0; i < map.wallguns.size(); ++i) {
        const auto& gun = map.wallguns[i];
        if (glm::dot(eye - gun.position, gun.inward) > 0.0f)
            consider(ZombieUse::WallGun, i, gun.position);
    }
    for (std::size_t i = 0; i < std::min<std::size_t>(16, map.barriers.size()); ++i) {
        if (economy.opened & (1u << i))
            continue;
        const auto& box = map.barriers[i];
        const auto half = box.size * 0.5f;
        consider(ZombieUse::Barrier, i, glm::clamp(eye, box.center - half, box.center + half));
    }
    for (std::size_t i = 0; i < std::min(economy.boards.size(), map.windows.size()); ++i) {
        const auto& window = map.windows[i];
        if (economy.boards[i] < kWindowBoards &&
            glm::dot(eye - window.position, window.inward) > 0.0f)
            consider(ZombieUse::Window, i, window.position + glm::vec3{0, 1.3f, 0});
    }
    if (map.power && !economy.power)
        consider(ZombieUse::Power, 0, *map.power);
    if (map.bench)
        consider(ZombieUse::Bench, 0, *map.bench);
    for (std::size_t i = 0; i < map.perk_machines.size(); ++i)
        consider(ZombieUse::Perk, i, map.perk_machines[i].position);
    if (economy.crate < map.random_crates.size())
        consider(ZombieUse::Crate, economy.crate, map.random_crates[economy.crate]);
    for (std::size_t i = 0; i < std::min(economy.traps.size(), map.traps.size()); ++i)
        consider(ZombieUse::Trap, i, map.traps[i].lever);
    if (map.beacon && map.exfil)
        consider(ZombieUse::Beacon, 0, *map.beacon);
    return result;
}

bool zombie_sight(const eng::PhysicsWorld& world, glm::vec3 feet, const ZombieTarget& target) {
    if (target.kind == ZombieUse::None)
        return false;
    const auto eye = feet + glm::vec3{0, target.eye_height, 0};
    const auto delta = target.point - eye;
    const float distance = glm::length(delta);
    // Allow the face of the target itself. A nearer wall blocks interaction.
    return distance <= 0.02f || !world.raycast(eye, delta / distance, distance - 0.02f);
}

void ZombieBarrierCollision::install(eng::PhysicsWorld& world, const MapMarkers& map) {
    opened_ = 0;
    count_ = std::min(map.barriers.size(), bodies_.size());
    for (std::size_t i = 0; i < count_; ++i) {
        const auto& box = map.barriers[i];
        bodies_[i] = world.add_static_box(box.center, box.size * 0.5f, glm::quat{1, 0, 0, 0},
                                          static_cast<std::uint32_t>(eng::Surface::Metal));
    }
}

void ZombieBarrierCollision::apply(eng::PhysicsWorld& world, std::uint16_t opened) {
    const auto changed = static_cast<unsigned>(opened ^ opened_);
    for (std::size_t i = 0; i < count_; ++i) {
        const auto bit = 1u << i;
        if (changed & bit)
            world.set_static_box_enabled(bodies_[i], (opened & bit) == 0);
    }
    opened_ = opened;
}

void block_zombie_routes(NavGrid& grid, const MapMarkers& map, std::uint64_t broken,
                         std::uint16_t opened) {
    std::array<Breakable, 16> closed{};
    std::size_t count = 0;
    for (std::size_t i = 0; i < std::min(closed.size(), map.barriers.size()); ++i) {
        if ((opened & (1u << i)) == 0) {
            const auto& box = map.barriers[i];
            closed[count++] = {BreakKind::Crate, box.center, box.size};
        }
    }
    grid.block_breakables(map.breakables, broken, std::span{closed}.first(count));
}

}  // namespace game
