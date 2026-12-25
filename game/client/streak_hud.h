#pragma once

#include <imgui.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "engine/rendering/camera.h"
#include "game/client/match_hud.h"
#include "game/client/net_client.h"
#include "game/client/settings.h"
#include "game/client/ui.h"
#include "game/shared/protocol.h"
#include "game/shared/streaks.h"

namespace game {

// Feed icons are drawn primitives so they survive font swaps and web builds.
inline bool draw_kill_source(KillSource source, float alpha, ImDrawList* draw, ImVec2 center,
                             float size) {
    const auto at = [&](float x, float y) {
        return ImVec2{center.x + x * size, center.y + y * size};
    };
    const auto color = ImGui::ColorConvertFloat4ToU32({1.0f, 0.81f, 0.25f, alpha});
    if (source == KillSource::Airstrike) {
        // Swept wings, nose up.
        draw->AddTriangleFilled(at(0, -0.5f), at(0.49f, 0.28f), at(-0.49f, 0.28f), color);
        draw->AddRectFilled(at(-0.1f, 0.2f), at(0.1f, 0.5f), color);
    } else if (source == KillSource::Sentry) {
        draw->AddRectFilled(at(-0.4f, -0.4f), at(0.17f, 0.05f), color);
        draw->AddRectFilled(at(0.15f, -0.25f), at(0.5f, -0.1f), color);
        draw->AddLine(at(-0.12f, 0), at(-0.42f, 0.46f), color, size * 0.12f);
        draw->AddLine(at(-0.12f, 0), at(0.18f, 0.46f), color, size * 0.12f);
    } else if (source == KillSource::Grenade) {
        draw->AddCircleFilled(at(0, 0.1f), 0.34f * size, color);
        draw->AddRectFilled(at(-0.12f, -0.47f), at(0.24f, -0.15f), color);
    } else if (source == KillSource::Rocket) {
        draw->AddTriangleFilled(at(0.47f, -0.47f), at(0.34f, -0.08f), at(0.08f, -0.34f), color);
        draw->AddLine(at(0.2f, -0.2f), at(-0.23f, 0.23f), color, size * 0.32f);
        draw->AddTriangleFilled(at(-0.13f, 0.13f), at(-0.45f, 0.03f), at(-0.03f, 0.45f), color);
    } else if (source == KillSource::Zombie) {
        // Three claw marks.
        for (const float x : {-0.3f, 0.0f, 0.3f})
            draw->AddLine(at(x + 0.12f, -0.44f), at(x - 0.12f, 0.44f), color, size * 0.12f);
    } else {
        return false;
    }
    return true;
}

inline void draw_kill_source(KillSource source, float alpha) {
    const float size = ImGui::GetTextLineHeight();
    const auto p = ImGui::GetCursorScreenPos();
    if (draw_kill_source(source, alpha, ImGui::GetWindowDrawList(),
                         {p.x + size * 0.5f, p.y + size * 0.5f}, size)) {
        ImGui::Dummy({size, size});
        ImGui::SameLine();
    }
}

namespace streak_ui {

inline constexpr ImU32 kPanel = IM_COL32(11, 16, 23, 228);
inline constexpr ImU32 kGold = IM_COL32(255, 207, 69, 255);
inline constexpr ImU32 kGhost = IM_COL32(186, 204, 218, 235);
inline constexpr ImU32 kRed = IM_COL32(255, 109, 94, 255);

inline void text(ImDrawList* draw, ImVec2 center, float size, ImU32 tint, std::string_view label) {
    const float width = ImGui::CalcTextSize(label.data(), label.data() + label.size()).x * size /
                        ImGui::GetFontSize();
    draw->AddText(nullptr, size, {center.x - width * 0.5f, center.y - size * 0.5f}, tint,
                  label.data(), label.data() + label.size());
}

// Camera-relative horizontal offsets, with negative y pointing up the screen.
inline glm::vec2 bearing(const eng::Camera& camera, const glm::vec3& position) {
    const auto delta = position - camera.position;
    const float c = std::cos(camera.yaw);
    const float s = std::sin(camera.yaw);
    return {delta.x * c + delta.z * s, delta.z * c - delta.x * s};
}

inline void rewards(const NetClient& net, ImDrawList* draw, float s, std::string_view key) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float right = display.x - 22 * s;
    const bool stacked = display.x < kStackSlotsBelow * s;
    const float top = display.y - (stacked ? kStackedStreakTop : kStreakTop) * s;
    draw->AddRectFilled({right - 216 * s, top}, {right, top + 26 * s}, kPanel);
    ui::text(draw, {right - 181 * s, top + 13 * s}, 16 * s, ui::white,
             std::format("STREAK {}", net.streak()), {0.5f, 0.5f}, true);
    constexpr std::array<std::string_view, 3> names{"UAV", "STRIKE", "SENTRY"};
    constexpr std::array<std::string_view, 3> actions{"Scan for enemies", "Mark airstrike at aim",
                                                      "Place sentry"};
    constexpr std::array<Reward, 3> order{Reward::Uav, Reward::Airstrike, Reward::Sentry};
    const auto next = next_reward({net.streak(), net.rewards(), net.uav_ticks()});
    for (std::size_t i = 0; i < names.size(); ++i) {
        const bool ready = (net.rewards() & (1u << i)) != 0;
        const float x = right - (128.0f - 50.0f * static_cast<float>(i)) * s;
        const auto kills = reward_threshold(order[i], net.perk() == Perk::Hardline);
        ui::text(draw, {x, top + 13 * s}, 15 * s, ready ? kGold : kGhost,
                 std::format("{} {}", kills, names[i]), {0.5f, 0.5f}, true);
        if (order[i] == next) {
            const bool beside = key.empty() && !stacked;
            const float edge = beside ? right - 220 * s : right;
            const float y = beside ? top : top - kRewardHeight * s;
            draw->AddRectFilled({edge - 216 * s, y}, {edge, y + 23 * s}, kGold);
            const auto prompt =
                key.empty() ? std::string(actions[i]) : std::format("[{}]  {}", key, actions[i]);
            const float width = ui::measure(17 * s, prompt, true).x;
            const float size = 17 * s * std::min(1.0f, 206 * s / std::max(width, 1.0f));
            ui::text(draw, {edge - 108 * s, y + 12 * s}, size, ui::ink, prompt, {0.5f, 0.5f}, true);
        }
    }
}

inline void warnings(const NetClient& net, const eng::Camera& camera, ImDrawList* draw, float s) {
    const auto display = ImGui::GetIO().DisplaySize;
    const float x = display.x * 0.5f;
    float y = 132 * s;
    for (const auto& strike : net.strikes()) {
        constexpr glm::vec3 tint{1.0f, 0.35f, 0.23f};
        const auto delta = bearing(camera, strike.position);
        const float distance = glm::length(delta);
        const auto direction = std::abs(delta.x) > std::abs(delta.y)
                                   ? (delta.x < 0.0f ? "LEFT" : "RIGHT")
                                   : (delta.y < 0.0f ? "AHEAD" : "BEHIND");
        const float seconds = static_cast<float>(strike.ticks) / 60.0f;
        // This banner remains visible when the strike is outside the frustum.
        draw->AddRectFilled({x - 149 * s, y - 12 * s}, {x + 149 * s, y + 12 * s},
                            IM_COL32(144, 22, 15, 235));
        text(draw, {x, y}, 16 * s, IM_COL32_WHITE,
             std::format("AIRSTRIKE  {:.1f}s   {}  {:.0f}m", seconds, direction, distance));
        y += 26 * s;
        draw_world_label(camera, strike.position + glm::vec3{0, 1.3f, 0},
                         std::format("STRIKE  {:.1f}s", seconds), tint);
        // Mark the actual impact points. The server uses this same pattern.
        for (const auto& blast : strike_blasts(strike)) {
            const auto clip = camera.view_projection() * glm::vec4(blast, 1.0f);
            if (clip.w <= 0.0f || std::abs(clip.x) > clip.w || std::abs(clip.y) > clip.w) {
                continue;
            }
            const ImVec2 point{x * (1.0f + clip.x / clip.w),
                               display.y * 0.5f * (1.0f - clip.y / clip.w)};
            draw->AddCircle(point, 9 * s, kRed, 18, 2 * s);
            draw->AddCircleFilled(point, 3 * s, kRed);
        }
    }
}

}  // namespace streak_ui

