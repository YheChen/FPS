#pragma once

#include <cstdint>

#include "game/shared/input_command.h"
#include "game/shared/player_movement.h"

namespace test {

// Face down the course (-Z). Sprint on each roof, strafe into the bank,
// then coast to the landing. On the last stage switch banks in midair.
// Only the player's own state is needed, so a retry can use this line too.
inline game::InputCommand skyline_line(const game::PlayerState& player,
                                       std::uint32_t sequence = 0) {
    const float z = player.position.z;
    game::InputCommand command;
    command.sequence = sequence;
    if (player.on_ground || z >= 60.0f) {
        game::set_button(command, game::Button::Forward, true);
        game::set_button(command, game::Button::Sprint, true);
    } else if (z > 42.0f || (z < -36.0f && z > -54.0f)) {
        game::set_button(command, game::Button::Right, true);
    } else if ((z < 12.0f && z > -6.0f) || (z <= -54.0f && z > -74.0f)) {
        game::set_button(command, game::Button::Left, true);
    }
    return command;
}

}  // namespace test
