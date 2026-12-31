#pragma once

#include <imgui.h>

#include <algorithm>
#include <cstddef>

#include "game/client/touch.h"
#include "game/client/ui.h"

namespace game {

// Draw each control directly over the circle used by the input mapper. The same
// glyphs double as a key on the touch version of the Controls page.
inline void draw_touch_button(ImDrawList& draw, TouchButton button, ImVec2 center, float radius,
                              bool active, bool knife = false, bool timed_surf = false) {
    const bool fire = button == TouchButton::Fire;
    const ImU32 color = active ? ui::ink : fire ? ui::accent : ui::white;
    const ImU32 edge = active || fire ? ui::accent : IM_COL32(228, 238, 255, 150);
    const float unit = radius / 10.0f;
    const float stroke = std::max(unit, 1.5f);
    draw.AddCircleFilled(center, radius, active ? ui::accent : IM_COL32(11, 16, 23, 140));
    draw.AddCircle(center, radius, edge, 0, stroke * 0.6f);

    const auto p = [&](float x, float y) {
        return ImVec2{center.x + unit * x, center.y + unit * y};
    };
    const auto line = [&](float x, float y, float x2, float y2) {
        draw.AddLine(p(x, y), p(x2, y2), color, stroke);
    };
    switch (button) {
        case TouchButton::Fire:
            // A slanted round with a separated rim and two motion lines.
            draw.AddQuadFilled(p(-4, 1), p(2, -5), p(5, -2), p(-1, 4), color);
            draw.AddTriangleFilled(p(2, -5), p(6, -6), p(5, -2), color);
            line(-5, 2, -2, 5);
            line(-6, -1, -3, -4);
            line(1, 6, 4, 3);
            break;
        case TouchButton::Aim:
            if (knife) {
                ui::text(&draw, center, 6 * unit, color, "STAB", {0.5f, 0.5f}, true);
                break;
            }
            draw.AddCircle(center, 4 * unit, color, 0, stroke);
            line(-6, 0, -2, 0);
            line(2, 0, 6, 0);
            line(0, -6, 0, -2);
            line(0, 2, 0, 6);
            draw.AddCircleFilled(center, 0.75f * unit, color);
            break;
        case TouchButton::Jump:
        case TouchButton::Crouch: {
            const bool jump = button == TouchButton::Jump;
            const float tip = jump ? -5.0f : 2.0f;
            line(-4, -1.5f, 0, tip);
            line(0, tip, 4, -1.5f);
            line(0, -5, 0, 2);
            line(-5, 5, 5, 5);
            break;
        }
        case TouchButton::Reload:
            if (timed_surf) {
                ui::text(&draw, center, 6 * unit, color, "STAGE", {0.5f, 0.5f}, true);
                break;
            }
            draw.PathArcTo(center, 4.3f * unit, 0.2f, 5.5f, 24);
            draw.PathStroke(color, 0, stroke);
            draw.AddTriangleFilled(p(1, -2), p(4, -5), p(5, -1), color);
            break;
        case TouchButton::Use:
            ui::text(&draw, center, (timed_surf ? 5.0f : 8.0f) * unit, color,
                     timed_surf ? "RESTART" : "USE", {0.5f, 0.5f}, true);
            break;
        case TouchButton::Grenade:
            if (timed_surf) {
                ui::text(&draw, center, 6 * unit, color, "GHOST", {0.5f, 0.5f}, true);
                break;
            }
            draw.AddCircleFilled(p(-1, 2), 3.8f * unit, color);
            line(-2, -3, 1, -3);
            line(-1, -3, -1, -5);
            line(-2, -5, 3, -5);
            line(3, -5, 5, 1);
            break;
        case TouchButton::Cycle:
            line(-5, -2, 5, -2);
            line(2, -5, 5, -2);
            line(-5, 2, 5, 2);
            line(-2, 5, -5, 2);
            break;
        case TouchButton::Streak:
            draw.AddQuadFilled(p(1, -6), p(5, -6), p(0, 1), p(-5, 1), color);
            draw.AddTriangleFilled(p(0, -1), p(5, -1), p(-3, 7), color);
            break;
        case TouchButton::Scoreboard:
            draw.AddRectFilled(p(-5, 0), p(-2.5f, 4), color);
            draw.AddRectFilled(p(-1, -5), p(1.5f, 4), color);
            draw.AddRectFilled(p(3, -2), p(5.5f, 4), color);
            break;
        case TouchButton::Menu:
            line(-5, -3.5f, 5, -3.5f);
            line(-5, 0, 5, 0);
            line(-5, 3.5f, 5, 3.5f);
            break;
        case TouchButton::Count:
            break;
    }
}

inline void draw_touch_stick(ImDrawList& draw, const TouchInput& touch) {
    const float radius = touch.layout.stick_radius;
    if (radius <= 0)
        return;
    // The idle stick is a hint. The first touch can start it anywhere on the left.
    const auto center = touch.moving ? touch.stick_origin : touch.layout.stick_center;
    const ImVec2 origin{center.x, center.y};
    const ImVec2 thumb =
        touch.moving ? ImVec2{origin.x + radius * touch.stick.x, origin.y + radius * touch.stick.y}
                     : origin;
    const auto edge = touch.sprint ? ui::accent : IM_COL32(228, 238, 255, 135);
    const float stroke = std::max(1.5f, radius * 0.03f);
    draw.AddCircleFilled(origin, radius, IM_COL32(11, 16, 23, 82));
    draw.AddCircle(origin, radius, edge, 0, stroke);
    draw.AddCircleFilled(thumb, radius * 0.42f, IM_COL32(228, 238, 255, 65));
    draw.AddCircle(thumb, radius * 0.42f, edge, 0, stroke);
    for (int i = 0; i < 2; ++i) {
        const float y = origin.y - radius * (i == 0 ? 0.62f : 0.76f);
        const ImVec2 tip{origin.x, y - radius * 0.1f};
        draw.AddLine({origin.x - radius * 0.16f, y}, tip, edge, stroke);
        draw.AddLine(tip, {origin.x + radius * 0.16f, y}, edge, stroke);
    }
}

inline void draw_touch_hud(const TouchInput& touch) {
    auto& draw = *ImGui::GetBackgroundDrawList();
    draw_touch_stick(draw, touch);
    for (std::size_t i = 0; i < touch.layout.buttons.size(); ++i) {
        const auto button = static_cast<TouchButton>(i);
        const auto& hit = touch.layout.buttons[i];
        if (hit.radius <= 0)
            continue;
        const bool active =
            button == TouchButton::Aim && !touch.knife ? touch.aim : touch.held(button);
        draw_touch_button(draw, button, {hit.center.x, hit.center.y}, hit.radius, active,
                          touch.knife, touch.timed_surf());
    }
}

}  // namespace game
