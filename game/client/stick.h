#pragma once

#include <cmath>

#include <glm/glm.hpp>

#include "game/shared/input_command.h"

namespace game {

// The movement protocol has eight directions. Split the circle into equal
// sectors for both physical and virtual sticks, independent of tilt.
inline void set_stick_direction(InputCommand& command, glm::vec2 stick) {
    const float edge = std::sin(glm::radians(22.5f)) * glm::length(stick);
    set_button(command, Button::Forward, stick.y < -edge);
    set_button(command, Button::Back, stick.y > edge);
    set_button(command, Button::Right, stick.x > edge);
    set_button(command, Button::Left, stick.x < -edge);
}

}  // namespace game
