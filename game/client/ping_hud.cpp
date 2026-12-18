#include "game/client/ping_hud.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <numbers>

#include "game/client/net_client.h"
#include "game/client/ping.h"
#include "game/client/ui.h"

namespace game {
namespace {

void draw_icon(ImDrawList* draw, ImVec2 center, float s, ImU32 color, Callout callout) {
    const auto at = [&](float x, float y) { return ImVec2{center.x + x * s, center.y + y * s}; };
    switch (callout) {
        case Callout::Enemy:
            draw->AddTriangle(at(0, -14), at(14, 11), at(-14, 11), color, 2.5f * s);
            draw->AddLine(at(0, -5), at(0, 3), color, 3 * s);
            draw->AddCircleFilled(at(0, 6), 1.5f * s, color);
            break;
        case Callout::Defend:
            draw->PathLineTo(at(0, -13));
            draw->PathLineTo(at(11, -9));
            draw->PathLineTo(at(10, 5));
            draw->PathLineTo(at(0, 13));
            draw->PathLineTo(at(-10, 5));
            draw->PathLineTo(at(-11, -9));
            draw->PathStroke(color, ImDrawFlags_Closed, 2.5f * s);
            draw->AddLine(at(0, -8), at(0, 8), color, 2 * s);
            break;
        case Callout::Help:
            draw->AddRectFilled(at(-4, -12), at(4, 12), color);
            draw->AddRectFilled(at(-12, -4), at(12, 4), color);
            break;
        case Callout::OnMyWay:
            draw->AddLine(at(-10, 10), at(10, -10), color, 3 * s);
            draw->AddLine(at(-6, -10), at(10, -10), color, 3 * s);
            draw->AddLine(at(10, -10), at(10, 6), color, 3 * s);
            break;
        case Callout::Auto:
            break;
    }
}

}  // namespace

bool can_ping(const NetClient& net) {
    return net.state() == NetClient::State::InGame && net.self_alive() &&
           net.match_phase() != MatchPhase::Ended && !free_for_all(net.match_mode()) &&
           !(net.search_frozen() && net.round().phase == RoundPhase::Result) &&
           net.flash_strength() <= 0.0f;
}

void draw_ping_wheel(const PingWheel& wheel) {
    const auto display = ImGui::GetIO().DisplaySize;
    const float s = std::min({ui::scale(), display.x / 380, display.y / 450});
    if (!wheel.open() || s <= 0.0f)
        return;

    auto* draw = ImGui::GetBackgroundDrawList();
    const ImVec2 center{display.x / 2, display.y / 2};
    const auto selected = wheel.selection();
    const auto sector = [&](Callout callout, float angle) {
        const bool hot = selected == callout;
        const float start = angle - 0.77f;
        const float end = angle + 0.77f;
        // A clear hole in the wheel keeps the original aim point visible.
        draw->PathArcTo(center, 166 * s, start, end, 32);
        draw->PathArcTo(center, 42 * s, end, start, 12);
        draw->PathFillConcave(hot ? ui::accent : ui::panel);
        draw->PathArcTo(center, 170 * s, start, end, 32);
        draw->PathStroke(hot ? ui::accent : ui::line, 0, 3 * s);
        const float x = center.x + std::cos(angle) * 104 * s;
        const float y = center.y + std::sin(angle) * 104 * s;
        const auto icon = callout == Callout::Enemy ? ui::danger : ui::accent;
        draw_icon(draw, {x, y - 14 * s}, s, hot ? ui::ink : icon, callout);
        ui::text(draw, {x, y + 15 * s}, 20 * s, hot ? ui::ink : ui::white,
                 ping_label(callout, PingKind::Location), {0.5f, 0.5f}, true);
    };
    constexpr float pi = std::numbers::pi_v<float>;
    sector(Callout::Enemy, -pi / 2);
    sector(Callout::Defend, 0);
    sector(Callout::Help, pi / 2);
    sector(Callout::OnMyWay, pi);
    if (selected) {
        const auto cursor = wheel.cursor() * (36 * s);
        const ImVec2 dot{center.x + cursor.x, center.y + cursor.y};
        draw->AddCircleFilled(dot, 6 * s, ui::ink);
        draw->AddCircleFilled(dot, 4 * s, ui::accent);
    }
    draw->AddRectFilled({center.x - 100 * s, center.y + 183 * s},
                        {center.x + 100 * s, center.y + 211 * s}, ui::panel);
    ui::text(draw, {center.x, center.y + 197 * s}, 16 * s, ui::white,
             selected ? "RELEASE TO SEND" : "DRAG OR RELEASE TO CANCEL", {0.5f, 0.5f}, true);
}

}  // namespace game
