#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "game/shared/health.h"
#include "game/shared/player_movement.h"
#include "game/shared/rocket.h"

namespace game {

// Shootable practice dummy. Rendered as a stretched cube, hit-tested as
// the same capsule as a standing player.
struct PracticeTarget {
    glm::vec3 home{0.0f};
    glm::vec3 position{0.0f};
    Health health;
    float respawn_remaining = 0.0f;
    float patrol_radius = 0.0f;
    float patrol_phase = 0.0f;

    bool alive() const { return respawn_remaining <= 0.0f; }
};

// The range has no server. Run the shared flight and blast rules on the
// practice clock, even if the shooter switches away from the launcher.
// As in the rest of practice only dummies lose health.
template <class Blast, class Hit>
void step_practice_rockets(std::vector<RocketState>& rockets, const eng::PhysicsWorld& world,
                           PlayerState& player, std::span<PracticeTarget> targets, Blast blast,
                           Hit hit) {
    if (rockets.empty())
        return;
    std::vector<RocketTarget> bodies;
    bodies.reserve(targets.size());
    for (auto it = rockets.begin(); it != rockets.end();) {
        bodies.clear();
        for (const auto& target : targets) {
            if (target.alive())
                bodies.push_back({target.position});
        }
        if (!step_rocket(*it, world, bodies)) {
            ++it;
            continue;
        }
        const auto position = it->view.position;
        const auto seed = it->view.input_sequence;
        apply_rocket_impulse(player, rocket_blast(world, position, player, true).impulse);
        for (auto& target : targets) {
            if (!target.alive())
                continue;
            const auto splash = rocket_blast(world, position, PlayerState{target.position}, false);
            if (splash.damage > 0.0f)
                hit(target, splash.damage, HitZone::Torso, seed);
        }
        // Only remove cover after resolving the blast against the intact world.
        blast(position, seed);
        it = rockets.erase(it);
    }
}

}  // namespace game
