#pragma once

#include <cstdint>
#include <span>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "engine/platform/input.h"
#include "game/client/settings.h"
#include "game/shared/grenade.h"
#include "game/shared/input_command.h"

namespace game {

// Both deadzones are radial widths. Direction stays unchanged even on diagonals.
glm::vec2 stick_response(glm::vec2 stick, float inner, float outer, float exponent);

// Yaw and pitch, in radians. Only live enemy chests belong in the candidate list.
// The client checks current cover even for enemies replicated due to sound or radar.
glm::vec2 assist_look(bool controller, bool aiming, glm::vec2 view, glm::vec2 delta, float dt,
                      glm::vec3 eye, std::span<const glm::vec3> enemy_chests,
                      const eng::PhysicsWorld& world, std::span<const SmokeCloud> smoke,
                      std::uint32_t tick);

class GamepadInput {
public:
    // Sample once per rendered frame. Consume edges on the first fixed tick.
    void update(const eng::InputState& input, const Settings& settings, float dt);
    void apply(InputCommand& command);

    glm::vec2 look{};  // yaw, pitch delta in radians for this frame
    bool active = false;
    bool cycle = false;
    bool aim = false;
    bool fire = false;

private:
    InputCommand held_;
    InputCommand pending_;
    float interact_seconds_ = 0.0f;
    bool interacting_ = false;
};

}  // namespace game
