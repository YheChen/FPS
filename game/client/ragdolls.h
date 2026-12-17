#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include <glm/glm.hpp>

#include "engine/animation/ragdoll_rig.h"
#include "engine/core/time.h"
#include "engine/physics/physics_world.h"
#include "game/shared/protocol.h"

namespace game {

struct DeathImpact;

class Ragdolls {
public:
    Ragdolls(eng::PhysicsWorld& world, const eng::Skeleton& skeleton)
        : world_(world), skeleton_(skeleton) {}

    void clear();
    void remove(std::uint8_t player);
    void advance(float dt);
    void died(std::uint8_t player);
    bool visible(std::uint8_t player) const;

    // The first call transfers the last animated skin to physics. If the
    // asset or world cannot build it, leave the authored animation in charge.
    bool needs_pose(std::uint8_t player) const;
    bool skin(std::uint8_t player, const DeathImpact& hit, const glm::mat4& model,
              glm::vec3 velocity, std::span<glm::mat4> matrices);

private:
    static constexpr float kLifetime = 10.0f;
    struct Body {
        std::size_t handle;
        eng::RagdollRig rig;
    };

    struct Slot {
        float age = kLifetime;
        bool attempted = false;
        std::optional<Body> body;
    };

    eng::PhysicsWorld& world_;
    const eng::Skeleton& skeleton_;
    eng::FixedTimestep step_{1.0 / 60.0};
    std::array<Slot, kMaxPlayers> slots_{};
};

}  // namespace game
