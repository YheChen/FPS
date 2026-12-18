#pragma once

#include <array>
#include <cstddef>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "game/shared/weapon.h"

namespace game {

// Trace the map once per pellet. Player and rewound capsule tests then
// use only the crossings ahead of their impact.
struct ShotTrace {
    float distance = 0;
    glm::vec3 normal{0.0f};
    std::array<float, 2> exits{};
    std::size_t count = 0;
    float retention = 1.0f;
    // At most two surfaces can be penetrated, then one stops the ray.
    struct CoverHit {
        std::size_t id;
        float distance;
    };
    std::array<CoverHit, 3> pieces{};
    std::size_t piece_count = 0;
    float multiplier(float hit_distance) const;
};

ShotTrace trace_shot(const eng::PhysicsWorld& world, glm::vec3 origin, glm::vec3 direction,
                     const WeaponConfig& weapon);
bool blast_visible(const eng::PhysicsWorld& world, glm::vec3 origin, glm::vec3 target);

}  // namespace game
