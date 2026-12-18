#pragma once

#include <cstdint>
#include <random>

#include <glm/glm.hpp>

#include "engine/rendering/decal_pool.h"

namespace eng {
class PhysicsWorld;
}  // namespace eng

namespace game {

class ImpactDecals {
public:
    void shot(const eng::PhysicsWorld& world, glm::vec3 from, glm::vec3 to, bool hit_player);
    void blast(const eng::PhysicsWorld& world, glm::vec3 position);
    void spray(std::uint8_t id, glm::vec3 position, glm::vec3 normal);
    void update(float dt);
    void clear() {
        pool_.clear();
        sprays_.clear();
    }
    const eng::DecalPool& pool() const { return pool_; }
    const eng::DecalPool& sprays() const { return sprays_; }

private:
    void stamp(eng::DecalKind kind, glm::vec3 position, glm::vec3 normal, float diameter);

    eng::DecalPool pool_;
    eng::DecalPool sprays_;
    std::minstd_rand random_;
};

}  // namespace game
