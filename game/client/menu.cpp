#include "game/client/menu.h"
#include "game/client/lobby_panel.h"
#include "game/client/web_maps.h"

#include <imgui.h>
#include <stb_image.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "engine/core/log.h"
#include "engine/core/version.h"
#include "game/client/competition_hud.h"
#include "game/client/hud_colours.h"
#include "game/client/mode_display.h"
#include "game/client/net_client.h"
#include "game/client/server_address.h"
#include "game/client/surf_practice.h"
#include "game/client/touch_hud.h"
#include "game/client/ui.h"
#include "game/client/weapon_controls.h"
#include "game/client/zombie_setup.h"
#include "game/shared/cosmetics.h"
#include "game/shared/house_presets.h"
#include "game/shared/house_rules.h"
#include "game/shared/map_markers.h"
#include "game/shared/objectives.h"
#include "game/shared/series.h"
#include "game/shared/weapon.h"
#include "game/shared/zombies.h"

namespace game {
namespace {

using namespace ui;

constexpr float kWidth = 404;
constexpr float kSettingWidth = kWidth - 58;
constexpr ImU32 kField = IM_COL32(36, 47, 60, 218);
constexpr ImU32 kHover = IM_COL32(53, 67, 82, 245);
constexpr ImVec2 kMiddle{0, 0.5f};
constexpr ImVec2 kCenter{0.5f, 0.5f};

enum class Icon { Player, Server, Practice, Play, Power, Back };

bool same_settings(const RoomSettingsMsg& a, const RoomSettingsMsg& b) {
    return a.map == b.map && a.mode == b.mode && a.bots == b.bots && a.skill == b.skill &&
           a.spectators == b.spectators && a.ready_up == b.ready_up && a.best_of == b.best_of &&
           a.overtime == b.overtime && a.pauses == b.pauses && a.rules == b.rules;
}

// Positions inside the menu column are in 720p units. The column stays vertically
// centered, while the masthead and footer follow the edges of the viewport.
struct Column {
    ImDrawList* draw;
    float x;
    float y;
    float s;

    ImVec2 at(float dx, float dy) const { return {x + dx * s, y + dy * s}; }

    void icon(Icon type, float dx, float dy, ImU32 color) const {
        const auto p = [&](float a, float b) { return at(dx + a, dy + b); };
        const auto stroke = [&](float a, float b, float c, float d) {
            draw->AddLine(p(a, b), p(c, d), color, 2 * s);
        };
        switch (type) {
            case Icon::Player:
                draw->AddCircle(p(0, -5), 4.5f * s, color, 20, 2 * s);
                draw->PathArcTo(p(0, 11), 9 * s, 3.14f, 6.28f, 20);
                draw->PathStroke(color, 0, 2 * s);
                break;
            case Icon::Server:
                for (float i : {-9.0f, 1.0f}) {
                    draw->AddRect(p(-10, i), p(10, i + 7), color, s, 0, 1.7f * s);
                    draw->AddCircleFilled(p(-6, i + 3.5f), 1.3f * s, color);
                }
                break;
            case Icon::Practice:
                draw->AddCircle(p(0, 0), 9 * s, color, 28, 2 * s);
                for (float i : {-1.0f, 1.0f}) {
                    stroke(i * 6, 0, i * 13, 0);
                    stroke(0, i * 6, 0, i * 13);
                }
                draw->AddCircleFilled(p(0, 0), 1.6f * s, color);
                break;
            case Icon::Play:
                draw->AddTriangleFilled(p(-7, -10), p(10, 0), p(-7, 10), color);
                break;
            case Icon::Power:
                draw->PathArcTo(p(0, 0), 8 * s, -0.92f, 4.06f, 24);
                draw->PathStroke(color, 0, 2 * s);
                stroke(0, -10, 0, 0);
                break;
            case Icon::Back:
                stroke(-10, 0, 10, 0);
                stroke(-10, 0, -2, -8);
                stroke(-10, 0, -2, 8);
                break;
        }
    }

    void title(std::string_view label, float dy, float size = 86) const {
        text(draw, at(-2, dy), size * s, white, label, kMiddle, true);
    }

    bool button(float dy, const char* label, Icon glyph, bool primary = false,
                float height = 58.0f) const {
        const float h = primary ? 66.0f : height;
        ImGui::SetCursorScreenPos(at(0, dy - h * 0.5f));
        const bool clicked =
            ImGui::InvisibleButton(label, {kWidth * s, h * s}, ImGuiButtonFlags_EnableNav);
        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
        if (hot) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        const ImU32 bg =
            primary ? (hot ? IM_COL32(255, 225, 126, 255) : accent) : (hot ? kHover : kField);
        const ImU32 fg = primary ? ink : white;
        const float top = dy - h * 0.5f;
        const float bottom = top + h;
        // A clipped trailing edge echoes the slant of the FPS wordmark.
        const ImVec2 vertices[]{at(0, top), at(kWidth, top), at(kWidth, bottom - 12),
                                at(kWidth - 12, bottom), at(0, bottom)};
        draw->AddConvexPolyFilled(vertices, 5, bg);
        if (!primary) {
            draw->AddPolyline(vertices, 5, hot ? muted : line, ImDrawFlags_Closed, s);
        }
        const float offset = ImGui::IsItemActive() ? 2.0f : 0.0f;
        icon(glyph, 32, dy + offset, fg);
        text(draw, at(61, dy + offset), (primary ? 31 : 24) * s, fg, label, kMiddle, true);
        // Ease the arrow forward on focus without moving the hit target.
        const auto key = ImGui::GetItemID();
        auto* storage = ImGui::GetStateStorage();
        const float hover = std::lerp(storage->GetFloat(key), hot ? 1.0f : 0.0f,
                                      1.0f - std::exp(-18.0f * ImGui::GetIO().DeltaTime));
        storage->SetFloat(key, hover);
        const float arrow = kWidth - 30.0f + hover * 6;
        for (float d : {-1.0f, 1.0f}) {
            draw->AddLine(at(arrow - 7, dy + d * 7), at(arrow, dy), fg, 2.4f * s);
        }
        return clicked;
    }

    bool course_button(float dy, const SurfCourse& course) const {
        const auto corner = at(0, dy - 42);
        const auto end = at(kWidth, dy + 42);
        ImGui::SetCursorScreenPos(corner);
        const bool clicked =
            ImGui::InvisibleButton(course.id, {kWidth * s, 84 * s}, ImGuiButtonFlags_EnableNav);
        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        if (ImGui::IsItemHovered())
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        draw->AddRectFilled(corner, end, hot ? kHover : kField, 3 * s);
        draw->AddRect(corner, end, hot ? accent : line, 3 * s);
        draw->AddRectFilled(corner, at(4, dy + 42), hot ? accent : muted);
        text(draw, at(20, dy - 12), 28 * s, white, course.name, kMiddle, true);
        text(draw, at(kWidth - 54, dy - 12), 16 * s, accent, course.tier, {1, 0.5f}, true);
        text(draw, at(20, dy + 16), 18 * s, muted, course.description, kMiddle);
        icon(Icon::Play, kWidth - 27, dy, hot ? accent : white);
        return clicked;
    }

    // Paired actions share a row so the 720p layout also fits a phone.
    bool half_button(float dy, bool right, const char* label) const {
        const float dx = right ? 206.0f : 0.0f;
        ImGui::SetCursorScreenPos(at(dx, dy - 23));
        const bool clicked =
            ImGui::InvisibleButton(label, {198 * s, 46 * s}, ImGuiButtonFlags_EnableNav);
        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        if (hot)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        draw->AddRectFilled(at(dx, dy - 23), at(dx + 198, dy + 23), hot ? kHover : kField, 2 * s);
        draw->AddRect(at(dx, dy - 23), at(dx + 198, dy + 23), hot ? muted : line, 2 * s);
        text(draw, at(dx + 99, dy), 20 * s, hot ? accent : white, label, kCenter, true);
        return clicked;
    }

    void field(float dy, const char* id, const char* hint, Icon glyph, std::span<char> buf,
               ImGuiInputTextFlags flags = 0) const {
        text(draw, at(0, dy - 17), 16 * s, muted, id, kMiddle, true);
        const auto pos = at(0, dy);
        const auto end = at(kWidth, dy + 52);
        ImGui::SetCursorScreenPos(pos);
        ImGui::SetNextItemWidth(kWidth * s);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {54 * s, 17 * s});
        ImGui::PushStyleColor(ImGuiCol_FrameBg, kField);
        ImGui::PushID(id);
        ImGui::InputTextWithHint("##field", hint, buf.data(), buf.size(),
                                 ImGuiInputTextFlags_AutoSelectAll | flags);
        ImGui::PopID();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        const bool active = ImGui::IsItemActive();
        const ImU32 edge = active ? accent : (ImGui::IsItemHovered() ? muted : line);
        draw->AddRect(pos, end, edge, 2 * s);
        icon(glyph, 26, dy + 26, active ? accent : muted);
        if (!active) {
            draw->AddLine(at(kWidth - 30, dy + 30), at(kWidth - 20, dy + 20), muted, 3 * s);
            draw->AddTriangleFilled(at(kWidth - 33, dy + 33), at(kWidth - 32, dy + 29),
                                    at(kWidth - 29, dy + 32), muted);
        }
    }

    // Only modified settings get a reset target. Reserve the space even
    // on unchanged rows so the thumb and cursor never shift mid-drag.
    bool reset_button(float dy, float height, bool changed) const {
        if (!changed)
            return false;
        constexpr float left = kSettingWidth + 6;
        const auto pos = at(left, dy - height / 2);
        ImGui::SetCursorScreenPos(pos);
        const bool reset = ImGui::InvisibleButton("reset", {(kWidth - left) * s, height * s},
                                                  ImGuiButtonFlags_EnableNav);
        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        if (ImGui::IsItemHovered())
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        draw->AddRectFilled(pos, at(kWidth, dy + height / 2), hot ? kHover : kField, 2 * s);
        text(draw, at((left + kWidth) / 2, dy), 15 * s, hot ? accent : muted, "RESET", kCenter,
             true);
        return reset;
    }

