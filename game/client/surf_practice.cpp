#include "game/client/surf_practice.h"

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>

#include "game/client/hud_bindings.h"
#include "game/client/settings.h"
#include "game/client/ui.h"
#include "game/shared/map_markers.h"
#include "game/shared/player_movement.h"

namespace game {
namespace {

constexpr ImVec2 kMiddle{0.5f, 0.5f};
constexpr ImU32 kBlue = IM_COL32(95, 198, 255, 255);
constexpr ImU32 kOrange = IM_COL32(255, 155, 97, 255);
constexpr ImU32 kGreen = IM_COL32(172, 247, 126, 255);

std::string launch_tip(const HudBindings& hints, bool lab) {
    if (hints.touch)
        return lab ? "Run off the edge, then push the stick toward the bank"
                   : "Push the stick fully forward, then sideways at the edge";
    if (hints.controller)
        return std::format("Sprint ({}) off the edge, then steer toward the bank",
                           hints.pad(PadAction::Sprint));
    const auto forward = hints.key(Action::Forward);
    const auto sprint = hints.key(Action::Sprint);
    if (lab)
        return std::format("Sprint ({} + {}) off the edge, then strafe toward the bank ({} / {})",
                           forward, sprint, hints.key(Action::Left), hints.key(Action::Right));
    return std::format("Sprint ({} + {}) off the edge, then release {} and strafe", forward, sprint,
                       forward);
}

}  // namespace

void draw_surf_practice(const HudBindings& hints, std::string_view map_path,
                        const PlayerState& player, const MapMarkers& markers) {
    const auto display = ImGui::GetIO().DisplaySize;
    const auto* course = surf_course(map_path);
    if (!course || display.x <= 0 || display.y <= 0)
        return;

    const bool lab = markers.surf_gates.empty();
    const bool finish =
        !lab && player.on_ground && on_surf_gate(player.position, markers.surf_gates.back());
    const auto header = std::format("{}     /     {}{} TO {}", course->name,
                                    hints.controller && !hints.touch ? "HOLD " : "", hints.use(),
                                    lab ? "RETRY" : "RESTART");
    auto tip = launch_tip(hints, lab);
    if (finish) {
        tip = "FINISH   /   You reached the last gate!";
    } else if (player.on_ground) {
        const auto count = std::min(course->landing_tips.size(), markers.surf_gates.size());
        for (std::size_t i = 0; i < count; ++i)
            if (on_surf_gate(player.position, markers.surf_gates[i]))
                tip = course->landing_tips[i];
    }

    const bool legend = !lab && !finish;
    const bool stick = hints.touch || hints.controller;
    const auto blue = std::format("BLUE   /   {}", stick ? "RIGHT" : hints.key(Action::Right));
    const auto orange = std::format("ORANGE   /   {}", stick ? "LEFT" : hints.key(Action::Left));
    constexpr std::string_view goal = "LAND ON GREEN";
    const float blue_width = ui::measure(16, blue, true).x;
    const float orange_width = ui::measure(16, orange, true).x;
    const float goal_width = ui::measure(16, goal, true).x;
    const float row = legend ? blue_width + orange_width + goal_width + 48 : 0.0f;
    const float width =
        std::max({ui::measure(18, header, true).x, ui::measure(18, tip).x, row}) + 32;
    const float scale = std::min({ui::scale(), (display.x * 0.94f) / width, display.y / 420.0f});
    const float center = display.x * 0.5f;
    const float half = width * scale * 0.5f;
    auto* draw = ImGui::GetBackgroundDrawList();
    draw->AddRectFilled({center - half, 12 * scale},
                        {center + half, (legend ? 94.0f : 72.0f) * scale}, ui::panel, 3 * scale);
    ui::text(draw, {center, 31 * scale}, 18 * scale, ui::accent, header, kMiddle, true);
    ui::text(draw, {center, 53 * scale}, 18 * scale, finish ? kGreen : ui::white, tip, kMiddle);
    if (legend) {
        const float left = center - row * 0.5f * scale;
        const auto label = [&](float x, ImU32 color, std::string_view value) {
            ui::text(draw, {left + x * scale, 76 * scale}, 16 * scale, color, value, {0, 0.5f},
                     true);
        };
        label(0, kBlue, blue);
        label(blue_width + 24, kOrange, orange);
        label(row - goal_width, kGreen, goal);
    }
}

}  // namespace game
