#pragma once

#include <algorithm>
#include <cstddef>

#include <glm/glm.hpp>

#include "game/client/hud_settings.h"
#include "game/client/settings.h"
#include "game/client/touch.h"
#include "game/shared/weapon.h"

namespace game {

struct HudRect {
    float x = 0, y = 0, w = 0, h = 0;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    float center() const { return x + w / 2; }
};

struct HudLayout {
    HudRect vitals, armor, equipment, streak, reward, hotbar;
    HudRect objectives, performance, map, feed;
    float inventory_scale = 0;
    float score_scale = 0;
    bool stacked = false;
};

// A saved percentage is relative to the room on that side of the anchor.
// A resize can temporarily leave a control no travel without changing its save.
inline float hud_offset(float anchor, float offset, float lo, float hi) {
    hi = std::max(lo, hi);
    anchor = std::clamp(anchor, lo, hi);
    return anchor +
           (offset < 0 ? anchor - lo : hi - anchor) * std::clamp(offset / 100, -1.0f, 1.0f);
}

inline HudLayout hud_layout(glm::vec2 display, float scale, const Settings& settings, bool touch,
                            std::size_t slots = kMaxWeapons) {
    HudLayout layout;
    if (display.x <= 0 || display.y <= 0 || scale <= 0)
        return layout;
    const auto& hud = settings.hud;
    const float requested = scale * hud.scale;
    const float h = display.y;
    // Keep HUD reading distances close to a 16:9 display on ultrawide monitors.
    const float width = std::min(display.x, 2.2f * h);
    const float left = (display.x - width) * 0.5f;
    const float right = display.x - left;
    const bool portrait = display.x <= h;
    const auto controls = touch_layout(display);
    const auto& menu = controls.buttons[static_cast<std::size_t>(TouchButton::Menu)];
    const float menu_top = menu.center.y - menu.radius;
    // Search has the widest objective, Survival the tallest. Leave space for
    // both dimensions even when a mode only draws a single score row.
    // Leave the rightmost use/aim columns clear when a phone is wide
    // enough to fit the header between them and the map.
    const bool center_lane = touch && display.x >= h * 1.65f;
    const float top_band = !touch     ? h * 0.30f
                           : portrait ? menu_top * 0.97f
                                      : h * (center_lane ? 0.28f : 0.205f);
    const float header = hud.performance ? 27.0f : 0.0f;
    const float score =
        std::min({requested, width / (center_lane ? 1100.0f : 400.0f), top_band / (117 + header)});
    layout.score_scale = score;
    const float gap = score * 6;
    const float half = 184 * score;
    const float margin = std::min(16 * score, width * 0.03f);
    const auto& objectives = hud.position(HudElement::Objectives);
    const float side = std::min(width * 0.22f, width / 2 - half - margin);
    const float cx = hud_offset(
        display.x / 2, objectives.x, left + margin + side + half,
        std::min(right - margin - side - half, (center_lane ? display.x * 0.67f : right) - half));
    const float y = hud_offset(13 * score, objectives.y, gap, top_band - (109 + header) * score);
    layout.objectives = {cx - half, y + header * score, 2 * half, 109 * score};
    if (hud.performance)
        layout.performance = {cx - 110 * score, y, 220 * score, 24 * score};

    if (settings.minimap && !hud.minimal) {
        // Prefer the left of the score. Portrait stacks the map below the
        // menu buttons, above the stick, and away from the shop shortcut.
        float x0 = left + margin, x1 = layout.objectives.x - gap;
        float y0 = 12 * score, y1 = touch ? menu_top - gap : h * 0.44f;
        const bool below = x1 - x0 < 92 * score || portrait;
        if (below) {
            y0 = layout.objectives.bottom() + gap;
            y1 = h * 0.44f;
            x1 = display.x * 0.45f;
            if (touch) {
                y0 = std::max(y0, menu.center.y + menu.radius + gap);
                y1 = controls.stick_center.y - controls.stick_radius - gap;
                x0 = std::max(x0, std::min(display.x, h) * 0.11f + gap);
            }
        }
        const float diameter =
            std::min({160 * requested * settings.minimap_size, x1 - x0, y1 - y0});
        if (diameter > 0) {
            const auto& pos = hud.position(HudElement::Map);
            layout.map = {hud_offset(x0, pos.x, below ? x0 : left + gap, x1 - diameter),
                          hud_offset(y0, pos.y, below ? y0 : gap, y1 - diameter), diameter,
                          diameter};
        }
    }

    // Kill feed and challenge notices share the space on the right of the
    // score. In portrait move below it, beside the map, between action rows.
    const float feed_right = right - margin;
    const float beside_score = std::max(layout.objectives.right(), layout.map.right()) + gap;
    const bool below_score = feed_right - beside_score < 232 * score;
    float feed_left = beside_score;
    float feed_top = 14 * score;
    float feed_bottom = touch ? 0.205f * h : 0.60f * h;
    if (below_score) {
        feed_left = std::max(layout.map.right(), display.x * 0.34f) + gap;
        feed_top = layout.objectives.bottom() + gap;
        if (touch) {
            const auto& use = controls.buttons[static_cast<std::size_t>(TouchButton::Use)];
            const auto& fire = controls.buttons[static_cast<std::size_t>(TouchButton::Fire)];
            feed_top = std::max(feed_top, use.center.y + use.radius + score);
            feed_bottom = fire.center.y - fire.radius - score;
        }
    }
    layout.feed = {feed_left, feed_top, feed_right - feed_left,
                   std::max(0.0f, feed_bottom - feed_top)};

    // Reserve the complete lower strip below the lowest touch target.
    // Landscape can put a ready streak beside the meter. In portrait the
    // cards get their own row under health and ammunition.
    const float lower = h * (touch ? 0.21f : 0.39f);
    const float wide = std::min(width / 993, lower / (touch ? 120.0f : 145.0f));
    const float narrow = std::min(width / 480, lower / 186);
    const float s = std::min(requested, std::max(wide, narrow));
    layout.inventory_scale = s;
    layout.stacked = width < 992 * s;
    const auto& hp = hud.position(HudElement::Vitals);
    const auto& ammo = hud.position(HudElement::Equipment);
    const float plate = 216 * s;
    const float pad = 12 * s;
    const float bottom = h - (layout.stacked ? 63 : 22) * s;
    const float min_y = h - lower;
    const float middle = layout.stacked ? 4 * s : 258 * s;
    const float hp_x = hud_offset(left + 22 * s, hp.x, left + pad, display.x / 2 - middle - plate);
    const float ammo_x =
        hud_offset(right - 238 * s, ammo.x, display.x / 2 + middle, right - pad - plate);
    const float hp_y =
        hud_offset(bottom - 68 * s, hp.y, min_y + 26 * s, bottom - (layout.stacked ? 66 : 58) * s);
    const bool beside = touch && !layout.stacked;
    const float ammo_y = hud_offset(bottom - 68 * s, ammo.y, min_y + (beside ? 30 : 55) * s,
                                    bottom - (layout.stacked ? 66 : 58) * s);
    layout.vitals = {hp_x, hp_y, plate, 68 * s};
    layout.armor = {hp_x, hp_y - 26 * s, plate, 22 * s};
    layout.equipment = {ammo_x, ammo_y, plate, 68 * s};
    layout.streak = {ammo_x, ammo_y - 30 * s, plate, 26 * s};
    layout.reward = {ammo_x - (beside ? 220 * s : 0.0f), ammo_y - (beside ? 30 : 55) * s, plate,
                     23 * s};
    if (!hud.minimal && slots) {
        const auto& pos = hud.position(HudElement::Hotbar);
        const float x0 = layout.stacked ? left + pad : layout.vitals.right() + 10 * s;
        const float x1 = layout.stacked ? right - pad : layout.equipment.x - 10 * s;
        const float w = std::min(x1 - x0, static_cast<float>(slots) * 116 * s);
        const float x = hud_offset((x0 + x1 - w) / 2, pos.x, x0, x1 - w);
        if (layout.stacked) {
            const float top = std::max(layout.vitals.bottom(), layout.equipment.bottom()) + 3 * s;
            layout.hotbar = {x, hud_offset(h - 58 * s, pos.y, top, h - 52 * s), w, 50 * s};
        } else {
            const float top = beside ? layout.reward.bottom() + 3 * s : min_y;
            layout.hotbar = {x, hud_offset(bottom - 68 * s, pos.y, top, h - 80 * s), w, 68 * s};
        }
    }
    return layout;
}

}  // namespace game