    void slider(float dy, const char* label, float& value, float lo, float hi,
                std::string_view display, float initial) const {
        text(draw, at(0, dy), 21 * s, white, label, kMiddle);
        text(draw, at(kSettingWidth, dy), 22 * s, accent, display, {1, 0.5f}, true);
        ImGui::SetCursorScreenPos(at(0, dy + 15));
        ImGui::SetNextItemWidth(kSettingWidth * s);
        ImGui::PushID(label);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0, 2 * s});
        ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, 9 * s);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(255, 255, 255, 8));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(255, 255, 255, 15));
        const float t = std::clamp((value - lo) / (hi - lo), 0.0f, 1.0f);
        draw->AddRectFilled(at(0, dy + 24), at(kSettingWidth, dy + 28), line);
        draw->AddRectFilled(at(0, dy + 24), at(kSettingWidth * t, dy + 28), accent);
        ImGui::SliderFloat("##value", &value, lo, hi, "",
                           ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput |
                               ImGuiSliderFlags_NoRoundToFormat);
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(2);
        if (reset_button(dy + 10, 36, value != initial))
            value = initial;
        ImGui::PopID();
    }

    // Segments serve both as the category strip and short lists of choices.
    template <class Selection, std::size_t N>
    void segments(float dy, const char* label, Selection& value,
                  const std::array<const char*, N>& options,
                  const Selection* initial = nullptr) const {
        const float left = label ? (N > 3 ? 96.0f : 162.0f) : 0.0f;
        const float width = ((initial ? kSettingWidth : kWidth) - left + 4) / static_cast<float>(N);
        if (label)
            text(draw, at(0, dy), 21 * s, white, label, kMiddle);
        ImGui::PushID(label ? label : "section");
        for (std::size_t i = 0; i < N; ++i) {
            const float dx = left + static_cast<float>(i) * width;
            const ImVec2 corner = at(dx, dy - 18);
            ImGui::SetCursorScreenPos(corner);
            if (ImGui::InvisibleButton(options[i], {(width - 4) * s, 36 * s},
                                       ImGuiButtonFlags_EnableNav))
                value = static_cast<Selection>(i);
            const bool hot = ImGui::IsItemHovered();
            if (hot)
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const bool chosen = static_cast<std::size_t>(value) == i;
            draw->AddRectFilled(corner, at(dx + width - 4, dy + 18),
                                chosen ? accent
                                : hot  ? kHover
                                       : kField,
                                2 * s);
            const float pixels = 18 * s;
            const float measured = measure(pixels, options[i], true).x;
            const float available = (width - 10) * s;
            text(draw, at(dx + width * 0.5f - 2, dy),
                 measured > available ? pixels * available / measured : pixels,
                 chosen ? ink : white, options[i], kCenter, true);
        }
        if (initial && reset_button(dy, 36, value != *initial))
            value = *initial;
        ImGui::PopID();
    }

    void toggle(float dy, const char* label, bool& value, const bool* initial = nullptr) const {
        const float width = initial ? kSettingWidth : kWidth;
        ImGui::SetCursorScreenPos(at(0, dy - 20));
        if (ImGui::InvisibleButton(label, {width * s, 40 * s}, ImGuiButtonFlags_EnableNav))
            value = !value;
        const bool hot = ImGui::IsItemHovered();
        if (hot)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        text(draw, at(0, dy), 21 * s, white, label, kMiddle);
        text(draw, at(width - 66, dy), 17 * s, value ? accent : muted, value ? "ON" : "OFF",
             {1, 0.5f}, true);
        draw->AddRectFilled(at(width - 54, dy - 13), at(width, dy + 13),
                            value ? accent
                            : hot ? kHover
                                  : kField,
                            15 * s);
        draw->AddCircleFilled(at(width - (value ? 13.0f : 41.0f), dy), 9 * s, value ? ink : white);
        if (initial) {
            ImGui::PushID(label);
            if (reset_button(dy, 36, value != *initial))
                value = *initial;
            ImGui::PopID();
        }
    }

    // Give each arrow a separate navigation target, including on a controller.
    std::size_t choice(float dy, const char* label, std::string_view display, std::size_t index,
                       std::size_t count, float width = kWidth) const {
        text(draw, at(0, dy), 21 * s, white, label, kMiddle);
        draw->AddRectFilled(at(104, dy - 22), at(width, dy + 22), kField, 2 * s);
        draw->PushClipRect(at(150, dy - 22), at(width - 46, dy + 22), true);
        text(draw, at((104 + width) * 0.5f, dy), 21 * s, white, display, kCenter, true);
        draw->PopClipRect();
        ImGui::PushID(label);
        for (const float sign : {-1.0f, 1.0f}) {
            const float dx = sign < 0 ? 126.0f : width - 22;
            const auto pos = at(dx - 22, dy - 22);
            ImGui::SetCursorScreenPos(pos);
            if (ImGui::InvisibleButton(sign < 0 ? "prev" : "next", {44 * s, 44 * s},
                                       ImGuiButtonFlags_EnableNav)) {
                // A custom value has no entry in the preset list.
                if (index >= count)
                    index = sign < 0 ? count - 1 : 0;
                else
                    index = (index + (sign < 0 ? count - 1 : 1)) % count;
            }
            if (ImGui::IsItemHovered() || ImGui::IsItemFocused()) {
                draw->AddRectFilled(pos, at(dx + 22, dy + 22), kHover, 2 * s);
            }
            if (ImGui::IsItemHovered())
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            for (const float offset : {-7.0f, 7.0f}) {
                draw->AddLine(at(dx - 4 * sign, dy + offset), at(dx + 3 * sign, dy), accent, 2 * s);
            }
        }
        ImGui::PopID();
        return index;
    }

    // The arrows step by one unit. Drag the centre strip to cross a large
    // range quickly, then use the arrows to fine tune it on any input device.
    int rule_value(float dy, const char* label, int current, int lo, int hi,
                   std::string_view display) const {
        int value =
            lo + static_cast<int>(choice(dy, label, display, static_cast<std::size_t>(current - lo),
                                         static_cast<std::size_t>(hi - lo + 1)));
        ImGui::PushID(label);
        const auto start = at(150, dy - 22);
        ImGui::SetCursorScreenPos(start);
        ImGui::InvisibleButton("range", {208 * s, 44 * s});
        if (ImGui::IsItemHovered())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        if (ImGui::IsItemActive()) {
            const float fraction =
                std::clamp((ImGui::GetMousePos().x - start.x) / (208 * s), 0.0f, 1.0f);
            value = lo + static_cast<int>(std::round(fraction * static_cast<float>(hi - lo)));
        }
        ImGui::PopID();
        const float fraction = static_cast<float>(value - lo) / static_cast<float>(hi - lo);
        draw->AddRectFilled(at(150, dy + 18), at(358, dy + 21), line);
        draw->AddRectFilled(at(150, dy + 18), at(150 + 208 * fraction, dy + 21), accent);
        return value;
    }

    void weapon_rules(float top, RoomSettingsMsg& setup) const {
        if (fixed_weapons(setup.mode)) {
            text(draw, at(0, top), 18 * s, muted, "This mode sets its own weapons.", kMiddle);
            return;
        }
        auto& mask = setup.rules.weapons;
        constexpr std::size_t count = kMaxWeapons + 1;
        const auto current = mask == HouseRules{}.weapons ? std::size_t{0}
                             : std::has_single_bit(mask)
                                 ? static_cast<std::size_t>(std::countr_zero(mask)) + 1
                                 : count;
        const auto label =
            current == 0 ? std::string("All weapons")
            : current == count
                ? std::format("{} allowed", std::popcount(mask))
                : std::format("{} only",
                              current - 1 == kRocketSlot ? "Rocket" : kWeaponLabels[current - 1]);
        const auto selected = choice(top, "Loadout", label, current, count);
        if (selected != current)
            mask = selected == 0 ? HouseRules{}.weapons
                                 : static_cast<std::uint8_t>(1u << (selected - 1));

        for (std::size_t i = 0; i < kWeaponLabels.size(); ++i) {
            const auto bit = static_cast<std::uint8_t>(1u << i);
            const float dx = 102 * static_cast<float>(i % 4);
            const float dy = top + 48 * static_cast<float>(1 + i / 4);
            const auto corner = at(dx, dy - 20);
            ImGui::SetCursorScreenPos(corner);
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::InvisibleButton("weapon", {98 * s, 40 * s}, ImGuiButtonFlags_EnableNav) &&
                mask != bit)
                mask ^= bit;
            const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
            if (ImGui::IsItemHovered())
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const bool enabled = (mask & bit) != 0;
            draw->AddRectFilled(corner, at(dx + 98, dy + 20),
                                enabled ? accent
                                : hot   ? kHover
                                        : kField,
                                2 * s);
            if (hot)
                draw->AddRect(corner, at(dx + 98, dy + 20), white, 2 * s);
            text(draw, at(dx + 49, dy), 18 * s, enabled ? ink : white,
                 i == kRocketSlot ? "Rocket" : kWeaponLabels[i], kCenter, true);
            ImGui::PopID();
        }
        adapt_house_rules(setup.rules, setup.mode);
    }

    void house_rules(RoomSettingsMsg& setup, std::size_t& page, float top) const {
        ImGui::PushID("house");
        segments(top, nullptr, page, std::array{"LIMITS", "MOVE", "DAMAGE", "GUNS", "EXTRAS"});
        auto& rules = setup.rules;
        const float a = top + 48;
        const float b = top + 96;
        const float c = top + 144;
        const auto multiplier = [&](float dy, const char* label, float& factor, int lo, int hi) {
            const int pct = static_cast<int>(std::round(factor * 100.0f));
            const int next = rule_value(dy, label, pct, lo, hi, std::format("{}%", pct));
            if (pct != next)
                factor = static_cast<float>(next) / 100.0f;
        };
        if (page == 0) {
            constexpr std::array names{"Standard",           "Low gravity",  "Hardcore",
                                       "One shot, one kill", "Snipers only", "Custom"};
            const auto current = static_cast<std::size_t>(selected_preset(rules));
            const auto count = names.size() - (fixed_weapons(setup.mode) ? 2u : 1u);
            const auto next = choice(a, "Preset", names[current], current, count);
            if (next != current)
                rules = house_preset(static_cast<HousePreset>(next));
            if (timed_rules(setup.mode))
                rules.time_limit = static_cast<std::uint16_t>(rule_value(
                    b, "Time", rules.time_limit, 10, 1800,
                    std::format("{}:{:02}", rules.time_limit / 60, rules.time_limit % 60)));
            else
                text(draw, at(0, b), 18 * s, muted, "This mode sets its own clock.", kMiddle);
            if (const auto limit = max_score_limit(setup.mode))
                rules.score_limit = static_cast<std::uint16_t>(rule_value(
                    c, round_mode(setup.mode) ? "Rounds" : "Score", rules.score_limit, 0, limit,
                    rules.score_limit ? std::format("First to {}", rules.score_limit)
                                      : "Mode default"));
            else
                text(draw, at(0, c), 18 * s, muted, "This mode sets its own win condition.",
                     kMiddle);
        } else if (page == 1) {
            multiplier(a, "Gravity", rules.gravity_scale, 50, 200);
            multiplier(b, "Speed", rules.speed_scale, 50, 200);
            multiplier(c, "Jump", rules.jump_scale, 50, 200);
        } else if (page == 2) {
            multiplier(a, "Health", rules.health_scale, 10, 150);
            multiplier(b, "Damage", rules.damage_scale, 25, 1000);
            if (offer_headshots(setup.mode, rules.weapons))
                toggle(c, "Headshots only", rules.headshots_only);
            else
                text(draw, at(0, c), 18 * s, muted,
                     setup.mode == MatchMode::Zombies ? "Zombie attacks require body damage."
                                                      : "Launcher kills require body damage.",
                     kMiddle);
        } else if (page == 3) {
            weapon_rules(a, setup);
        } else {
            toggle(a, "Grenades", rules.grenades);
            if (setup.mode == MatchMode::Zombies)
                text(draw, at(0, b), 18 * s, muted, "No killstreak rewards in Zombies.", kMiddle);
            else
                toggle(b, "Killstreak rewards", rules.killstreaks);
            toggle(c, "Hardcore HUD", rules.hardcore);
        }
        ImGui::PopID();
    }

    // Offline competitive modes require an opponent. Zombies also
    // supports a solo run, leaving all three ally slots optional.
    void match_setup(RoomSettingsMsg& setup, std::span<const std::string> maps,
                     std::size_t min_bots, std::size_t humans = 1) const {
        const float top = min_bots ? 238.0f : 290.0f;
        const float step = min_bots ? 58.0f : 48.0f;
        const auto choose_map = [&](const auto& options) {
            const auto map = std::find(options.begin(), options.end(), setup.map);
            const auto index =
                map == options.end() ? 0u : static_cast<std::size_t>(map - options.begin());
            const bool custom = setup.map.starts_with(kCustomMapPrefix);
            const auto selected =
                choice(top, setup.best_of ? "Warmup" : "Map",
                       custom ? "Editor map" : std::filesystem::path(setup.map).stem().string(),
                       custom ? options.size() : index, options.size() + (custom ? 1u : 0u));
            if (selected < options.size())
                setup.map = options[selected];
        };
        if (setup.mode == MatchMode::Zombies)
            choose_map(kZombieMaps);
        else
            choose_map(maps);
        const auto mode = static_cast<std::size_t>(setup.mode);
        setup.mode = static_cast<MatchMode>(
            choice(top + step, "Mode", kModes[mode].menu, mode, kModes.size()));
        if (mode != static_cast<std::size_t>(setup.mode)) {
            adapt_house_rules(setup.rules, setup.mode);
            if (setup.mode == MatchMode::Zombies) {
                setup.map = kZombieMaps.front();
                setup.bots = 0;
                setup.skill = RoomSettingsMsg{}.skill;
            } else if (static_cast<MatchMode>(mode) == MatchMode::Zombies) {
                setup.map = maps.front();
                if (min_bots && !setup.bots)
                    setup.bots = 1;
            }
        }
        if (!series_mode(setup.mode) || setup.map.starts_with(kCustomMapPrefix))
            setup.best_of = 0;
        if (setup.mode != MatchMode::Search)
            setup.overtime = false;
        if (free_for_all(setup.mode) || party_mode(setup.mode))
            setup.pauses = false;
        if (setup.mode == MatchMode::Survival) {
            // Keep the offline count intact for cycling back to another mode.
            if (min_bots == 0) {
                setup.bots = 0;
                setup.skill = RoomSettingsMsg{}.skill;
            }
            const float info = top + 2 * step - 3;
            text(draw, at(0, info), 20 * s, white,
                 min_bots ? "Hold out against waves of bots."
                          : "Survive together against waves of bots.",
                 kMiddle, true);
            text(draw, at(0, info + 31), 17 * s, muted, "A boss joins every fifth wave.", kMiddle);
            text(draw, at(0, info + 57), 17 * s, muted, "Buy equipment between waves.", kMiddle);
            return;
        }
        if (setup.mode == MatchMode::Zombies) {
            const bool offline = min_bots != 0;
            const auto limit = zombie_bot_limit(humans);
            setup.bots = std::min(setup.bots, limit);
            ImGui::BeginDisabled(limit == 0);
            setup.bots = static_cast<std::uint8_t>(
                choice(top + 2 * step, "Bot allies", zombie_bot_label(setup.bots, humans, offline),
                       setup.bots, limit + 1u));
            ImGui::EndDisabled();
            if (setup.bots)
                segments(top + 3 * step, "Skill", setup.skill,
                         std::array{"EASY", "NORMAL", "HARD", "DEADLY"});
            else
                text(draw, at(0, top + 3 * step), 18 * s, muted,
                     humans == 1 ? "Solo gets one automatic self-revive per run."
                                 : "Hold Use to revive a downed teammate.",
                     kMiddle);
            return;
        }
        if (setup.mode == MatchMode::Duel) {
            // A duel seats two. Offline the second seat is a bot; in a private
            // room it is whoever opens the invite link.
            setup.bots = static_cast<std::uint8_t>(min_bots ? 1 : 0);
            if (min_bots)
                segments(top + 2 * step, "Skill", setup.skill,
                         std::array{"EASY", "NORMAL", "HARD", "DEADLY"});
            const float info = top + (min_bots ? 3.0f : 2.0f) * step - 3;
            text(draw, at(0, info), 20 * s, white,
                 min_bots ? "You against one bot." : "You against whoever opens your invite.",
                 kMiddle, true);
            text(draw, at(0, info + 31), 17 * s, muted,
                 std::format("One life. Same gun for both. First to {}.",
                             setup.rules.score_limit ? setup.rules.score_limit
                                                     : default_score_limit(setup.mode)),
                 kMiddle);
            return;
        }
        const int seats = kMaxPlayers - setup.bots;
        const auto count = min_bots == 0
                               ? std::format("{}   ({} human {})", setup.bots, seats,
                                             seats == 1 ? "seat" : "seats")
                               : std::format("{}   ({} players total)", setup.bots, setup.bots + 1);
        setup.bots = static_cast<std::uint8_t>(min_bots + choice(top + 2 * step, "Bots", count,
                                                                 setup.bots - min_bots,
                                                                 kMaxPlayers - min_bots));
        segments(top + 3 * step, "Skill", setup.skill,
                 std::array{"EASY", "NORMAL", "HARD", "DEADLY"});
        if (min_bots && party_mode(setup.mode))
            text(draw, at(0, 453), 17 * s, muted,
                 setup.mode == MatchMode::Infected ? "Survive 3 minutes or turn and hunt."
                                                   : "Three lives. Each kill earns a bullet.",
                 kMiddle);
    }

    void room_rules(RoomSettingsMsg& setup) const {
        toggle(288, "Everyone must ready up", setup.ready_up);
        if (series_mode(setup.mode) && !setup.map.starts_with(kCustomMapPrefix)) {
            constexpr std::array<std::uint8_t, 4> lengths{0, 1, 3, 5};
            std::size_t length = (setup.best_of + 1u) / 2u;
            segments(335, "Best of", length, std::array{"OFF", "1", "3", "5"});
            setup.best_of = lengths[length];
        } else {
            text(draw, at(0, 335), 18 * s, muted, "Series need fixed teams and a rotation map.",
                 kMiddle);
        }
        if (setup.mode == MatchMode::Search)
            toggle(382, "Overtime in pairs of rounds", setup.overtime);
        else
            text(draw, at(0, 382), 18 * s, muted, "Overtime requires Search & Destroy.", kMiddle);
        if (!free_for_all(setup.mode) && !party_mode(setup.mode))
            toggle(429, "Team pauses  /  2 x 60s per map", setup.pauses);
        else
            text(draw, at(0, 429), 18 * s, muted, "Pauses require fixed teams.", kMiddle);
    }

    MenuAction team_actions(NetClient& net, std::size_t& selection) const {
        const auto& state = net.competition();
        const auto& rules = net.room_settings();
        const auto line_text = [&](float dy, float size, ImU32 color, std::string_view label) {
            const float width = measure(size * s, label, true).x;
            text(draw, at(0, dy), size * s * std::min(1.0f, kWidth * s / std::max(width, 1.0f)),
                 color, label, kMiddle, true);
        };
        if (veto_in_progress(state.stage)) {
            const bool mine = state.turn == net.my_team();
            const bool ban = state.stage == SeriesStage::Ban;
            line_text(
                291, 25, accent,
                std::format("{}   /   BEST OF {}", competition_ui::turn(state), rules.best_of));
            line_text(323, 18, white,
                      std::format("You are team {}   /   {} banned   /   {} picked",
                                  team_name(net.my_team()),
                                  state.maps.size() - remaining_maps(state), state.picks.size()));
            std::array<std::uint8_t, kMaxSeriesMaps> maps{};
            std::size_t count = 0;
            for (std::uint8_t i = 0; i < state.maps.size(); ++i)
                if (series_map_available(state, i))
                    maps[count++] = i;
            if (count == 0)
                return MenuAction::None;
            if (selection >= count)
                selection = 0;
            selection = choice(369, "Arena", competition_ui::arena(state.maps[maps[selection]]),
                               selection, count);
            if (!mine) {
                line_text(433, 21, muted, "Waiting for the other team...");
            } else if (button(433, ban ? "BAN MAP" : "PICK MAP", Icon::Play, false, 54)) {
                net.competition_action(CompetitionAction::Map, maps[selection]);
                selection = 0;
            }
            if (!state.picks.empty()) {
                std::string order = "PICKS";
                for (const auto index : state.picks)
                    order += std::format("   /   {}", competition_ui::arena(state.maps[index]));
                line_text(494, 18, muted, order);
            } else {
                line_text(494, 18, muted,
                          ban ? "Teams take turns removing maps."
                              : "Choose the order the maps will be played.");
            }
            return MenuAction::None;
        }

        const auto custom = net.custom_map(rules.map);
        const std::string_view map =
            custom ? std::string_view(custom->name) : competition_ui::arena(rules.map);
        line_text(289, 25, white, std::format("{}   /   {}", map, mode_display(rules.mode).menu));
        if (state.stage == SeriesStage::Playing)
            line_text(323, 18, muted,
                      std::format("MAP {} OF {}   /   {}", state.index + 1, state.picks.size(),
                                  competition_ui::score(state)));
        if (net.match_phase() == MatchPhase::Warmup && rules.ready_up) {
            const bool ready = competition_ui::ready(net, net.my_id());
            line_text(370, 23, accent, competition_ui::ready_count(net));
            if (button(430, ready ? "CANCEL READY" : "READY UP", Icon::Play, false, 54)) {
                net.competition_action(CompetitionAction::Ready);
                return ready ? MenuAction::None : MenuAction::Resume;
            }
            line_text(494, 18, muted, "Play starts when every player is ready.");
        } else if (net.match_phase() == MatchPhase::Playing && rules.pauses) {
            const auto left = state.pauses[static_cast<std::size_t>(net.my_team())];
            if (state.pause_team != kNoPlayer) {
                line_text(370, 23, accent, competition_ui::pause_status(state));
                if (net.paused() && net.room_owner() &&
                    button(430, "UNPAUSE MATCH", Icon::Play, false, 54)) {
                    net.competition_action(CompetitionAction::Resume);
                    return MenuAction::Resume;
                }
            } else {
                line_text(370, 21, accent,
                          std::format("TEAM {}   /   {} OF {} PAUSES LEFT",
                                      team_name(net.my_team()), left, kPausesPerMap));
                if (left && button(430, "CALL PAUSE", Icon::Play, false, 54)) {
                    net.competition_action(CompetitionAction::Pause);
                    return MenuAction::Resume;
                }
            }
            line_text(494, 18, muted,
                      net.paused()                      ? "The host can resume play early."
                      : rules.mode == MatchMode::Search ? "Pauses last 60s and begin at round end."
                                                        : "Pauses last 60s and begin immediately.");
        } else {
            line_text(374, 20, accent,
                      net.match_phase() == MatchPhase::Playing ? "The match is still live"
                      : state.stage == SeriesStage::Finished ? "Series over. Waiting for the host."
                                                             : "The host controls match settings.");
        }
        return MenuAction::None;
    }

    void hud_options(HudSettings& hud, HudEditor& editor) const {
        segments(251, nullptr, editor.page, std::array{"SIZE", "POSITION", "COLOURS"});
        const HudSettings defaults;
        if (editor.page == 0) {
            slider(302, "HUD scale", hud.scale, 0.75f, 1.5f,
                   std::format("{:.0f}%", hud.scale * 100), defaults.scale);
            slider(365, "Opacity", hud.opacity, 0.3f, 1.0f,
                   std::format("{:.0f}%", hud.opacity * 100), defaults.opacity);
            toggle(448, "Minimal HUD", hud.minimal, &defaults.minimal);
            toggle(502, "FPS, ping and loss", hud.performance, &defaults.performance);
            text(draw, at(0, 552), 17 * s, muted, "Small screens limit the largest panels.",
                 kMiddle);
        } else if (editor.page == 1) {
            constexpr std::array elements{"VITALS", "EQUIPMENT", "HOTBAR", "OBJECTIVES", "MINIMAP"};
            static_assert(elements.size() == kHudElementCount);
            editor.element =
                choice(309, "Move", elements[editor.element], editor.element, elements.size());
            auto& offset = hud.positions[editor.element];
            ImGui::PushID(static_cast<int>(editor.element));
            slider(368, "Horizontal", offset.x, -100.0f, 100.0f, std::format("{:+.0f}%", offset.x),
                   0.0f);
            slider(437, "Vertical", offset.y, -100.0f, 100.0f, std::format("{:+.0f}%", offset.y),
                   0.0f);
            ImGui::PopID();
            text(draw, at(0, 512), 17 * s, muted, "Slide right to move right or down.", kMiddle);
            text(draw, at(0, 541), 17 * s, muted, "Movement stops at the safe area for each panel.",
                 kMiddle);
        } else {
            const auto pick = [&](float dy, const char* label, std::uint8_t& value,
                                  std::uint8_t initial, const auto& labels) {
                value = static_cast<std::uint8_t>(
                    choice(dy, label, labels[value], value, labels.size(), kSettingWidth));
                ImGui::PushID(label);
                if (reset_button(dy, 42, value != initial))
                    value = initial;
                ImGui::PopID();
            };
            pick(309, "Teams", hud.team_palette, defaults.team_palette, kTeamPalettes);
            draw->AddCircleFilled(at(72, 309), 7 * s,
                                  hud_tint(palette_tint(Team::A, hud.team_palette)));
            draw->AddCircleFilled(at(90, 309), 7 * s,
                                  hud_tint(palette_tint(Team::B, hud.team_palette)));
            text(draw, at(0, 361), 17 * s, muted, "HIT MARKERS", kMiddle, true);
            const auto marker = [&](float dy, const char* label, std::uint8_t& value,
                                    std::uint8_t initial) {
                pick(dy, label, value, initial, kHitColours);
                draw->AddCircleFilled(at(89, dy), 8 * s, hud_tint(hitmarker_colour(value)));
            };
            marker(404, "Hit", hud.hit_colour, defaults.hit_colour);
            marker(468, "Head", hud.head_colour, defaults.head_colour);
            marker(532, "Kill", hud.kill_colour, defaults.kill_colour);
        }
    }

    void settings(Settings& prefs, SettingsTab& section, HudEditor& editor, bool touch,
                  ProfileEditor& profile, bool lobby, std::optional<RankTier> tier) const {
        title("SETTINGS", 143, 67);
        segments(205, nullptr, section,
                 std::array{"GENERAL", "DISPLAY", "GRAPHICS", "GAMEPAD", "MAP", "HUD", "AUDIO",
                            "PROFILE"});
        if (section != SettingsTab::Profile)
            profile = {};
        Settings defaults;
        if (touch)
            apply_touch_defaults(defaults);
        ImGui::PushID(static_cast<int>(section));
        switch (section) {
            case SettingsTab::General:
                if (touch) {
                    slider(247, "Touch sensitivity", prefs.touch_sensitivity, 0.1f, 3.0f,
                           std::format("{:.2f}x", prefs.touch_sensitivity),
                           defaults.touch_sensitivity);
                } else {
                    slider(247, "Mouse sensitivity", prefs.sensitivity, 0.0002f, 0.02f,
                           std::format("{:.4f}", prefs.sensitivity), defaults.sensitivity);
                }
                slider(297, "Aim sensitivity", prefs.ads_multiplier, 0.1f, 2.0f,
                       std::format("{:.2f}x", prefs.ads_multiplier), defaults.ads_multiplier);
                slider(347, "Scoped sensitivity", prefs.scoped_multiplier, 0.1f, 2.0f,
                       std::format("{:.2f}x", prefs.scoped_multiplier), defaults.scoped_multiplier);
                toggle(397, "Invert Y axis", prefs.invert_y, &defaults.invert_y);
                segments(437, "Aim down sights", prefs.toggle_aim, std::array{"HOLD", "TOGGLE"},
                         &defaults.toggle_aim);
                segments(477, "Crouch", prefs.toggle_crouch, std::array{"HOLD", "TOGGLE"},
                         &defaults.toggle_crouch);
                toggle(517, "Auto sprint", prefs.auto_sprint, &defaults.auto_sprint);
                toggle(557, "Auto switch on empty", prefs.auto_switch, &defaults.auto_switch);
                break;
            case SettingsTab::Display:
                slider(259, "Field of view", prefs.fov_degrees, 50.0f, 120.0f,
                       std::format("{:.0f}°", prefs.fov_degrees), defaults.fov_degrees);
                segments(335, "Crosshair", prefs.crosshair_style,
                         std::array{"CROSS", "DOT", "CIRCLE"}, &defaults.crosshair_style);
                segments(390, "Colour", prefs.crosshair_colour,
                         std::array{"WHITE", "GREEN", "CYAN", "YELLOW", "RED"},
                         &defaults.crosshair_colour);
                slider(441, "Crosshair size", prefs.crosshair_size, 0.5f, 3.0f,
                       std::format("{:.2f}x", prefs.crosshair_size), defaults.crosshair_size);
                // Preview the actual HUD shape, including its outline against dark scenery.
                {
                    const auto center = at(kWidth - 37, 137);
                    draw->AddCircleFilled(center, 37 * s, kField);
                    draw->AddCircle(center, 37 * s, line);
                    Settings preview = prefs;
                    preview.crosshair_size *= s;
                    draw_reticle(*draw, center, 7 * s, 1.0f, preview);
                }
                text(draw, at(0, 505), 17 * s, muted,
                     "Change teams and hit markers in HUD / Colours.", kMiddle);
                toggle(551, "Visual sound cues", prefs.sound_cues, &defaults.sound_cues);
                break;
            case SettingsTab::Graphics: {
                constexpr std::array quality{"OFF", "LOW", "HIGH"};
                segments(256, "Ambient occlusion", prefs.ao, quality, &defaults.ao);
                segments(302, "Shadows", prefs.shadows, quality, &defaults.shadows);
                segments(348, "Fog", prefs.fog, quality, &defaults.fog);
                toggle(394, "Bloom", prefs.bloom, &defaults.bloom);
                toggle(438, "Anti-aliasing (FXAA)", prefs.fxaa, &defaults.fxaa);
                draw->AddLine(at(0, 466), at(kWidth, 466), line);
                slider(490, "Render scale", prefs.render_scale, 0.5f, 1.0f,
                       std::format("{:.0f}%", prefs.render_scale * 100), defaults.render_scale);
                text(draw, at(0, 552), 17 * s, muted,
                     "Lower the render scale for a higher frame rate.", kMiddle);
                break;
            }
            case SettingsTab::Gamepad:
                slider(259, "Look speed", prefs.pad_sensitivity, 45.0f, 540.0f,
                       std::format("{:.0f}°/s", prefs.pad_sensitivity), defaults.pad_sensitivity);
                slider(326, "Response curve", prefs.pad_curve, 1.0f, 3.0f,
                       std::format("{:.2f}", prefs.pad_curve), defaults.pad_curve);
                slider(393, "Inner deadzone", prefs.pad_inner, 0.0f, 0.4f,
                       std::format("{:.0f}%", prefs.pad_inner * 100), defaults.pad_inner);
                slider(460, "Outer deadzone", prefs.pad_outer, 0.0f, 0.3f,
                       std::format("{:.0f}%", prefs.pad_outer * 100), defaults.pad_outer);
                toggle(535, "Swap move and look sticks", prefs.pad_swap_sticks,
                       &defaults.pad_swap_sticks);
                break;
            case SettingsTab::Map:
                toggle(263, "Show minimap", prefs.minimap, &defaults.minimap);
                segments(320, "Orientation", prefs.minimap_rotate, std::array{"NORTH UP", "ROTATE"},
                         &defaults.minimap_rotate);
                slider(372, "Map size", prefs.minimap_size, 0.75f, 1.5f,
                       std::format("{:.0f}%", prefs.minimap_size * 100), defaults.minimap_size);
                slider(442, "Zoom", prefs.minimap_zoom, 0.5f, 2.0f,
                       std::format("{:.2f}x", prefs.minimap_zoom), defaults.minimap_zoom);
                draw->AddLine(at(0, 500), at(kWidth, 500), line);
                text(draw, at(0, 531), 17 * s, muted,
                     prefs.minimap_rotate ? "Your view always points up on the map."
                                          : "The map stays still as you turn.",
                     kMiddle);
                text(draw, at(0, 559), 17 * s, muted, "Zoom out to see more of the arena.",
                     kMiddle);
                break;
            case SettingsTab::Hud:
                hud_options(prefs.hud, editor);
                break;
            case SettingsTab::Audio: {
                const auto volume = [&](float dy, const char* label, float Settings::* member) {
                    slider(dy, label, prefs.*member, 0.0f, 1.0f,
                           std::format("{:.0f}%", prefs.*member * 100), defaults.*member);
                };
                volume(259, "Master volume", &Settings::volume);
                draw->AddLine(at(0, 310), at(kWidth, 310), line);
                volume(334, "Effects volume", &Settings::effects_volume);
                volume(392, "Voice chat volume", &Settings::voice_volume);
                volume(450, "Music volume", &Settings::music_volume);
                volume(508, "Announcer volume", &Settings::announcer_volume);
                text(draw, at(0, 566), 17 * s, muted,
                     "Music gets quieter during voice chat and announcements.", kMiddle);
                break;
            }
            case SettingsTab::Profile:
                profile.draw(draw, at(0, 0), kWidth, s, prefs, lobby, tier);
                break;
        }
        ImGui::PopID();
        if (section != SettingsTab::Profile && button(608, "RESTORE DEFAULTS", Icon::Back))
            reset_preferences(prefs, touch);
    }

    template <typename T>
    void binding_row(float dy, float height, T action, std::optional<T>& capture, Settings& prefs,
                     std::string_view label, const char* prompt, bool changed,
                     bool connected = true) const {
        const float half = height * 0.5f;
        const auto conflict = prefs.conflict(action);
        ImGui::PushID(static_cast<int>(action));
        ImGui::BeginDisabled(!connected);
        ImGui::SetCursorScreenPos(at(0, dy - half));
        if (ImGui::InvisibleButton("bind", {kSettingWidth * s, height * s},
                                   ImGuiButtonFlags_EnableNav))
            capture = action;
        const bool hot = ImGui::IsItemHovered();
        if (hot)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const bool waiting = capture == action;
        draw->AddLine(at(0, dy - half), at(kWidth, dy - half), line);
        if (hot || waiting)
            draw->AddRectFilled(at(0, dy - half), at(kSettingWidth, dy + half), kHover);
        text(draw, at(0, dy), 19 * s, white, action_name(action), kMiddle);
        if (conflict && !waiting) {
            const auto other = std::format("Also {}", action_name(*conflict));
            const float width = measure(15 * s, other).x;
            const float available =
                std::max(0.0f, (kSettingWidth - 122) * s - measure(19 * s, action_name(action)).x);
            text(draw, at(kSettingWidth - 112, dy),
                 width > available ? 15 * s * available / width : 15 * s, danger, other, {1, 0.5f});
        }
        draw->AddRectFilled(at(kSettingWidth - 100, dy - 12), at(kSettingWidth, dy + 12),
                            waiting ? accent : kField, 2 * s);
        text(draw, at(kSettingWidth - 50, dy), 17 * s,
             waiting    ? ink
             : conflict ? danger
                        : accent,
             waiting ? prompt : label, kCenter, true);
        ImGui::EndDisabled();
        if (reset_button(dy, height - 2, changed))
            prefs.reset_binding(action);
        ImGui::PopID();
    }

    void touch_controls() const {
        title("CONTROLS", 143, 67);
        text(draw, at(0, 214), 22 * s, white, "Left stick to move. Full tilt to sprint.", kMiddle);
        text(draw, at(0, 247), 22 * s, white, "Drag on the right or on Fire to look.", kMiddle);
        draw->AddLine(at(0, 280), at(kWidth, 280), line);
        const auto key = [&](float dx, float dy, TouchButton button, const char* label) {
            draw_touch_button(*draw, button, at(dx + 23, dy), 22 * s, false);
            text(draw, at(dx + 56, dy), 21 * s, white, label, kMiddle);
        };
        key(0, 318, TouchButton::Fire, "Hold to fire");
        key(210, 318, TouchButton::Aim, "Aim / stab");
        key(0, 374, TouchButton::Jump, "Jump");
        key(210, 374, TouchButton::Crouch, "Crouch / slide");
        key(0, 430, TouchButton::Reload, "Reload");
        key(210, 430, TouchButton::Cycle, "Next weapon");
        key(0, 486, TouchButton::Use, "Use / buy");
        key(210, 486, TouchButton::Grenade, "Frag grenade");
        key(0, 542, TouchButton::Streak, "Use streak");
        key(210, 542, TouchButton::Scoreboard, "Scoreboard");
        key(0, 598, TouchButton::Menu, "Menu");
    }

    void controls(Settings& prefs, int& section, std::optional<Action>& capture,
                  std::optional<PadAction>& pad_capture, bool connected) const {
        title("CONTROLS", 143, 67);
        segments(205, nullptr, section, std::array{"PLAYER", "COMBAT", "WEAPONS", "GAMEPAD"});
        if (section == 3) {
            const char* hint = pad_capture ? "Press a gamepad button. Escape cancels."
                               : connected ? "Select an action to change its binding."
                                           : "Connect a gamepad to change bindings.";
            text(draw, at(0, 245), 17 * s, pad_capture ? accent : muted, hint, kMiddle);
            ImGui::PushID("gamepad");
            const auto initial = Settings::default_pad_bindings();
            float dy = 272;
            for (std::size_t i = 0; i < kPadActionCount; ++i) {
                const auto action = static_cast<PadAction>(i);
                binding_row(dy, 25, action, pad_capture, prefs, binding_name(prefs.pad_bindings[i]),
                            "PRESS BUTTON", prefs.pad_bindings[i] != initial[i], connected);
                dy += 26;
            }
            if (button(608, "RESET GAMEPAD BINDINGS", Icon::Back))
                prefs.pad_bindings = Settings::default_pad_bindings();
            ImGui::PopID();
            return;
        }
        constexpr Action player[]{
            Action::Forward, Action::Back,   Action::Left,       Action::Right, Action::Jump,
            Action::Sprint,  Action::Crouch, Action::Scoreboard, Action::Chat,  Action::NextClass};
        constexpr Action combat[]{Action::Fire,    Action::Aim,        Action::Reload,
                                  Action::Grenade, Action::Tactical,   Action::Use,
                                  Action::Streak,  Action::PushToTalk, Action::Ping,
                                  Action::PingAlt, Action::Spray};
        constexpr Action weapons[]{Action::Weapon1, Action::Weapon2, Action::Weapon3,
                                   Action::Weapon4, Action::Weapon5, Action::Weapon6,
                                   Action::Weapon7, Action::Weapon8, Action::LastWeapon,
                                   Action::Smoke,   Action::Flash};
        const std::span<const Action> rows = section == 0   ? std::span<const Action>(player)
                                             : section == 1 ? std::span<const Action>(combat)
                                                            : std::span<const Action>(weapons);
        text(draw, at(0, 248), 17 * s, capture ? accent : muted,
             capture ? "Press a key or mouse button. Escape cancels."
                     : "Select an action to change its binding.",
             kMiddle);
        const float step = rows.size() > 10 ? 28.0f : 31.0f;
        const auto initial = Settings::default_bindings();
        float dy = 276;
        for (const Action action : rows) {
            const auto index = static_cast<std::size_t>(action);
            binding_row(dy, step - 1, action, capture, prefs, binding_name(prefs.bindings[index]),
                        "PRESS KEY", prefs.bindings[index] != initial[index]);
            dy += step;
        }
        if (button(608, "RESET BINDINGS", Icon::Back))
            prefs.bindings = Settings{}.bindings;
    }
};

