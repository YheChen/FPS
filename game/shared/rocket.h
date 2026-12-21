#pragma once

#include <algorithm>
#include <cstdint>
#include <span>

#include <glm/glm.hpp>

#include "engine/physics/character_controller.h"
#include "engine/physics/physics_world.h"
#include "game/shared/grenade.h"
#include "game/shared/hitscan.h"
#include "game/shared/penetration.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"

namespace game {

inline constexpr float kRocketRadius = 0.05f;
inline constexpr float kRocketBlastRadius = 4.0f;
inline constexpr std::uint32_t kRocketLifetimeTicks = 4 * 60;

struct RocketState {
    RocketView view{};
    Team team = Team::A;
    std::uint32_t ticks = 0;
    float damage_scale = 1.0f;  // Locked at launch, independent of the shooter's next gun.
};

inline RocketState launch_rocket(std::uint8_t shooter, std::uint32_t input_sequence, Team team,
                                 glm::vec3 eye, glm::vec3 aim) {
    // Start at the eye so the first step also catches a point-blank wall.
    return {{shooter, input_sequence, eye, aim * kRocketSpeed}, team};
}

struct RocketTarget {
    glm::vec3 feet{};
    float radius = eng::CharacterConfig{}.radius;
    float height = eng::CharacterConfig{}.height;

    // Distance to the capsule surface. A direct hit anywhere on the body
    // gets full damage, including a graze of either rounded cap.
    float distance_to(glm::vec3 point) const {
        auto axis = feet;
        axis.y += std::clamp(point.y - feet.y, radius, height - radius);
        return glm::distance(point, axis) - radius;
    }
};

// The caller supplies the current enemy capsules. The server excludes the
// shooter and teammates just as it does for hitscan, without rewinding time.
inline bool step_rocket(RocketState& rocket, const eng::PhysicsWorld& world,
                        std::span<const RocketTarget> targets = {}) {
    auto& view = rocket.view;
    const auto from = view.position;
    const auto wall = step_projectile(view.position, view.velocity, kRocketRadius, world);
    float travel = glm::distance(from, view.position);
    const auto direction = view.velocity / kRocketSpeed;
    bool contact = wall.has_value();
    for (const auto& target : targets) {
        // A player may have moved into the rocket since the previous tick.
        if (target.distance_to(from) <= kRocketRadius) {
            view.position = from;
            contact = true;
            break;
        }
        const auto hit = ray_vertical_capsule(
            from, direction, target.feet - glm::vec3{0, kRocketRadius, 0},
            target.radius + kRocketRadius, target.height + 2.0f * kRocketRadius);
        if (hit && *hit <= travel) {
            travel = *hit;
            view.position = from + direction * travel;
            contact = true;
        }
    }
    ++rocket.ticks;
    return contact || rocket.ticks >= kRocketLifetimeTicks;
}

constexpr float rocket_damage_at(float distance, bool self = false) {
    if (distance > kRocketBlastRadius) {
        return 0.0f;
    }
    const float damage = 100.0f - 70.0f * std::max(0.0f, distance) / kRocketBlastRadius;
    return self ? 0.5f * damage : damage;
}

struct RocketBlast {
    float damage = 0.0f;
    glm::vec3 impulse{};
};

inline RocketBlast rocket_blast(const eng::PhysicsWorld& world, glm::vec3 origin,
                                const PlayerState& victim, bool self) {
    constexpr eng::CharacterConfig capsule{};
    const RocketTarget target{victim.position, capsule.radius,
                              victim.crouching ? capsule.crouch_height : capsule.height};
    const float gap = target.distance_to(origin);
    // A direct contact leaves the rocket centre one radius off the body.
    const float distance = gap <= kRocketRadius + 0.0001f ? 0.0f : gap;
    const auto chest = victim.position + glm::vec3{0, eye_height_for(victim) * 0.6f, 0};
    if (distance > kRocketBlastRadius || !blast_visible(world, origin, chest)) {
        return {};
    }
    const auto delta = chest - origin;
    const float length = glm::length(delta);
    const auto direction = length > 0.0001f ? delta / length : glm::vec3{0, 1, 0};
    // A shot at your feet adds 11 m/s upwards, against 7 for a normal jump.
    // The shooter gets the full push even though they take half damage.
    const float speed = 11.0f * rocket_damage_at(distance) / 100.0f;
    return {rocket_damage_at(distance, self), direction * speed};
}

inline void apply_rocket_impulse(PlayerState& state, glm::vec3 impulse) {
    if (impulse == glm::vec3{}) {
        return;
    }
    state.velocity += impulse;
    // Ground movement would overwrite the vertical launch on the next tick.
    if (state.velocity.y > 0.0f) {
        state.on_ground = false;
    }
    state.sprinting = false;
    state.tech.slide_ticks = 0;
    state.tech.mantle_ticks = 0;
    state.tech.mantle_target = {};
}

}  // namespace game
