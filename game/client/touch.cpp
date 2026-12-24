#include "game/client/touch.h"

#include <algorithm>
#include <cstddef>
#include <numbers>

#include "game/client/stick.h"
#include "game/shared/weapon.h"

namespace game {

namespace {

constexpr std::size_t index(TouchButton button) {
    return static_cast<std::size_t>(button);
}

}  // namespace

TouchLayout touch_layout(glm::vec2 display, TouchKit kit) {
    TouchLayout layout;
    if (kit == TouchKit::Shop) {
        // Keep the centre for the shop.
        const float radius = 0.05f * std::min(display.x, display.y);
        layout.buttons[index(TouchButton::Menu)] = {{radius * 1.2f, display.y * 0.5f}, radius};
        layout.buttons[index(TouchButton::Scoreboard)] = {
            {display.x - radius * 1.2f, display.y * 0.5f}, radius};
        return layout;
    }
    // Leave a clear strip above the ammo HUD and an open drag area beside
    // the reticle. Limit radii on narrower screens so targets stay separate.
    const float unit = std::min(display.y, 0.65f * display.x);
    layout.stick_center = {display.x * 0.17f, display.y * 0.61f};
    layout.stick_radius = 0.16f * unit;
    const auto place = [&](TouchButton button, float x, float y, float radius = 0.063f) {
        layout.buttons[index(button)] = {{display.x * x, display.y * y}, unit * radius};
    };
    // In landscape the map sits above this row. Keep the same hit targets
    // when the player hides or resizes the map.
    const float row = display.x > display.y ? 0.36f : 0.22f;
    place(TouchButton::Menu, 0.06f, row);
    place(TouchButton::Scoreboard, 0.16f, row);
    if (kit == TouchKit::Standard)
        place(TouchButton::Streak, 0.26f, row);
    if (kit == TouchKit::Standard || kit == TouchKit::Survivor)
        place(TouchButton::Grenade, 0.94f, 0.30f);
    if (kit != TouchKit::Infected && kit != TouchKit::GunGame)
        place(TouchButton::Cycle, 0.73f, 0.71f);
    if (kit == TouchKit::Standard || kit == TouchKit::GunGame)
        place(TouchButton::Use, 0.715f, 0.30f);
    place(TouchButton::Aim, 0.825f, 0.275f);
    if (kit != TouchKit::Infected && kit != TouchKit::Chamber)
        place(TouchButton::Reload, 0.72f, 0.50f);
    place(TouchButton::Fire, 0.86f, 0.49f, 0.09f);
    place(TouchButton::Crouch, 0.84f, 0.72f);
    place(TouchButton::Jump, 0.945f, 0.69f);
    return layout;
}

TouchCircle minimap_layout(glm::vec2 display, float scale, float size, bool touch) {
    if (display.x <= 0 || display.y <= 0 || scale <= 0 || size <= 0)
        return {};

    const float gap = 8 * scale;
    const float preferred = std::min(160 * scale, display.y * (touch ? 0.23f : 0.35f)) * size;
    float left = 16 * scale;
    float top = 12 * scale;
    float right = display.x * 0.45f;
    float bottom = display.y - 130 * scale;  // Health, ammo and stacked slots.
    const auto controls = touch_layout(display);
    const auto& menu = controls.buttons[index(TouchButton::Menu)];

    // draw_feed reserves 398 units plus a 22-unit margin on the right.
    // In portrait, allow a challenge notice and five rows below the score.
    const float feed = display.x - 420 * scale - gap;
    if (feed < left + 80 * scale) {
        top = (122 + 60 + 5 * 34) * scale + gap;
        if (touch) {
            top = std::max(top, menu.center.y + menu.radius + gap);
            const float stick_top = controls.stick_center.y - controls.stick_radius - gap;
            if (stick_top >= top + 80 * scale) {
                bottom = std::min(bottom, stick_top);
                const auto shop = touch_layout(display, TouchKit::Shop);
                const auto& access = shop.buttons[index(TouchButton::Menu)];
                left = access.center.x + access.radius + gap;
            } else {
                left = controls.stick_center.x + controls.stick_radius + gap;
            }
        }
    } else {
        right = std::min(right, feed);
        if (touch)
            bottom = std::min(bottom, menu.center.y - menu.radius - gap);
        // Search has the widest objective strip. On a narrow window use
        // the space below it when that gives more room for the map.
        const float strip = display.x * 0.5f - 184 * scale - gap;
        const float below = 120 * scale + gap;
        if (strip - left < std::min(preferred, bottom - below))
            top = below;
        else
            right = std::min(right, strip);
    }

    const float diameter = std::min({preferred, right - left, bottom - top});
    if (diameter <= 0)
        return {};
    const float radius = diameter * 0.5f;
    return {{left + radius, top + radius}, radius};
}

glm::vec2 touch_stick(glm::vec2 offset, float radius) {
    // Ignore fingertip jitter without shifting the 90% sprint threshold.
    const float distance = glm::length(offset);
    if (radius <= 0.0f || distance <= 0.12f * radius)
        return {};
    return offset / std::max(distance, radius);
}

glm::vec2 touch_drag(glm::vec2 delta, float height, float sensitivity) {
    if (height <= 0.0f)
        return {};
    // Equal physical travel on either axis turns the same angle. Finger
    // motion is already a displacement, independent of the render rate.
    return glm::vec2{delta.x, -delta.y} * (std::numbers::pi_v<float> * sensitivity / height);
}

std::size_t TouchInput::hit_test(glm::vec2 point) const {
    for (std::size_t i = 0; i < layout.buttons.size(); ++i) {
        const auto& circle = layout.buttons[i];
        if (circle.radius > 0 && glm::distance(point, circle.center) <= circle.radius)
            return i;
    }
    return point.x < display_.x * 0.5f ? kMove : kLook;
}

bool TouchInput::held(TouchButton button) const {
    return fingers_[index(button)].has_value();
}

bool TouchInput::ranking_drag() const {
    const auto slot = index(TouchButton::Scoreboard);
    const auto& circle = layout.buttons[slot];
    return fingers_[slot] &&
           glm::distance(fingers_[slot]->position, circle.center) > 1.5f * circle.radius;
}

void TouchInput::update(const eng::InputState& input, glm::vec2 display, float sensitivity,
                        bool class_picker, TouchKit kit) {
    // A survivor can still use the lightning button for a warmup class change.
    if (class_picker && kit == TouchKit::Survivor)
        kit = TouchKit::Standard;
    // Clear held buttons when a shop opens or a player changes sides.
    const auto reset = [&] {
        *this = {};
        display_ = display;
        kit_ = kit;
        layout = touch_layout(display, kit);
    };
    if (display != display_ || kit != kit_)
        reset();
    if (display.x <= 0.0f || display.y <= 0.0f)
        return;

    look = {};
    cycle = menu = scoreboard = next_class = false;
    for (const auto& event : input.fingers()) {
        using eng::FingerPhase;
        if (event.phase == FingerPhase::CancelAll) {
            reset();
            continue;
        }

        // Only a Down can claim a control. A finger keeps that control even
        // when crossing the centre line or dragging over another button.
        const glm::vec2 point = glm::vec2{event.x, event.y} * display;
        std::size_t slot = 0;
        while (slot < fingers_.size() && (!fingers_[slot] || fingers_[slot]->id != event.id))
            ++slot;
        if (event.phase == FingerPhase::Down) {
            if (slot != fingers_.size())
                continue;
            slot = hit_test(point);
            if (kit == TouchKit::Shop && slot >= kTouchButtonCount)
                continue;
            if (fingers_[slot])
                continue;
            // Streaks are inactive during warmup and while dead. Consume the
            // tap here so holding it across a spawn cannot fire a reward.
            if (slot == index(TouchButton::Streak) && class_picker) {
                next_class = true;
                continue;
            }
            fingers_[slot] = Finger{event.id, point};
            if (slot == kMove)
                stick_origin = point;
            if (slot < kTouchButtonCount)
                pending_[slot] = true;
            if (slot == index(TouchButton::Aim) && !knife)
                aim = !aim;
            if (slot == index(TouchButton::Cycle))
                cycle = true;
            if (slot == index(TouchButton::Menu))
                menu = true;
            if (slot == index(TouchButton::Scoreboard))
                scoreboard = true;
            continue;
        }
        if (slot == fingers_.size())
            continue;
        if (event.phase == FingerPhase::Cancel) {
            if (slot < kTouchButtonCount)
                pending_[slot] = false;
            fingers_[slot].reset();
            continue;
        }
        if (slot == kLook || slot == index(TouchButton::Fire) ||
            (knife && slot == index(TouchButton::Aim)))
            look += touch_drag(point - fingers_[slot]->position, display.y, sensitivity);
        fingers_[slot]->position = point;
        if (event.phase == FingerPhase::Up)
            fingers_[slot].reset();
    }
    scoreboard = scoreboard || held(TouchButton::Scoreboard);
    moving = fingers_[kMove].has_value();
    stick = moving ? touch_stick(fingers_[kMove]->position - stick_origin, layout.stick_radius)
                   : glm::vec2{};
    sprint = glm::length(stick) > 0.9f;
}

void TouchInput::apply(InputCommand& command) {
    InputCommand touch;
    set_stick_direction(touch, stick);
    set_button(touch, Button::Sprint, sprint);
    const auto map_button = [&](TouchButton control, Button button) {
        set_button(touch, button, held(control) || pending_[index(control)]);
    };
    // A latched sight or a finger still on it must not start a stab on switch.
    const bool was_knife = knife;
    knife = command.weapon_slot == kKnifeSlot;
    if (knife) {
        aim = false;
        if (!was_knife && !pending_[index(TouchButton::Aim)])
            fingers_[index(TouchButton::Aim)].reset();
        map_button(TouchButton::Aim, Button::Aim);
    } else {
        set_button(touch, Button::Aim, aim);
    }
    map_button(TouchButton::Fire, Button::Fire);
    map_button(TouchButton::Jump, Button::Jump);
    map_button(TouchButton::Crouch, Button::Crouch);
    map_button(TouchButton::Reload, Button::Reload);
    map_button(TouchButton::Use, Button::Use);
    map_button(TouchButton::Grenade, Button::Grenade);
    map_button(TouchButton::Streak, Button::Streak);
    command.buttons |= touch.buttons;
    pending_ = {};
}

}  // namespace game
