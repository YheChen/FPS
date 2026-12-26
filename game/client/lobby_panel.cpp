#include "game/client/lobby_panel.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>

#include "game/client/lobby_plans.h"
#include "game/client/mode_display.h"
#include "game/client/settings.h"
#include "game/client/ui.h"

namespace game {
namespace {
constexpr ImVec2 left{0, 0.5f};
constexpr ImVec2 middle{0.5f, 0.5f};
constexpr ImU32 floor_colour = IM_COL32(54, 76, 94, 255);
constexpr ImU32 cover_colour = IM_COL32(162, 186, 200, 255);

struct Panel {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImVec2 origin;
    float width;
    float s;

    ImVec2 at(float x, float y) const { return {origin.x + x * s, origin.y + y * s}; }

    void frame() const {
        draw->AddRectFilled(origin, at(width, 502), ui::panel, 5 * s);
        draw->AddRectFilled(origin, at(4, 47), ui::accent);
    }

    void label(float x, float y, float max_width, std::string_view value, float size, ImU32 colour,
               bool bold = true) const {
        const float actual = ui::measure(size * s, value, bold).x;
        const float fit = std::min(1.0f, max_width * s / std::max(1.0f, actual));
        ui::text(draw, at(x, y), size * s * fit, colour, value, left, bold);
    }

    void preview(std::string_view map, float top, float height) const {
        const float cx = width * 0.5f;
        draw->AddRectFilled(at(18, top), at(width - 18, top + height), ui::ink, 4 * s);
        const LobbyPlan* plan = nullptr;
        for (const auto& candidate : kLobbyPlans)
            if (candidate.map == map)
                plan = &candidate;
        if (!plan) {
            ui::text(draw, at(cx, top + height * 0.5f), 20 * s, ui::muted,
                     "No overview for this map", middle);
            return;
        }
        const float step = std::min((width - 60) / static_cast<float>(plan->width),
                                    (height - 24) / static_cast<float>(plan->height));
        const float x0 = cx - static_cast<float>(plan->width) * step * 0.5f;
        const float y0 = top + (height - static_cast<float>(plan->height) * step) * 0.5f;
        int x = 0;
        int z = 0;
        constexpr std::array<ImU32, 4> colours{ui::ink, floor_colour, cover_colour, ui::accent};
        for (const char c : plan->runs) {
            const int value = c - 35 - (c > 92 ? 1 : 0);
            const auto colour = colours[static_cast<std::size_t>(value / 22)];
            const int next = x + value % 22 + 1;
            const float y = y0 + static_cast<float>(z) * step;
            if (colour != ui::ink)
                draw->AddRectFilled(at(x0 + static_cast<float>(x) * step, y),
                                    at(x0 + static_cast<float>(next) * step, y + step), colour);
            x = next;
            if (x == plan->width) {
                x = 0;
                ++z;
            }
        }
    }
};

std::string_view map_title(std::string_view path) {
    if (!path.starts_with("maps/") || !path.ends_with(".glb"))
        return "Custom arena";
    return path.substr(5, path.size() - 9);
}
}  // namespace

void draw_map_preview(ImVec2 origin, float width, float scale, std::string_view map) {
    const Panel p{ImGui::GetWindowDrawList(), origin, width, scale};
    p.frame();
    p.label(20, 24, 115, "MAP PREVIEW", 18, ui::accent);
    p.label(155, 24, width - 175, map_title(map), 26, ui::white);
    p.preview(map, 53, 390);
    const auto key = [&](float x, ImU32 colour, std::string_view title) {
        p.draw->AddRectFilled(p.at(x, 465), p.at(x + 14, 479), colour);
        p.label(x + 22, 472, width / 3 - 37, title, 16, ui::white);
    };
    key(21, floor_colour, "GROUND");
    key(width / 3 + 12, cover_colour, "COVER");
    key(width * 2 / 3 + 5, ui::accent, "SPAWNS");
}

std::string_view draw_lobby_history(ImVec2 origin, float width, float scale,
                                    const Settings& settings) {
    const Panel p{ImGui::GetWindowDrawList(), origin, width, scale};
    p.frame();
    p.label(20, 24, width - 40, "LAST LOCAL MATCH", 18, ui::accent);
    if (const auto& local = settings.last_match) {
        p.label(20, 62, width - 40,
                std::format("{}   /   {}", map_title(local->map), mode_display(local->mode).menu),
                23, ui::white);
        p.preview(local->map, 86, 138);
    } else {
        p.label(20, 62, width - 40, "Start a bot match to play it again here.", 19, ui::white,
                false);
        p.preview("maps/arena01.glb", 86, 138);
    }
    p.label(20, 254, width - 40, "RECENT PLAYERS", 18, ui::accent);
    if (settings.recent_players.front().empty())
        p.label(20, 292, width - 40, "Players from online matches appear here.", 18, ui::muted,
                false);
    const float column = (width - 40) * 0.5f;
    for (std::size_t i = 0; i < settings.recent_players.size(); ++i) {
        const auto& name = settings.recent_players[i];
        if (name.empty())
            break;
        p.label(20 + static_cast<float>(i % 2) * column, 286 + static_cast<float>(i / 2) * 30,
                column - 8, name, 20, ui::white);
    }
    p.draw->AddLine(p.at(20, 378), p.at(width - 20, 378), ui::line);
    p.label(20, 402, width - 40, "RECENT ROOMS", 18, ui::accent);
    if (settings.recent_rooms.front().empty())
        p.label(20, 450, width - 40, "Room codes stay on this device.", 18, ui::muted, false);
    std::string_view clicked;
    const float pitch = (width - 32) * 0.25f;
    for (std::size_t i = 0; i < settings.recent_rooms.size(); ++i) {
        const auto& code = settings.recent_rooms[i];
        if (code.empty())
            break;
        const float x = 20 + static_cast<float>(i) * pitch;
        const auto position = p.at(x, 428);
        ImGui::PushID(static_cast<int>(i));
        ImGui::SetCursorScreenPos(position);
        if (ImGui::InvisibleButton("recent_room", {(pitch - 8) * scale, 48 * scale}))
            clicked = code;
        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        if (hot)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        p.draw->AddRectFilled(position, p.at(x + pitch - 8, 476), hot ? ui::accent : floor_colour,
                              3 * scale);
        ui::text(p.draw, p.at(x + (pitch - 8) * 0.5f, 452), 23 * scale, hot ? ui::ink : ui::white,
                 code, middle, true);
        ImGui::PopID();
    }
    return clicked;
}
}  // namespace game
