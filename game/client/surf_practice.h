#pragma once

#include <string_view>

namespace game {

struct HudBindings;

// Surf packages stay out of competitive map selection, including old saved
// bot matches. Explicit --map previews still use the regular asset loader.
inline constexpr char kSurfLab[] = "maps/surf_lab.glb";
inline constexpr float kSurfStartPitch = -0.32f;
constexpr bool is_surf_map(std::string_view path) {
    return path == kSurfLab;
}

void draw_surf_practice(const HudBindings& hints);

}  // namespace game
