#pragma once

#include <optional>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "game/client/tutorial.h"
#include "game/shared/grenade.h"
#include "game/shared/hitscan.h"
#include "game/shared/player_movement.h"
#include "game/shared/weapon.h"

namespace game {

// The generated Arena01 platform faces its 1.2 m south cover and site B.
// Starting on top leaves room for a running jump and a slide on the approach.
inline constexpr glm::vec3 kTutorialStart{0.0f, 1.55f, 0.0f};

// The range has no authoritative server. Use the game's throw velocity,
// fuse and bounce simulation. Holding too long costs a throw, then the
// player can try again. Only a released frag satisfies the lesson.
struct TrainingFrag {
    std::optional<GrenadeState> grenade;
    bool held = false;

    template <class Burst>
    bool step(const Tutorial& tutorial, const PlayerState& player, const InputCommand& command,
              const eng::PhysicsWorld& world, Burst burst) {
        const bool pulling = wants_grenade(command);
        if (tutorial.lesson == Lesson::Frag && pulling && !held && !grenade)
            grenade.emplace();
        held = pulling;
        if (!grenade)
            return false;
        auto& g = *grenade;
        bool thrown = false;
        if (g.in_hand) {
            g.position = player.position + glm::vec3{0, eye_height_for(player), 0};
            if (!pulling) {
                g.position += view_direction(command.yaw, command.pitch) * kGrenadeThrowOffset;
                g.velocity = grenade_throw_velocity(command.yaw, command.pitch, player.velocity);
                g.in_hand = false;
                thrown = true;
            }
        }
        if (!g.in_hand)
            step_grenade_flight(g, world);
        g.fuse_remaining -= kTickSeconds;
        if (g.fuse_remaining <= 0.0f) {
            burst(g.position, command.sequence);
            grenade.reset();
        }
        return thrown;
    }
};
}  // namespace game
