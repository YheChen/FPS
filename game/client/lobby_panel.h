#pragma once

#include <imgui.h>

#include <string_view>

namespace game {
struct Settings;

// Width and height (525) are in menu units, origin in screen pixels.
void draw_map_preview(ImVec2 origin, float width, float scale, std::string_view map);
// A room click fills the join form. The player still chooses whether to join.
std::string_view draw_lobby_history(ImVec2 origin, float width, float scale,
                                    const Settings& settings);

}  // namespace game
