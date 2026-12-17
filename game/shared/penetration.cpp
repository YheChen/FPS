#include "game/shared/penetration.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "game/shared/break_collision.h"

namespace game {
namespace {
struct MaterialBudget {
    float thickness;
    float retention;
    std::size_t surfaces;
};
MaterialBudget material_budget(const WeaponConfig& config) {
    if (config.melee)
        return {};
    if (config.name == "sniper")
        return {2.5f, 0.7f, 2};
    if (config.name == "rifle")
        return {1.3f, 0.55f, 1};
    if (config.name == "smg")
        return {0.45f, 0.4f, 1};
    if (config.name == "shotgun")
        return {0.25f, 0.35f, 1};
    return {};
}
}  // namespace

float ShotTrace::multiplier(float hit_distance) const {
    float scale = 1.0f;
    for (std::size_t i = 0; i < count; ++i) {
        if (exits[i] <= hit_distance)
            scale *= retention;
    }
    return scale;
}

ShotTrace trace_shot(const eng::PhysicsWorld& world, glm::vec3 origin, glm::vec3 direction,
                     const WeaponConfig& weapon) {
    ShotTrace result;
    result.distance = weapon.range;
    auto budget = material_budget(weapon);
    result.retention = budget.retention;
    if (budget.surfaces == 0) {
        if (const auto wall = world.raycast(origin, direction, weapon.range)) {
            if (auto id = break_index(wall->material))
                result.pieces[result.piece_count++] = {*id, wall->distance};
            result.distance = wall->distance;
            result.normal = wall->normal;
        }
        return result;
    }
    const auto hits = world.crossings(origin, direction, weapon.range);
    for (std::size_t i = 0; i < hits.size(); ++i) {
        const auto& entry = hits[i];
        if (glm::dot(entry.normal, direction) >= 0.0f)
            continue;
        // A triangle seam can produce the same crossing twice.
        if (i > 0 && hits[i - 1].body == entry.body &&
            std::abs(hits[i - 1].distance - entry.distance) < 0.0001f)
            continue;
        if (auto id = break_index(entry.material))
            result.pieces[result.piece_count++] = {*id, entry.distance};
        std::size_t j = i + 1;
        while (j < hits.size() &&
               (hits[j].body != entry.body || glm::dot(hits[j].normal, direction) <= 0.0f))
            ++j;
        // Open meshes and solids extending past the end of the ray block.
        if (result.count >= budget.surfaces || j == hits.size() ||
            hits[j].distance - entry.distance > budget.thickness) {
            result.distance = entry.distance;
            result.normal = entry.normal;
            break;
        }
        budget.thickness -= hits[j].distance - entry.distance;
        result.exits[result.count++] = hits[j].distance;
    }
    return result;
}

bool blast_visible(const eng::PhysicsWorld& world, glm::vec3 origin, glm::vec3 target) {
    const glm::vec3 delta = target - origin;
    const float length = glm::length(delta);
    return length < 0.001f || !world.raycast(origin, delta / length, length);
}

}  // namespace game