void background(ImDrawList* draw, const eng::Texture2D* art, ImVec2 size, bool dim) {
    const ImVec2 origin{};
    if (art) {
        const float w = static_cast<float>(art->width());
        const float h = static_cast<float>(art->height());
        const float fit = std::max(size.x / w, size.y / h);
        const ImVec2 offset{(size.x - w * fit) * 0.7f, (size.y - h * fit) * 0.19f};
        // The arena texture sampler repeats at its edges. Inset the UVs
        // by one texel to keep the opposite edge out of the lobby.
        draw->AddImage(art->id(), offset, {offset.x + w * fit, offset.y + h * fit}, {1 / w, 1 / h},
                       {1 - 1 / w, 1 - 1 / h});
        // Keep the form legible on portrait and ultrawide displays as the art crops.
        const float edge = std::clamp(size.y * 0.64f, size.x * 0.36f, size.x);
        const ImU32 shade = IM_COL32(5, 11, 19, 172);
        draw->AddRectFilledMultiColor(origin, {edge, size.y}, shade, 0, 0, shade);
        // Dust passing through the backlight, confined to the open space
        // between the menu and the player portrait.
        const float time = static_cast<float>(ImGui::GetTime());
        if (size.x > 1.4f * size.y) {
            for (int i = 0; i < 30; ++i) {
                const float seed = static_cast<float>(i);
                const float phase =
                    std::fmod(seed * 0.37f + time * (0.026f + 0.009f * std::sin(seed)), 1.0f);
                const float x = 0.486f + 0.09f * std::sin(seed * 2.4f) + 0.025f * phase;
                const int opacity = static_cast<int>(125 * std::sin(phase * 3.14159f));
                draw->AddCircleFilled({x * size.x, (0.96f - phase * 0.86f) * size.y},
                                      (1.1f + 0.5f * std::sin(seed)) * scale(),
                                      IM_COL32(255, 218, 144, opacity), 8);
            }
        }
    }
    if (!art || dim || size.x < size.y * 1.25f) {
        draw->AddRectFilled(origin, size, IM_COL32(5, 11, 19, art && !dim ? 130 : 165));
    }
    const ImU32 dark = IM_COL32(5, 11, 19, 220);
    draw->AddRectFilledMultiColor(origin, {size.x, size.y * 0.23f}, dark, dark, 0, 0);
    draw->AddRectFilledMultiColor({0, size.y * 0.77f}, size, 0, 0, dark, dark);
}

