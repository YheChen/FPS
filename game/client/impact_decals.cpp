#include "game/client/impact_decals.h"

#include <cstddef>
#include <cstdint>
#include <numbers>
#include <random>

#include "engine/assets/gltf_loader.h"
#include "engine/physics/physics_world.h"

namespace game {
namespace {
constexpr std::uint32_t kMetal = 1;
}  // namespace

std::uint32_t impact_material(const eng::GltfModel& map, const eng::GltfPrimitive& primitive) {
    if (primitive.material < 0)
        return 0;
    const auto& material = map.materials[static_cast<std::size_t>(primitive.material)];
    // gen_arena.py uses the metal texture on pillars and crates, with the
    // same zero metallic factor as the rest of the arena.
    return material.name == "mat_pillar" || material.metallic >= 0.5f ? kMetal : 0;
}

void ImpactDecals::update(float dt) {
    pool_.update(dt);
    random_.discard(1);  // advance with the render clock, independent of shot prediction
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
        if (surface.distance - last < 0.0001f)
            continue;  // both triangles on a seam
        last = surface.distance;
        const auto kind =
            surface.material == kMetal ? eng::DecalKind::Metal : eng::DecalKind::Concrete;
        stamp(kind, from + direction * surface.distance, surface.normal, 0.17f);
    }

    if (hit_player) {
        if (const auto wall = world.raycast(to, direction, 2.0f)) {
            stamp(eng::DecalKind::Blood, wall->position, wall->normal, 0.68f);
        }
    }
}

void ImpactDecals::blast(const eng::PhysicsWorld& world, glm::vec3 position) {
    // Airstrikes arrive as five ordinary frag events. Lift the origin just
    // enough to catch a detonation whose centre sits on the ground.
    constexpr glm::vec3 down{0.0f, -1.0f, 0.0f};
    if (const auto ground = world.raycast(position - down * 0.05f, down, 80.0f)) {
        stamp(eng::DecalKind::Scorch, ground->position, ground->normal, 2.8f);
    }
}

}  // namespace game
