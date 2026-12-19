#include "game/client/impact_decals.h"

#include <cstddef>
#include <cstdint>
#include <numbers>
#include <random>

#include "engine/assets/surface.h"
#include "engine/physics/physics_world.h"
#include "game/shared/break_collision.h"
#include "game/shared/cosmetics.h"

namespace game {
void ImpactDecals::update(float dt) {
    pool_.update(dt);
    sprays_.update(dt);
    random_.discard(1);  // advance with the render clock, independent of shot prediction
}

// Upright, in its own atlas. Rapid gunfire cannot evict a painted mark.
void ImpactDecals::spray(std::uint8_t id, glm::vec3 position, glm::vec3 normal) {
    if (id != 0 && id <= kCosmeticCount)
        sprays_.add_tile(static_cast<std::uint8_t>(id - 1u), position, normal, kSprayDiameter);
}

void ImpactDecals::stamp(eng::DecalKind kind, glm::vec3 position, glm::vec3 normal,
                         float diameter) {
    std::uniform_real_distribution<float> rotation(0.0f, 2.0f * std::numbers::pi_v<float>);
    pool_.add(kind, position, normal, diameter, rotation(random_));
}

void ImpactDecals::shot(const eng::PhysicsWorld& world, glm::vec3 from, glm::vec3 to,
                        bool hit_player) {
    const float distance = glm::distance(from, to);
    if (distance < 0.0001f)
        return;
    const glm::vec3 direction = (to - from) / distance;

    // The endpoint already encodes the server's penetration decision. Cast
    // to that point, including both faces of each piece of cover it crossed.
    // A millimetre of slack catches an endpoint rounded just shy of a wall.
    const float reach = hit_player ? distance : distance + 0.001f;
    float last = -1.0f;
    for (const auto& surface : world.crossings(from, direction, reach)) {
        // Decals have world coordinates and would float after the piece breaks.
        if (break_index(surface.material))
            continue;
        if (surface.distance - last < 0.0001f)
            continue;  // both triangles on a seam
        last = surface.distance;
        const auto kind = surface.material == static_cast<std::uint32_t>(eng::Surface::Metal)
                              ? eng::DecalKind::Metal
                              : eng::DecalKind::Concrete;
        stamp(kind, from + direction * surface.distance, surface.normal, 0.17f);
    }

    if (hit_player) {
        if (const auto wall = world.raycast(to, direction, 2.0f);
            wall && !break_index(wall->material)) {
            stamp(eng::DecalKind::Blood, wall->position, wall->normal, 0.68f);
        }
    }
}

void ImpactDecals::blast(const eng::PhysicsWorld& world, glm::vec3 position) {
    // Airstrikes arrive as five ordinary frag events. Lift the origin just
    // enough to catch a detonation whose centre sits on the ground.
    constexpr glm::vec3 down{0.0f, -1.0f, 0.0f};
    if (const auto ground = world.raycast(position - down * 0.05f, down, 80.0f);
        ground && !break_index(ground->material)) {
        stamp(eng::DecalKind::Scorch, ground->position, ground->normal, 2.8f);
    }
}

}  // namespace game
