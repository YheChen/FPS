#pragma once

#include <glm/glm.hpp>

#include "game/shared/input_command.h"
#include "game/shared/player_movement.h"

namespace game {

// A blocked stride against a wall still interrupts a stationary hold.
inline bool moving_for_interaction(const PlayerState& state, const InputCommand& command) {
    return !state.on_ground || glm::length(glm::vec2{state.velocity.x, state.velocity.z}) > 0.1f ||
           has_button(command, Button::Forward) || has_button(command, Button::Back) ||
           has_button(command, Button::Left) || has_button(command, Button::Right) ||
           has_button(command, Button::Jump);
}
}  // namespace game