template <class Cube>
void submit_sentries(const auto& net, Cube cube) {
    constexpr glm::vec3 steel{0.12f, 0.16f, 0.22f};
    for (const auto& sentry : net.sentries()) {
        const bool friendly = sentry.owner == net.my_id() || net.same_team(sentry.owner);
        const glm::vec3 accent =
            friendly ? glm::vec3{0.0f, 0.8f, 1.0f} : glm::vec3{1.0f, 0.12f, 0.05f};
        const auto center = glm::translate(glm::mat4{1.0f}, sentry.position);
        const auto aim = glm::rotate(center, -sentry.yaw, {0.0f, 1.0f, 0.0f});
        const auto part = [&](const glm::mat4& frame, glm::vec3 offset, glm::vec3 size,
                              glm::vec3 tint) {
            cube(glm::scale(glm::translate(frame, offset), size), tint);
        };
        part(center, {0, -0.67f, 0}, {0.72f, 0.16f, 0.72f}, steel);
        part(center, {0, -0.36f, 0}, {0.19f, 0.55f, 0.19f}, steel);
        part(aim, {0, 0, 0}, {0.64f, 0.44f, 0.54f}, steel);
        part(aim, {0, 0.12f, 0}, {0.66f, 0.08f, 0.56f}, accent);
        part(aim, {0, 0, -0.53f}, {0.13f, 0.13f, 0.58f}, steel);
        part(aim, {0, 0, -0.8f}, {0.16f, 0.16f, 0.08f}, accent);
    }
}