void logo(const Column& bar, bool compact) {
    for (float x : {0.0f, 10.0f, 20.0f}) {
        bar.draw->AddQuadFilled(bar.at(x + 9, 25), bar.at(x + 16, 25), bar.at(x + 7, 55),
                                bar.at(x, 55), accent);
    }
    if (compact)
        return;
    // Shear just the three glyphs to align them with the three painted strokes.
    const int start = bar.draw->VtxBuffer.Size;
    text(bar.draw, bar.at(38, 39), 49 * bar.s, white, "FPS", kMiddle, true);
    for (int i = start; i < bar.draw->VtxBuffer.Size; ++i) {
        auto& pos = bar.draw->VtxBuffer[i].pos;
        pos.x += (40 * bar.s - pos.y) * 0.3f;
    }
}

}  // namespace

Menu::Menu(const std::filesystem::path& assets, const Settings& preferences) {
#if defined(__EMSCRIPTEN__)
    maps_ = web_map_names();
#else
    // Directory order is unspecified, so sort before choosing the default.
    std::error_code error;
    for (std::filesystem::directory_iterator it(assets / "maps", error), end; !error && it != end;
         it.increment(error)) {
        if (it->path().extension() == ".glb" && it->is_regular_file(error))
            maps_.push_back("maps/" + it->path().filename().string());
    }
    std::sort(maps_.begin(), maps_.end());
#endif
    // Neither the showcase nor the Surf ramps belong in matches or room votes.
    std::erase_if(
        maps_, [](const auto& path) { return path == "maps/showcase.glb" || is_surf_map(path); });
    for (const auto name : kZombieMaps)
        std::erase(maps_, name);
    if (!maps_.empty())
        bots_.map = maps_.front();
    preferences.restore_match(bots_, maps_);
    int width = 0;
    int height = 0;
    const auto filename = (assets / "ui/lobby.jpg").string();
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
        stbi_load(filename.c_str(), &width, &height, nullptr, 4), stbi_image_free);
    if (pixels) {
        const auto count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4;
        art_ = eng::Texture2D::from_pixels(width, height, {pixels.get(), count}, false);
    } else {
        eng::log::warn("Lobby art unavailable, using the arena view");
    }
}

