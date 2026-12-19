#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include <imgui.h>
#include <glm/glm.hpp>

#include "game/shared/cosmetics.h"

namespace game {

// Resolve each named material once when the weapon loads. All instances
// share its geometry and the exact colour of the stock material at index 0.
using WeaponTints = std::array<glm::vec3, kCosmeticCount + 1>;
WeaponTints weapon_tints(std::string_view material, glm::vec3 stock);

namespace ui {

void set_spray_atlas(std::uint32_t atlas_id);
void draw_cosmetic_art(ImDrawList* draw, ImVec2 center, float size, CosmeticKind kind,
                       std::uint8_t id, ImU32 color = IM_COL32_WHITE);

}  // namespace ui
}  // namespace game
