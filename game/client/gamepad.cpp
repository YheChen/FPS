#include "game/client/gamepad.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <span>

namespace game {

glm::vec2 stick_response(glm::vec2 stick, float inner, float outer, float exponent) {
    const float radius = glm::length(stick);
    if (radius <= inner || radius == 0.0f)
        return {};
    const float travel = std::max(0.001f, 1.0f - outer - inner);
    const float position = std::clamp((radius - inner) / travel, 0.0f, 1.0f);
    return (stick / radius) * std::pow(position, exponent);
}

glm::vec2 assist_look(bool controller, bool aiming, glm::vec2 view, glm::vec2 delta, float dt,
                      glm::vec3 eye, std::span<const glm::vec3> enemy_chests,
                      const eng::PhysicsWorld& world, std::span<const SmokeCloud> smoke,
                      std::uint32_t tick) {
    if (!controller || dt <= 0.0f || enemy_chests.empty())
        return delta;

    const float cp = std::cos(view.y);
    const glm::vec3 forward{std::sin(view.x) * cp, std::sin(view.y), -std::cos(view.x) * cp};
    float best = std::cos(glm::radians(5.0f));
    glm::vec3 target{};
    for (const auto& chest : enemy_chests) {
        const auto offset = chest - eye;
        const float distance = glm::length(offset);
        if (distance < 0.0001f)
            continue;
        const auto direction = offset / distance;
        const float alignment = glm::dot(direction, forward);
        if (alignment <= best || smoke_blocks(smoke, eye, chest, tick) ||
            world.raycast(eye, direction, distance))
            continue;
        best = alignment;
        target = direction;
    }
    if (target == glm::vec3{})
        return delta;

    delta *= 0.4f;
    if (aiming) {
        const float yaw = std::atan2(target.x, -target.z);
        const float pitch = std::atan2(target.y, std::hypot(target.x, target.z));
        const glm::vec2 error{std::remainder(yaw - view.x, 2.0f * std::numbers::pi_v<float>),
                              pitch - view.y};
        // Ease out near the chest. Bound the combined correction so a diagonal
        // pull has exactly the same speed limit as a horizontal one.
        const float remaining = glm::length(error);
        if (remaining > 0.00001f) {
            const float limit = glm::radians(12.0f) * dt;
            delta += error * std::min(1.0f - std::exp(-6.0f * dt), limit / remaining);
        }
    }
    return delta;
}

void GamepadInput::update(const eng::InputState& input, const Settings& settings, float dt) {
    if (!input.gamepad_connected()) {
        *this = {};
        return;
    }
    using eng::PadAxis;
    const glm::vec2 left{input.axis(PadAxis::LeftX), input.axis(PadAxis::LeftY)};
    const glm::vec2 right{input.axis(PadAxis::RightX), input.axis(PadAxis::RightY)};
    const auto move = stick_response(settings.pad_swap_sticks ? right : left, settings.pad_inner,
                                     settings.pad_outer, 1.0f);
    look = stick_response(settings.pad_swap_sticks ? left : right, settings.pad_inner,
                          settings.pad_outer, settings.pad_curve);
    look *= glm::radians(settings.pad_sensitivity) * dt;
    if (!settings.invert_y)
        look.y = -look.y;

    // The movement protocol has eight directions. Split the circle into eight
    // equal sectors, independent of how far the stick is tilted.
    held_ = {};
    const float edge = std::sin(glm::radians(22.5f)) * glm::length(move);
    set_button(held_, Button::Forward, move.y < -edge);
    set_button(held_, Button::Back, move.y > edge);
    set_button(held_, Button::Right, move.x > edge);
    set_button(held_, Button::Left, move.x < -edge);

    const auto map_button = [&](PadAction action, Button button) {
        set_button(held_, button, settings.held(input, action));
        if (settings.pressed(input, action))
            set_button(pending_, button, true);
    };
    map_button(PadAction::Sprint, Button::Sprint);
    map_button(PadAction::Jump, Button::Jump);
    map_button(PadAction::Crouch, Button::Crouch);
    map_button(PadAction::Fire, Button::Fire);
    map_button(PadAction::Aim, Button::Aim);
    map_button(PadAction::Grenade, Button::Grenade);
    map_button(PadAction::Tactical, Button::Tactical);
    map_button(PadAction::Streak, Button::Streak);
    cycle = settings.pressed(input, PadAction::Cycle);
    aim = has_button(held_, Button::Aim);
    fire = has_button(held_, Button::Fire);

    // Resolve a tap on release so beginning a plant never starts a reload.
    constexpr float kHold = 0.25f;
    if (settings.held(input, PadAction::Interact)) {
        interacting_ = true;
        interact_seconds_ += dt;
        set_button(held_, Button::Use, interact_seconds_ >= kHold);
    } else {
        if ((interacting_ || settings.pressed(input, PadAction::Interact)) &&
            interact_seconds_ < kHold)
            set_button(pending_, Button::Reload, true);
        interacting_ = false;
        interact_seconds_ = 0.0f;
    }
    active = look != glm::vec2{} || held_.buttons || pending_.buttons || cycle || interacting_;
}

void GamepadInput::apply(InputCommand& command) {
    command.buttons |= held_.buttons;
    command.buttons |= pending_.buttons;
    pending_ = {};
}

}  // namespace game