void Menu::update_room(const RoomInfoMsg& info, std::string invite) {
    if (feedback_ == Feedback::Pending) {
        feedback_ = same_settings(draft_, info.settings) ? Feedback::Applied : Feedback::Rejected;
    }
    if (feedback_ != Feedback::Rejected) {
        room_tab_ =
            info.settings.ready_up || info.settings.best_of ? RoomTab::Team : RoomTab::Setup;
        veto_choice_ = 0;
    }
    room_ = info;
    // Keep the code in Join with code after a drop, including for the host.
    if (valid_room_code(info.code)) {
        code_.fill(0);
        std::copy(info.code.begin(), info.code.end(), code_.begin());
    }
    draft_ = info.settings;
    house_tab_ = 0;
    invite_ = std::move(invite);
}

void Menu::leave_room() {
    room_ = {};
    feedback_ = Feedback::Ready;
    copied_until_ = 0;
    invite_.clear();
}

bool Menu::back() {
    if (capturing()) {
        capture_.reset();
        pad_capture_.reset();
        return true;
    }
    if (page_ == Page::Preview) {
        page_ = Page::Bots;
        return true;
    }
    if (page_ == Page::Classes && classes_.back())
        return true;
    if (page_ == Page::Play) {
        return false;
    }
    reset();
    return true;
}