inline void draw_streak_hud(const NetClient& net, const eng::Camera& camera,
                            const Settings& settings, bool touch, bool controller) {
    if (net.match_mode() == MatchMode::GunGame || net.match_mode() == MatchMode::Oitc ||
        net.match_mode() == MatchMode::Duel || net.match_mode() == MatchMode::Zombies ||
        net.combat_frozen() || net.match_phase() != MatchPhase::Playing ||
        net.state() != NetClient::State::InGame) {
        return;
    }
    const auto display = ImGui::GetIO().DisplaySize;
    const float scale = std::min(display.x / 1280.0f, display.y / 720.0f);
    const float s =
        std::min({std::clamp(scale, 0.75f, 1.75f), display.x / 480.0f, display.y / 360.0f});
    if (s <= 0.0f) {
        return;
    }
    auto* draw = ImGui::GetBackgroundDrawList();
    if (net.self_alive() && net.match_mode() != MatchMode::Infected) {
        const auto key =
            touch ? std::string_view{}
            : controller
                ? binding_name(settings.pad_bindings[static_cast<std::size_t>(PadAction::Streak)])
                : binding_name(settings.bindings[static_cast<std::size_t>(Action::Streak)]);
        streak_ui::rewards(net, draw, inventory_scale(touch), key);
    }
    for (const auto& sentry : net.sentries()) {
        const bool friendly = sentry.owner == net.my_id() || net.same_team(sentry.owner);
        const glm::vec3 color =
            friendly ? glm::vec3{0.3f, 0.88f, 1.0f} : glm::vec3{1.0f, 0.35f, 0.23f};
        const auto label = std::format("{} SENTRY  {} HP  {}s", friendly ? "ALLY" : "ENEMY",
                                       sentry.health, (sentry.ticks + 59) / 60);
        draw_world_label(camera, sentry.position + glm::vec3{0, 0.65f, 0}, label, color);
    }
    streak_ui::warnings(net, camera, draw, s);
}

}  // namespace game
