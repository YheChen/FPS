#pragma once

#include <cstdint>
#include <optional>
#include <span>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "game/shared/grenade.h"
#include "game/shared/protocol.h"

namespace game {

inline constexpr float kPingRange = 80.0f;

struct PingEnemy {
    glm::vec3 feet;
    float radius;
    float height;  // Current stance.
};

struct PingTarget {
    PingKind kind;  // Pickup or Objective.
    glm::vec3 position;
    float radius;  // Aim tolerance around the marker.
};

struct PingHit {
    PingKind kind;
    glm::vec3 position;
};

// The server supplies the current eye and unit view direction, living opponents
// and active markers. A miss in open space produces no ping.
std::optional<PingHit> resolve_ping(const eng::PhysicsWorld& world, glm::vec3 eye,
                                    glm::vec3 direction, std::span<const PingEnemy> enemies,
                                    std::span<const PingTarget> targets,
                                    std::span<const SmokeCloud> smoke, std::uint32_t tick);

}  // namespace game
