#pragma once

#include <array>
#include <cstdint>

#include <glm/glm.hpp>

#include "game/shared/player_color.h"

namespace game {

// Indices are saved locally. Keep the original red/cyan and the former
// colourblind switch's amber/blue at 0 and 1 for existing players.
inline constexpr std::array kTeamPalettes{"RED / CYAN", "AMBER / BLUE", "PINK / TEAL",
                                          "GOLD / VIOLET"};

constexpr glm::vec3 palette_tint(Team team, std::uint8_t palette) {
    switch (palette) {
        case 2:
            return team == Team::A ? glm::vec3{0.96f, 0.06f, 0.75f}
                                   : glm::vec3{0.01f, 0.99f, 0.65f};
        case 3:
            return team == Team::A ? glm::vec3{1.0f, 0.84f, 0.04f} : glm::vec3{0.52f, 0.16f, 1.0f};
        default:
            return team_color(team, palette == 1);
    }
}

inline constexpr std::array kHitColours{"WHITE", "GOLD", "RED", "CYAN", "LIME", "PINK", "BLUE"};

constexpr glm::vec3 hitmarker_colour(std::uint8_t index) {
    constexpr std::array<glm::vec3, kHitColours.size()> values{{{255, 255, 255},
                                                                {255, 196, 64},
                                                                {255, 70, 70},
                                                                {66, 244, 255},
                                                                {183, 255, 72},
                                                                {255, 121, 202},
                                                                {118, 163, 255}}};
    return values[index < values.size() ? index : 0] / 255.0f;
}

}  // namespace game