const char* Menu::page_name(bool paused) const {
    switch (page_) {
        case Page::Challenges:
            return challenges_.achievements ? "achievements" : "challenges";
        case Page::Settings:
            if (preferences_ == SettingsTab::Hud)
                return "settings-hud";
            return preferences_ == SettingsTab::Audio ? "settings-audio" : "settings";
        case Page::Controls:
            return "controls";
        case Page::Classes:
            return "classes";
        case Page::Cosmetics:
            return "cosmetics";
        case Page::Library:
            return "library";
        case Page::Players:
            return players_.admin_open() ? "admin" : "report";
        case Page::Confirm:
            return "confirm";
        case Page::Bots:
            return "bots";
        case Page::Surf:
            return "surf-courses";
        case Page::JoinRoom:
            return "join-room";
        case Page::History:
            return "history";
        case Page::Party:
            return "party";
        case Page::Preview:
            return "preview";
        case Page::Recent:
            return "recent";
        case Page::TutorialOffer:
            return "tutorial-offer";
        case Page::TutorialComplete:
            return "tutorial-complete";
        case Page::Play:
            if (paused && !room_.code.empty())
                return "room";
            return paused ? "pause" : "lobby";
    }
    return "";
}

MenuAction Menu::draw(const MenuStatus& status, Settings& settings, std::span<char> name,
                      std::span<char> address, const eng::InputState& input) {
    const auto display = ImGui::GetIO().DisplaySize;
    if (display.x < 1 || display.y < 1) {
        return MenuAction::None;
    }
    const float s = std::min({scale(), display.x / 520, display.y / 720});
    const bool lobby = status.context == MenuContext::Lobby;
    // Direct joins and connection errors take precedence over the first-run offer.
    if (status.context == MenuContext::TutorialComplete)
        page_ = Page::TutorialComplete;
    else if (lobby && page_ == Page::Play && status.message.empty() && status.attempts == 0 &&
             offer_tutorial(settings))
        page_ = Page::TutorialOffer;
    const bool tutorial = page_ == Page::TutorialOffer || page_ == Page::TutorialComplete;
    auto profile_tier = lobby ? last_tier_ : std::optional<RankTier>{};
    if (status.net && !status.net->spectator()) {
        const auto& players = status.net->players();
        const auto me = players.find(status.net->my_id());
        if (me != players.end() && me->second.xp) {
            profile_tier = me->second.tier;
            last_tier_ = profile_tier;
        }
    }
    const bool joining = status.context == MenuContext::Connecting;
    const bool has_challenges = status.context == MenuContext::Match && status.net &&
                                status.net->challenges().progress().has_value();
    if (page_ == Page::Challenges && !has_challenges)
        reset();
    MenuAction action = MenuAction::None;
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(display);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##menu", nullptr,
                 ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::SetWindowFontScale(s);
    auto* draw = ImGui::GetWindowDrawList();
    const float margin = std::min(display.x * 0.064f, 100 * s);
    const Column bar{draw, margin, 0, s};
    const Column body{draw, margin, display.y * 0.5f - 360 * s, s};
    background(draw, (lobby || joining) && art_ ? &*art_ : nullptr, display,
               page_ == Page::Confirm || joining);
    // Capture begins on release of a row. Consume the next press before
    // drawing any widgets so a mouse binding cannot also activate a tab.
    const bool was_capturing = capturing();
    if (capture_) {
        // A controller can navigate onto a keyboard binding. Make it
        // possible to leave that row without a keyboard connected.
        if (input.was_pressed(eng::PadButton::B)) {
            capture_.reset();
        } else if (const auto binding = pressed_binding(input)) {
            settings.bindings[static_cast<std::size_t>(*capture_)] = *binding;
            capture_.reset();
        }
    }
    if (pad_capture_) {
        if (!input.gamepad_connected()) {
            pad_capture_.reset();
        } else if (const auto button = pressed_pad_button(input)) {
            settings.pad_bindings[static_cast<std::size_t>(*pad_capture_)] = *button;
            pad_capture_.reset();
        }
    }
    ImGui::BeginDisabled(was_capturing);
    const bool players_tab = status.context == MenuContext::Match && status.net &&
                             (!status.net->spectator() || status.net->moderation().admin());
    if (page_ == Page::Players && !players_tab)
        reset();
    const bool narrow = display.x < (players_tab ? 1040.0f : 990.0f) * s;
    logo(bar, narrow);
    draw->AddLine(bar.at(0, 80), {display.x - margin, 80 * s}, line);
    if (page_ != Page::Confirm && !joining && !tutorial) {
        const auto tab = [&](float center, float width, const char* label, Page page) {
            ImGui::SetCursorScreenPos(bar.at(center - width * 0.5f, 6));
            if (ImGui::InvisibleButton(label, {width * s, 74 * s}, ImGuiButtonFlags_EnableNav)) {
                if (page_ == Page::Recent)
                    theater.cancel();
                if (page == Page::Players && page_ != page)
                    players_ = {};
                if (page == Page::Cosmetics && page_ != page)
                    cosmetics_ = {};
                if (page == Page::Classes && page_ != page)
                    classes_ = {};
                page_ = page;
            }
            const bool hot = ImGui::IsItemHovered();
            if (hot) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            }
            const bool selected =
                page_ == page ||
                ((page_ == Page::Bots || page_ == Page::Surf || page_ == Page::JoinRoom ||
                  page_ == Page::Recent || page_ == Page::Challenges) &&
                 page == Page::Play);
            if (selected) {
                const float half = width * 0.43f;
                draw->AddRectFilledMultiColor(bar.at(center - half, 12), bar.at(center + half, 80),
                                              0, 0, IM_COL32(255, 207, 69, 38),
                                              IM_COL32(255, 207, 69, 38));
                draw->AddRectFilled(bar.at(center - half, 77), bar.at(center + half, 81), accent);
            }
            text(draw, bar.at(center, 40), (narrow ? (players_tab ? 15 : 16) : 23) * s,
                 selected ? accent
                 : hot    ? white
                          : muted,
                 label, kCenter, true);
        };
        // A live session can use the space normally reserved for Quit.
        if (narrow && players_tab) {
            tab(70, 60, "SESSION", Page::Play);
            tab(135, 70, "SETTINGS", Page::Settings);
            tab(207, 74, "CONTROLS", Page::Controls);
            tab(275, 62, "CLASSES", Page::Classes);
            tab(345, 78, "COSMETICS", Page::Cosmetics);
            tab(419, 68, "PLAYERS", Page::Players);
        } else {
            // At 520 logical pixels the compact logo and tabs leave room for Quit.
            tab(narrow ? 71.0f : 176.0f, narrow ? 60.0f : 102.0f, lobby ? "PLAY" : "SESSION",
                Page::Play);
            tab(narrow ? 138.0f : 299.0f, narrow ? 72.0f : 128.0f, "SETTINGS", Page::Settings);
            tab(narrow ? 214.0f : 435.0f, narrow ? 78.0f : 132.0f, "CONTROLS", Page::Controls);
            tab(narrow ? 289.0f : 563.0f, narrow ? 68.0f : 116.0f, "CLASSES", Page::Classes);
            tab(narrow ? 367.0f : 700.0f, narrow ? 84.0f : 144.0f, "COSMETICS", Page::Cosmetics);
            if (players_tab)
                tab(840, 120, "PLAYERS", Page::Players);
        }
#if !defined(__EMSCRIPTEN__)
        if (lobby) {
            const float right = (display.x - 2 * margin) / s;
            ImGui::SetCursorScreenPos(bar.at(right - (narrow ? 42 : 86), 14));
            if (ImGui::InvisibleButton("quit", {(narrow ? 42 : 86) * s, 52 * s},
                                       ImGuiButtonFlags_EnableNav)) {
                if (page_ == Page::Recent)
                    theater.cancel();
                page_ = Page::Confirm;
            }
            const bool hot = ImGui::IsItemHovered();
            if (hot) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            }
            bar.icon(Icon::Power, right - 12, 40, hot ? danger : white);
            if (!narrow) {
                text(draw, bar.at(right - 34, 40), 18 * s, hot ? danger : white, "QUIT", {1, 0.5f},
                     true);
            }
        }
