#pragma once

#include <cstdint>
#include <random>

#include <glm/glm.hpp>

#include "engine/rendering/decal_pool.h"

namespace eng {
struct GltfModel;
struct GltfPrimitive;
class PhysicsWorld;
}  // namespace eng

namespace game {

// Surface tag for the client's static collision mesh.
std::uint32_t impact_material(const eng::GltfModel& map, const eng::GltfPrimitive& primitive);

class ImpactDecals {
public:
    void shot(const eng::PhysicsWorld& world, glm::vec3 from, glm::vec3 to, bool hit_player);
    void blast(const eng::PhysicsWorld& world, glm::vec3 position);
    void update(float dt);
    void clear() { pool_.clear(); }
    const eng::DecalPool& pool() const { return pool_; }

private:
    void stamp(eng::DecalKind kind, glm::vec3 position, glm::vec3 normal, float diameter);

    eng::DecalPool pool_;
    std::minstd_rand random_;
};

}  // namespace game
