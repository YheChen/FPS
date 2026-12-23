#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include <glm/glm.hpp>

#include "game/shared/protocol.h"

// One identity colour per player slot. Key it to the id in the snapshot so
// every client sees the same person in the same colour across rejoins.
//
// The scoreboard and feed use the RGB values directly. In the arena these
// are albedos, modulated by light and compressed by the ACES tone curve.
// Keep separation in lightness and saturation as well as hue. The second
// eight were chosen against the original eight, arena surfaces and simulated
// deuteranopia in both the HUD and the lit scene (see player_color_tests).
// Shadow reduces separation, so the HUD always pairs a chip with a name.
//
// The colourblind option changes the two team tints. Both settings use this
// same palette in free-for-all, Gun Game, highlights and replays.
namespace game {

inline constexpr std::array<glm::vec3, kMaxPlayers> kPlayerColors{{
    {0.85f, 0.06f, 0.00f},  // 0 red
    {0.00f, 1.00f, 1.00f},  // 1 cyan
    {0.90f, 0.60f, 0.40f},  // 2 apricot
    {0.15f, 0.15f, 1.00f},  // 3 indigo
    {0.40f, 1.00f, 0.00f},  // 4 lime
    {0.70f, 0.11f, 0.46f},  // 5 plum
    {0.00f, 0.35f, 0.16f},  // 6 forest
    {0.00f, 0.33f, 0.70f},  // 7 cobalt
    {0.73f, 0.77f, 0.24f},  // 8 citron
    {0.81f, 0.33f, 1.00f},  // 9 orchid
    {0.25f, 0.21f, 0.22f},  // 10 charcoal
    {0.46f, 1.00f, 0.61f},  // 11 mint
    {0.77f, 0.51f, 0.64f},  // 12 mauve
    {0.57f, 0.23f, 0.15f},  // 13 rust
    {0.95f, 0.23f, 0.39f},  // 14 rose
    {0.00f, 0.21f, 0.78f},  // 15 royal blue
}};

// Environment deaths carry kNoPlayer (255) as the killer, and the kill feed
// calls that "world". Grey rather than kPlayerColors[255 % kMaxPlayers]:
// wrapping would hand the world a living player's colour, which is worse than
// having no colour at all.
inline constexpr glm::vec3 kNoPlayerColor{0.55f, 0.56f, 0.58f};

constexpr glm::vec3 player_color(std::uint8_t id) {
    return id < kMaxPlayers ? kPlayerColors[id] : kNoPlayerColor;
}

// Team modes use just two tints so a player can tell friend from foe without
// looking up a name. The default pair differs in both luminance and hue.
inline constexpr glm::vec3 kTeamAColor = kPlayerColors[0];  // red
inline constexpr glm::vec3 kTeamBColor = kPlayerColors[1];  // cyan

constexpr glm::vec3 team_color(Team team, bool colourblind = false) {
    if (colourblind)
        return team == Team::A ? glm::vec3{1.0f, 0.57f, 0.01f} : glm::vec3{0.04f, 0.22f, 0.96f};
    return team == Team::A ? kTeamAColor : kTeamBColor;
}

// The generated material split is a per-triangle mask. Only cloth takes
// the identity colour. The atlas still supplies the face, gloves and gear.
constexpr bool team_material(std::string_view name) {
    return name == "team" || name.starts_with("team_");
}

inline glm::vec3 player_albedo(glm::vec3 base, bool cloth, glm::vec3 identity) {
    return cloth ? base * identity : base;
}

}  // namespace game