#endif
    }
    if (page_ != Page::Settings)
        profile_ = {};
    ImGui::PushID(static_cast<int>(page_));
    const float detail_width = std::min(520.0f, (display.x - 2 * margin) / s - 452);
    const bool wide = detail_width >= 375;
    const auto history = [&](ImVec2 origin, float width) {
        const auto code = draw_lobby_history(origin, width, s, settings);
        if (valid_room_code(code)) {
            code_.fill(0);
            std::copy(code.begin(), code.end(), code_.begin());
            page_ = Page::JoinRoom;
        }
    };
    if (joining) {
        body.title("CONNECTING", 304, 70);
        text(draw, body.at(0, 365), 20 * s, muted, status.message, kMiddle);
        const bool greeting =
            status.net && status.net->state() == NetClient::State::AwaitingWelcome;
        text(draw, body.at(0, 244), 17 * s, accent,
             greeting ? "02   /   JOIN MATCH" : "01   /   OPEN CONNECTION", kMiddle, true);
        draw->AddRectFilled(body.at(0, 395), body.at(kWidth, 399), line);
        draw->AddRectFilled(body.at(0, 395), body.at(greeting ? 305.0f : 101.0f, 399), accent);
        if (body.button(467, "CANCEL", Icon::Back)) {
            action = MenuAction::Leave;
        }
    } else if (tutorial) {
        const bool complete = page_ == Page::TutorialComplete;
        body.icon(Icon::Practice, 13, 178, accent);
        text(draw, body.at(40, 178), 20 * s, accent,
             complete ? "TUTORIAL COMPLETE" : "PRACTICE RANGE   /   2 MINUTES", kMiddle, true);
        body.title(complete ? "READY TO PLAY" : "WELCOME", 233, 74);
        text(draw, body.at(0, 293), 22 * s, white,
             complete ? "Join an offline match with five easy bots."
                      : "Learn to move, shoot and plant a bomb.",
             kMiddle);
        text(draw, body.at(0, 323), 19 * s, muted,
             complete ? "This match won't affect your stats."
                      : "Skip anytime or replay from the lobby.",
             kMiddle);
        if (body.button(395, complete ? "PLAY VS BOTS" : "START TUTORIAL", Icon::Play, true)) {
            action = complete ? MenuAction::TutorialBots : MenuAction::Tutorial;
            reset();
        }
        ImGui::SetItemDefaultFocus();
        if (body.button(474, complete ? "RETURN TO LOBBY" : "SKIP FOR NOW", Icon::Back)) {
            if (complete)
                action = MenuAction::Leave;
            reset();
        }
    } else if (page_ == Page::Confirm) {
        body.title(lobby ? "QUIT GAME?" : "LEAVE SESSION?", 278, 68);
        if (body.button(371, "CANCEL", Icon::Back, true)) {
            reset();
        }
        if (body.button(450,
                        lobby            ? "QUIT GAME"
                        : status.testing ? "RETURN TO EDITOR"
                                         : "RETURN TO LOBBY",
                        Icon::Power)) {
            action = lobby ? MenuAction::Quit : MenuAction::Leave;
        }
    } else if (page_ == Page::Challenges) {
        body.title("CHALLENGES", 119, 54);
        body.segments(197, nullptr, challenges_.achievements,
                      std::array{"DAILY + WEEKLY", "ACHIEVEMENTS"});
        const auto& players = status.net->players();
        const bool solo = std::none_of(players.begin(), players.end(), [&](const auto& entry) {
            return entry.first != status.net->my_id() && !entry.second.bot;
        });
        const auto pages =
            challenges_.draw(body.at(0, 0), s, *status.net->challenges().progress(), solo);
        if (pages) {
            if (body.half_button(618, false, "PREVIOUS"))
                challenges_.page = (challenges_.page + pages - 1) % pages;
            if (body.half_button(618, true, "NEXT"))
                challenges_.page = (challenges_.page + 1) % pages;
        }
    } else if (page_ == Page::Controls && status.touch) {
        body.touch_controls();
    } else if (page_ == Page::Controls) {
        body.controls(settings, controls_, capture_, pad_capture_, input.gamepad_connected());
    } else if (page_ == Page::Settings) {
        body.settings(settings, preferences_, hud_editor_, status.touch, profile_, lobby,
                      profile_tier);
        if (profile_.restored)
            last_tier_.reset();
    } else if (page_ == Page::Classes) {
        if (classes_.draw(body.at(0, 0), s, status, settings))
            action = MenuAction::FiringRange;
    } else if (page_ == Page::Library && status.context == MenuContext::Match && status.net) {
        switch (library_.draw(body.at(0, 0), s, *status.net)) {
            case LibraryChoice::Back:
                reset();
                break;
            case LibraryChoice::Bots:
                action = MenuAction::LibraryBots;
                break;
            case LibraryChoice::Private:
                draft_ = library_.setup();
                feedback_ = Feedback::Pending;
                reset();
                action = MenuAction::ApplySettings;
                break;
            case LibraryChoice::None:
                break;
        }
    } else if (page_ == Page::Players && players_tab) {
        players_.draw(body.at(0, 0), s, *status.net);
    } else if (page_ == Page::Cosmetics) {
        body.title("COSMETICS", 143, 62);
        auto kind = cosmetics_.picker.kind();
        body.segments(205, nullptr, kind, std::array{"WEAPON SKINS", "EMBLEMS", "SPRAYS"});
        cosmetics_.picker.select(kind);
        cosmetics_.draw(body.at(0, 0), s, status.net, settings);
    } else if (page_ == Page::Recent && lobby) {
        body.title("RECENT MATCHES", 133, 56);
        if (theater.library(body.x, body.y, s)) {
            reset();
            action = MenuAction::Replay;
        } else {
            if (body.half_button(615, false, "BACK"))
                reset();
            if (body.half_button(615, true, "REFRESH"))
                theater.refresh(address.data());
        }
    } else if (page_ == Page::History && lobby) {
        history(body.at(0, 95), kWidth);
        if (body.half_button(630, false, "BACK"))
            reset();
    } else if (page_ == Page::Preview && lobby) {
        draw_map_preview(body.at(0, 95), kWidth, s, bots_.map);
        if (body.half_button(630, false, "BACK"))
            page_ = Page::Bots;
    } else if (page_ == Page::Surf && lobby) {
        body.title("SURF", 132, 66);
        text(draw, body.at(kWidth, 143), 17 * s, muted, "SOLO   /   CHOOSE A COURSE", {1, 0.5f},
             true);
        float row = 236;
        for (const auto& course : kSurfCourses) {
            if (body.course_button(row, course)) {
                select_surf(course.path);
                reset();
                action = MenuAction::Surf;
            }
            row += 98;
        }
        if (body.button(row, "BACK", Icon::Back))
            reset();
    } else if (page_ == Page::Bots && lobby) {
        if (wide)
            draw_map_preview(body.at(452, 112), detail_width, s, bots_.map);
        body.title("PLAY VS BOTS", 143, 67);
        body.segments(191, nullptr, bots_tab_, std::array{"MATCH", "HOUSE RULES"});
        if (maps_.empty()) {
            text(draw, body.at(0, 300), 20 * s, danger, "No maps found in assets/maps.", kMiddle);
        } else {
            if (bots_tab_ == 0)
                body.match_setup(bots_, maps_, 1);
            else
                body.house_rules(bots_, house_tab_, 238);
            if (bots_tab_ != 0 || (!party_mode(bots_.mode) && bots_.mode != MatchMode::Duel))
                text(draw, body.at(0, 453), 17 * s, muted,
                     "Offline match   /   No leaderboard stats", kMiddle);
            if (body.button(510, "START MATCH", Icon::Play, true)) {
                reset();
                action = MenuAction::Bots;
            }
        }
        if (body.half_button(589, false, "BACK"))
            reset();
        if (!wide && body.half_button(589, true, "PREVIEW MAP"))
            page_ = Page::Preview;
    } else if (page_ == Page::JoinRoom && lobby) {
        body.title("JOIN WITH CODE", 206, 61);
        body.field(289, "ROOM CODE", "ABCD", Icon::Server, code_,
                   ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_CharsNoBlank);
        const bool valid = valid_room_code(room_code());
        text(draw, body.at(0, 365), 18 * s, valid || !code_.front() ? muted : danger,
             "Enter four letters, excluding I and O.", kMiddle);
        if (body.button(434, "JOIN ROOM", Icon::Play, true) && valid) {
            action = MenuAction::JoinRoom;
            reset();
        }
        if (body.button(510, "BACK", Icon::Back))
            reset();
    } else if (lobby) {
        // The browser server list occupies the right side of the lobby.
#if defined(__EMSCRIPTEN__)
        constexpr bool inline_history = false;
#else
        const bool inline_history = wide;
#endif
        if (inline_history)
            history(body.at(452, 112), detail_width);
        if (status.message.empty() || status.attempts != 0) {
            if (settings.last_match && body.half_button(636, false, "PLAY AGAIN")) {
                RoomSettingsMsg saved;
                if (settings.restore_match(saved, maps_)) {
                    bots_ = saved;
                    action = MenuAction::Bots;
                } else {
                    page_ = Page::Bots;
                }
            }
            if (!inline_history && body.half_button(636, true, "PLAYERS + ROOMS"))
                page_ = Page::History;
        }
        body.title("LOBBY", 119, 55);
        if (body.half_button(119, true, "TUTORIAL")) {
            // A player can also start here while a connection error defers the offer.
            settings.tutorial_offered = true;
            action = MenuAction::Tutorial;
        }
        body.field(173, "PLAYER NAME", "player", Icon::Player, name);
        body.field(255, "SERVER ADDRESS", "Enter a server address", Icon::Server, address);
#if !defined(__EMSCRIPTEN__)
        const auto endpoint = desktop_endpoint(address.data());
        const bool encrypted = endpoint && endpoint->transport == DesktopTransport::SecureWebSocket;
        const char* route = !endpoint   ? "CHECK ADDRESS"
                            : encrypted ? "WSS   /   ENCRYPTED"
                            : endpoint->transport == DesktopTransport::Enet
                                ? "LAN ENET   /   UNENCRYPTED"
                                : "WS   /   UNENCRYPTED";
        text(draw, body.at(kWidth, 238), 16 * s, encrypted ? accent : danger, route, {1, 0.5f},
             true);
#endif
        if (body.button(349, "QUICK PLAY", Icon::Play, true))
            action = MenuAction::Join;
        if (body.half_button(415, false, "CREATE PRIVATE"))
            action = MenuAction::CreateRoom;
        if (body.half_button(415, true, "SURF")) {
            page_ = Page::Surf;
            action = MenuAction::CancelRetry;
        }
        if (body.half_button(471, true, "MAP LIBRARY"))
            action = MenuAction::Library;
        if (body.half_button(471, false, "JOIN WITH CODE")) {
            page_ = Page::JoinRoom;
            action = MenuAction::CancelRetry;
        }
        if (body.half_button(527, false, "PLAY VS BOTS")) {
            page_ = Page::Bots;
            action = MenuAction::CancelRetry;
        }
        if (body.half_button(527, true, "RECENT MATCHES")) {
            page_ = Page::Recent;
            theater.refresh(address.data());
            action = MenuAction::CancelRetry;
        }
        if (body.half_button(583, false, "OFFLINE PRACTICE"))
            action = MenuAction::Practice;
        if (body.half_button(583, true, "MAP EDITOR"))
            action = MenuAction::Edit;
        if (!status.message.empty() && status.attempts == 0) {
            const auto pos = body.at(0, 614);
            draw->AddText(ImGui::GetFont(), 17 * s, pos, danger, status.message.data(),
                          status.message.data() + status.message.size(), kWidth * s);
        }
    } else if (page_ == Page::Party && status.context == MenuContext::Match && status.net) {
        auto& net = *status.net;
        body.title(net.party().in_lobby ? "PARTY LOBBY" : "PARTY", 130, 56);
        if (wide)
            draw_map_preview(body.at(452, 112), detail_width, s, room_.settings.map);
        const bool timed = net.has_match_state() && net.match_seconds() &&
                           ((status.phase == MatchPhase::Warmup && !room_.settings.ready_up &&
                             !veto_in_progress(net.competition().stage)) ||
                            (status.phase == MatchPhase::Ended && !room_.settings.best_of));
        const auto notice = net.party().in_lobby ? (room_.owner ? "START WHEN YOUR PARTY IS READY"
                                                                : "WAITING FOR HOST")
                            : timed ? std::format("ESTIMATED START   /   {}s", net.match_seconds())
                            : status.phase == MatchPhase::Playing ? "MATCH IN PROGRESS"
                            : status.phase == MatchPhase::Ended   ? "MATCH COMPLETE"
                                                                  : "WAITING FOR PLAYERS";
        text(draw, body.at(0, 177), 17 * s, accent, notice, kMiddle, true);
        std::size_t index = 0;
        for (const auto& member : net.party().members) {
            const auto player =
                std::find_if(net.players().begin(), net.players().end(),
                             [&](const auto& item) { return item.second.peer == member.peer; });
            if (player == net.players().end())
                continue;
            const float x = index < 8 ? 0.0f : 206.0f;
            const float y = 211 + 27 * static_cast<float>(index % 8);
            ++index;
            const auto& label = player->second.name;
            const float width = measure(18 * s, label, true).x;
            const float font = width > 130 * s ? 18 * s * 130 * s / width : 18 * s;
            text(draw, body.at(x, y), font, white, label, kMiddle, true);
            text(draw, body.at(x + 194, y), 15 * s, member.ready ? accent : muted,
                 member.ready ? "READY" : "WAIT", {1, 0.5f}, true);
        }
        if (index == 0)
            text(draw, body.at(0, 217), 19 * s, muted, "Join the party to share your ready status.",
                 kMiddle);
        const bool joined = net.in_party();
        if (body.half_button(452, false,
                             !joined             ? "JOIN PARTY"
                             : net.party_ready() ? "CANCEL READY"
                                                 : "READY"))
            net.party_action(joined ? PartyAction::Ready : PartyAction::Join);
        if (body.half_button(452, true,
                             ImGui::GetTime() < copied_until_ ? "COPIED" : "COPY PARTY LINK")) {
            copy_text(invite_ + "&party=1", "Copy this party invitation");
            copied_until_ = ImGui::GetTime() + 2.0;
        }
        if (joined && body.half_button(508, false, "LEAVE PARTY"))
            net.party_action(PartyAction::Leave);
        if (joined && room_.owner && status.phase == MatchPhase::Ended && !room_.settings.best_of &&
            body.half_button(508, true, net.party().in_lobby ? "START MATCH" : "PLAY AGAIN"))
            net.party_action(PartyAction::PlayAgain);
        if (joined && room_.owner) {
            if (body.half_button(564, false, party_exit_ ? "CONFIRM EXIT" : "LEAVE TOGETHER")) {
                if (party_exit_)
                    net.party_action(PartyAction::LeaveTogether);
                party_exit_ = !party_exit_;
            }
            if (party_exit_ && body.half_button(564, true, "CANCEL"))
                party_exit_ = false;
        }
        if (body.half_button(623, false, "ROOM"))
            reset();
        if (body.half_button(623, true, net.party().in_lobby ? "RESULTS" : "RESUME"))
            action = MenuAction::Resume;
    } else if (status.context == MenuContext::Match && !room_.code.empty() && status.net) {
        text(draw, body.at(0, 108), 17 * s, accent,
             room_.owner ? "PRIVATE MATCH   /   HOST" : "PRIVATE MATCH", kMiddle, true);
        body.title("ROOM  " + room_.code, 147, 51);
        ImGui::SetCursorScreenPos(body.at(271, 126));
        if (ImGui::InvisibleButton("copy", {133 * s, 42 * s}, ImGuiButtonFlags_EnableNav)) {
            copy_text(invite_, "Copy this invitation");
            copied_until_ = ImGui::GetTime() + 2.0;
        }
        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        if (hot)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        draw->AddRectFilled(body.at(271, 126), body.at(404, 168), hot ? kHover : kField, 2 * s);
        text(draw, body.at(338, 147), 19 * s, accent,
             ImGui::GetTime() < copied_until_ ? "COPIED" : "COPY LINK", kCenter, true);
        ImGui::BeginDisabled(!room_.settings.spectators);
        if (body.half_button(192, true, "COPY WATCH LINK")) {
            auto link = invite_;
            if (auto key = link.find("?room="); key != std::string::npos)
                link.replace(key, 6, "?watch=");
            copy_text(link, "Copy this spectator link");
            copied_until_ = ImGui::GetTime() + 2.0;
        }
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!room_.owner || feedback_ == Feedback::Pending);
        if (body.half_button(192, false,
                             room_.settings.spectators ? "WATCHING ON" : "WATCHING OFF")) {
            draft_ = room_.settings;
            draft_.spectators = !draft_.spectators;
            feedback_ = Feedback::Pending;
            action = MenuAction::ApplySettings;
        }
        ImGui::EndDisabled();

        const auto& state = status.net->competition();
        // Once teams have picked the order, show team controls even on
        // a drawn opener replayed at index zero with a 0-0 score.
        const bool locked = state.stage == SeriesStage::Playing;
        const bool editing =
            room_.owner && status.phase != MatchPhase::Playing && !locked && !maps_.empty();
        if (wide)
            draw_map_preview(body.at(452, 112), detail_width, s,
                             editing ? draft_.map : room_.settings.map);
        if (editing) {
            if (status.phase == MatchPhase::Warmup &&
                (room_.settings.ready_up || veto_in_progress(state.stage))) {
                body.segments(241, nullptr, room_tab_,
                              std::array{"SETUP", "RULES", "HOUSE", "TEAM"});
            } else {
                if (room_tab_ == RoomTab::Team)
                    room_tab_ = RoomTab::Setup;
                body.segments(241, nullptr, room_tab_, std::array{"SETUP", "RULES", "HOUSE"});
            }
        }
        if (editing && room_tab_ != RoomTab::Team) {
            const bool pending = feedback_ == Feedback::Pending;
            ImGui::BeginDisabled(pending);
            const auto& players = status.net->players();
            const auto humans = static_cast<std::size_t>(std::count_if(
                players.begin(), players.end(),
                [](const auto& entry) { return !entry.second.bot && !entry.second.name.empty(); }));
            if (room_tab_ == RoomTab::Setup)
                body.match_setup(draft_, maps_, 0, humans);
            else if (room_tab_ == RoomTab::House)
                body.house_rules(draft_, house_tab_, 288);
            else
                body.room_rules(draft_);
            if (feedback_ == Feedback::Applied && !same_settings(draft_, room_.settings))
                feedback_ = Feedback::Ready;
            if (draft_.best_of)
                text(draw, body.at(305, 478), 17 * s, muted, "Teams choose maps", kCenter);
            else if (draft_.mode != MatchMode::Zombies &&
                     body.half_button(478, true, "SEND EDITOR MAP"))
                action = MenuAction::UploadMap;
            const bool restart = state.stage == SeriesStage::Finished && draft_.best_of;
            const bool full =
                draft_.mode == MatchMode::Zombies && humans + draft_.bots > kMaxZombiePlayers;
            ImGui::BeginDisabled(full);
            if (body.half_button(478, false,
                                 pending   ? "SAVING..."
                                 : restart ? "NEW SERIES"
                                           : "APPLY SETTINGS")) {
                feedback_ = Feedback::Pending;
                action = MenuAction::ApplySettings;
            }
            ImGui::EndDisabled();
            ImGui::EndDisabled();
            const bool rejected = feedback_ == Feedback::Rejected || feedback_ == Feedback::Invalid;
            text(draw, body.at(0, 516), 17 * s, full || rejected ? danger : muted,
                 full                             ? "Zombies has eight seats, including bot allies."
                 : feedback_ == Feedback::Invalid ? "Check editor validation and supported modes."
                 : rejected ? "Settings declined. Check the map and free seats."
                 : feedback_ == Feedback::Applied         ? "Settings applied."
                 : pending                                ? "Waiting for the server..."
                 : !same_settings(draft_, room_.settings) ? "Apply changes before resuming."
                 : restart                     ? "Start a new series or turn off Best of in Rules."
                 : room_tab_ == RoomTab::House ? "Drag a value or use the arrows to adjust it."
                 : draft_.mode == MatchMode::Zombies ? "Friends who join mid-run play next round."
                 : draft_.best_of ? "Only the warmup map is set by the host."
                                  : "Send the current editor draft or choose an arena.",
                 kMiddle);
        } else {
            const auto team_action = body.team_actions(*status.net, veto_choice_);
            if (team_action != MenuAction::None)
                action = team_action;
        }
        const char* resume = status.phase == MatchPhase::Ended ? "VIEW RESULTS"
                             : status.net->paused()            ? "BACK TO MATCH"
                                                               : "RESUME";
        if (body.half_button(565, true, "MAP LIBRARY"))
            open_library(*status.net);
        if (body.half_button(565, false, resume))
            action = MenuAction::Resume;
        if (body.half_button(625, false, "RETURN TO LOBBY"))
            page_ = Page::Confirm;
        if (body.half_button(625, true, "PARTY")) {
            party_exit_ = false;
            open_party();
        }
    } else {
        const bool live = status.context == MenuContext::Match;
        body.title(live                                    ? "MATCH MENU"
                   : status.context == MenuContext::Replay ? "REPLAY"
                                                           : "PAUSED",
                   237, 76);
        text(draw, body.at(0, 299), 20 * s, live ? accent : muted,
             live                                    ? "The match is still live"
             : status.context == MenuContext::Replay ? "Playback suspended"
             : status.context == MenuContext::Bots   ? "Bot match paused"
                                                     : "Offline practice",
             kMiddle);
        if (body.button(371, "RESUME", Icon::Play, true)) {
            action = MenuAction::Resume;
        }
        if (has_challenges && body.button(450, "CHALLENGES", Icon::Practice)) {
            challenges_ = {};
            page_ = Page::Challenges;
        }
        if (live && status.net &&
            body.button(has_challenges ? 588.0f : 519.0f, "MAP LIBRARY", Icon::Server))
            open_library(*status.net);
        if (body.button(has_challenges ? 519.0f : 450.0f,
                        status.testing ? "RETURN TO EDITOR" : "RETURN TO LOBBY", Icon::Back)) {
            page_ = Page::Confirm;
        }
    }

    ImGui::PopID();
    const Column footer{draw, margin, display.y - 62 * s, s};
    draw->AddLine(footer.at(0, 0), {display.x - margin, footer.y}, line);
    if (lobby && status.attempts > 0) {
        const bool lost = status.retry == RetryKind::Temporary;
        const bool mismatch = status.retry == RetryKind::Incompatible;
        const auto title = lost       ? "Connection lost"
                           : mismatch ? "Incompatible version"
                                      : "Server updating";
        const auto retry = std::format("Retry {} in {:.0f}s", status.attempts,
                                       std::ceil(std::max(status.retry_seconds, 0.0f)));
        const auto detail = lost ? std::format("{}   /   {:.0f}s left", retry,
                                               std::ceil(std::max(0.0, status.retry_remaining)))
                                 : retry;
#if defined(__EMSCRIPTEN__)
        const auto head = mismatch ? "Incompatible version / Reload" : title;
#else
        const auto head = mismatch ? "Incompatible version / Update client" : title;
#endif
        const float font =
            std::min(16 * s, 16 * s * 240 * s / std::max(1.0f, measure(16 * s, head, true).x));
        text(draw, footer.at(0, 18), font, accent, head, kMiddle, true);
        text(draw, footer.at(0, 40), 16 * s, white, detail, kMiddle);
        const auto link = [&](float dx, const char* label) {
            ImGui::SetCursorScreenPos(footer.at(dx, 10));
            const bool pressed =
                ImGui::InvisibleButton(label, {90 * s, 40 * s}, ImGuiButtonFlags_EnableNav);
            text(draw, footer.at(dx + 45, 30), 17 * s, ImGui::IsItemHovered() ? accent : white,
                 label, kCenter, true);
            return pressed;
        };
        if (link(228, "CANCEL")) {
            action = MenuAction::CancelRetry;
        }
#if defined(__EMSCRIPTEN__)
        if (!lost && link(320, "RELOAD")) {
            action = MenuAction::Reload;
        }
#endif
    } else {
        const auto hint = [&](float dx, std::string_view key, std::string_view label) {
            const float w = measure(15 * s, key, true).x / s + 18;
            draw->AddRect(footer.at(dx, 19), footer.at(dx + w, 43), line, 3 * s);
            text(draw, footer.at(dx + w * 0.5f, 31), 15 * s, white, key, kCenter, true);
            text(draw, footer.at(dx + w + 10, 31), 16 * s, muted, label, kMiddle);
        };
        const bool gamepad = input.gamepad_connected();
        if (status.touch) {
            text(draw, footer.at(0, 31), 19 * s, muted,
                 (page_ == Page::Challenges || page_ == Page::Players || page_ == Page::Library)
                     ? "Tap Session to go back"
                     : "Left side to move    /    Right side to look",
                 kMiddle);
        } else if (tutorial) {
            hint(0, gamepad ? "B" : "ESC", lobby ? "Skip" : "Lobby");
        } else if (capturing()) {
            hint(0, gamepad && capture_ ? "B" : "ESC", "Cancel");
        } else if (joining || page_ != Page::Play || !lobby) {
            hint(0, gamepad ? "B" : "ESC",
                 joining               ? "Cancel"
                 : page_ == Page::Play ? "Resume"
                                       : "Back");
        } else {
            hint(0, gamepad ? "D-PAD" : "TAB", "Navigate");
        }
        if (!status.touch && !capturing())
            hint(145, gamepad ? "A" : "ENTER", "Select");
        text(draw, {display.x - margin, footer.at(0, 31).y}, 15 * s, muted, eng::version_string(),
             {1, 0.5f}, true);
    }
    ImGui::EndDisabled();
    ImGui::End();
    ImGui::PopStyleVar(2);
    return action;
}

}  // namespace game
