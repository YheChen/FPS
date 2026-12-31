#include "game/client/surf_practice.h"

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "game/client/hud_bindings.h"
#include "game/client/settings.h"
#include "game/client/ui.h"
#include "game/shared/map_markers.h"
#include "game/shared/player_movement.h"
#include "game/shared/surf_run.h"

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

std::string clock_text(std::uint32_t ticks) {
    constexpr auto rate = static_cast<std::uint64_t>(kTickRate);
    const auto ms = (std::uint64_t{ticks} * 1000 + rate / 2) / rate;
    return std::format("{}:{:02}.{:03}", ms / 60000, ms / 1000 % 60, ms % 1000);
}

// Keep the clock and the speed in fixed positions as the values change.
// Show the active stage beside the last few banked times on longer courses.
void draw_clock(ImDrawList& draw, ImVec2 display, const SurfCourse& course, const SurfRun& run,
                std::size_t stages, std::string_view speed) {
    constexpr float width = 510;
    const float s = std::min({ui::scale(), display.x * 0.94f / width, display.y / 480.0f});
    const auto at = [&](float x, float y) {
        return ImVec2{display.x * 0.5f + (x - width * 0.5f) * s, (y + 12) * s};
    };
    draw.AddRectFilled(at(0, 0), at(width, 88), ui::panel, 4 * s);
    const auto status = run.assisted ? "ASSISTED" : "CLEAN";
    const auto stage =
        run.finished ? std::format("FINISH   /   {}", status)
                     : std::format("STAGE {} OF {}   /   {}", run.next_gate + 1, stages, status);
    ui::text(&draw, at(15, 17), 20 * s, ui::white, course.name, {0, 0.5f}, true);
    ui::text(&draw, at(15, 38), 16 * s, run.assisted ? kOrange : kGreen, stage, {0, 0.5f}, true);
    ui::text(&draw, at(width * 0.5f, 26), 34 * s, ui::white, clock_text(run.elapsed_ticks), kMiddle,
             true);
    ui::text(&draw, at(width - 15, 26), 26 * s, kBlue, speed, {1, 0.5f}, true);

    const auto count = std::min<std::size_t>(stages, 4);
    const auto visible = std::min(run.next_gate + 1, stages);
    const auto start = visible > count ? visible - count : 0;
    const float cell = width / static_cast<float>(count);
    for (std::size_t i = start; i < start + count; ++i) {
        const float x = static_cast<float>(i - start) * cell;
        const bool complete = i < run.next_gate;
        const bool current = i == run.next_gate;
        const auto color = complete ? kGreen : current ? ui::accent : ui::muted;
        const auto from = i ? run.splits[i - 1] : 0;
        const auto to = complete ? run.splits[i] : run.elapsed_ticks;
        const auto split = complete || current ? clock_text(to - from) : "--:--.---";
        const auto label = std::format("S{}    {}", i + 1, split);
        draw.AddRectFilled(at(x + 3, 54), at(x + cell - 3, 56),
                           complete || current ? color : ui::line);
        ui::text(&draw, at(x + cell * 0.5f, 71), 17 * s, color, label, kMiddle, true);
    }
}

std::string controls_text(const HudBindings& hints) {
    if (hints.touch)
        return "STAGE to retry     /     RESTART for a clean run";
    if (hints.controller)
        return std::format("TAP {}   RETRY STAGE       /       HOLD {}   RESTART", hints.use(),
                           hints.use());
    return std::format("{}   RETRY STAGE       /       {}   RESTART", hints.key(Action::Reload),
                       hints.use());
}

std::string course_tip(const HudBindings& hints, const SurfCourse& course,
                       const PlayerState& player, const MapMarkers& markers, const SurfRun& run) {
    if (run.finished)
        return run.assisted ? "Practice complete. Restart to try for a clean time."
                            : "Clean finish! Race again or practice the last stage.";
    if (player.on_ground) {
        for (std::size_t i = run.next_gate + 1; i < markers.surf_gates.size(); ++i)
            if (on_surf_gate(player.position, markers.surf_gates[i]))
                return std::format("Missed gate {}. Retry the stage to get back on course.",
                                   run.next_gate + 1);
    }
    if (run.next_gate > 0 && run.next_gate <= course.landing_tips.size())
        return std::string{course.landing_tips[run.next_gate - 1]};
    return launch_tip(hints, false);
}

}  // namespace

void draw_surf_practice(const HudBindings& hints, std::string_view map_path,
                        const PlayerState& player, const MapMarkers& markers, const SurfRun& run) {
    const auto display = ImGui::GetIO().DisplaySize;
    const auto* course = surf_course(map_path);
    if (!course || display.x <= 0 || display.y <= 0)
        return;

    auto* draw = ImGui::GetBackgroundDrawList();
    const bool lab = markers.surf_gates.empty();
    const auto speed = std::format("{:.1f} m/s", surf_speed(player));
    if (!lab)
        draw_clock(*draw, display, *course, run, markers.surf_gates.size(), speed);

    const auto header =
        lab ? std::format("{}     /     {}     /     {}{} TO RETRY", course->name, speed,
                          hints.controller && !hints.touch ? "HOLD " : "", hints.use())
            : controls_text(hints);
    const auto tip =
        lab ? launch_tip(hints, true) : course_tip(hints, *course, player, markers, run);

    const bool legend = !lab && !run.finished;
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
    const float scale = std::min({ui::scale(), (display.x * 0.94f) / width, display.y / 480.0f});
    const float center = display.x * 0.5f;
    const float half = width * scale * 0.5f;
    const float height = (legend ? 82.0f : 60.0f) * scale;
    const float top = lab ? 12 * scale : display.y - height - 12 * scale;
    draw->AddRectFilled({center - half, top}, {center + half, top + height}, ui::panel, 3 * scale);
    ui::text(draw, {center, top + 19 * scale}, 18 * scale, ui::accent, header, kMiddle, true);
    ui::text(draw, {center, top + 41 * scale}, 18 * scale, ui::white, tip, kMiddle);
    if (legend) {
        const float left = center - row * 0.5f * scale;
        const auto label = [&](float x, ImU32 color, std::string_view value) {
            ui::text(draw, {left + x * scale, top + 64 * scale}, 16 * scale, color, value,
                     {0, 0.5f}, true);
        };
        label(0, kBlue, blue);
        label(blue_width + 24, kOrange, orange);
        label(row - goal_width, kGreen, goal);
    }
}

}  // namespace game
