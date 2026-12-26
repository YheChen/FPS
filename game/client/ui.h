#pragma once

#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <string_view>

#include "game/client/hud_colours.h"
#include "game/client/settings.h"
#include "game/shared/player_color.h"

namespace game::ui {

// The model and all of its HUD labels use the same render-only palette.
inline std::uint8_t team_palette = 0;
inline glm::vec3 team_tint(Team team) {
    return palette_tint(team, team_palette);
}

inline ImU32 hud_tint(glm::vec3 colour, int alpha = 255) {
    return ImGui::ColorConvertFloat4ToU32(
        {colour.r, colour.g, colour.b, static_cast<float>(alpha) / 255.0f});
}

void draw_reticle(ImDrawList& draw, ImVec2 center, float gap, float opacity,
                  const Settings& settings);

inline constexpr ImU32 accent = IM_COL32(255, 207, 69, 255);
inline constexpr ImU32 ink = IM_COL32(11, 16, 23, 255);
inline constexpr ImU32 panel = IM_COL32(11, 16, 23, 225);
inline constexpr ImU32 white = IM_COL32(245, 248, 252, 255);
inline constexpr ImU32 muted = IM_COL32(181, 194, 208, 255);
inline constexpr ImU32 line = IM_COL32(228, 238, 255, 50);
inline constexpr ImU32 danger = IM_COL32(255, 104, 92, 255);

// Once per context, before the first frame.
void configure(const std::filesystem::path& assets);
ImU32 name_card_color(std::uint8_t level);
float scale();
ImVec2 measure(float size, std::string_view value, bool bold = false);
// Align (0,0) anchors the upper left, (1,1) the lower right.
void text(ImDrawList* draw, ImVec2 pos, float size, ImU32 color, std::string_view value,
          ImVec2 align = {}, bool bold = false);

}  // namespace game::ui
