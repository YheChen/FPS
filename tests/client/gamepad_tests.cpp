#include "game/client/gamepad.h"

#include <cmath>
#include <cstddef>
#include <numbers>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

namespace {

using Catch::Approx;
using eng::PadAxis;
using eng::PadButton;
using game::Button;

TEST_CASE("stick response preserves direction and remaps both radial deadzones", "[gamepad]") {
    const auto curve = [](glm::vec2 value) {
        return game::stick_response(value, 0.2f, 0.1f, 2.0f);
    };
    CHECK(curve({0.0f, 0.0f}) == glm::vec2{});
    CHECK(curve({0.1f, -0.1f}) == glm::vec2{});
    CHECK(curve({0.2f, 0.0f}) == glm::vec2{});
    CHECK(curve({0.55f, 0.0f}).x == Approx(0.25f));
    CHECK(curve({-0.95f, 0.0f}).x == Approx(-1.0f));
    const auto diagonal = curve({0.8f, -0.8f});
    CHECK(glm::length(diagonal) == Approx(1.0f));
    CHECK(diagonal.x == Approx(-diagonal.y));
}

TEST_CASE("gamepad look uses elapsed time and respects swapped sticks", "[gamepad]") {
    eng::InputState input;
    input.apply_gamepad(true);
    input.apply_axis(PadAxis::LeftX, 1.0f);
    input.apply_axis(PadAxis::LeftY, -1.0f);
    input.apply_axis(PadAxis::RightY, -1.0f);
    game::Settings settings;
    settings.pad_sensitivity = 100.0f;
    game::GamepadInput pad;
    pad.update(input, settings, 0.1f);
    CHECK(pad.active);
    CHECK(pad.look.y == Approx(glm::radians(10.0f)));
    game::InputCommand command;
    pad.apply(command);
    CHECK(has_button(command, Button::Forward));
    CHECK(has_button(command, Button::Right));
    settings.pad_swap_sticks = true;
    pad.update(input, settings, 0.05f);
    CHECK(glm::length(pad.look) == Approx(glm::radians(5.0f)));
    CHECK(pad.look.x > 0.0f);
    command = {};
    pad.apply(command);
    CHECK(has_button(command, Button::Forward));
    CHECK_FALSE(has_button(command, Button::Right));
}

TEST_CASE("controller actions merge with keyboard input and retain short presses", "[gamepad]") {
    game::Settings settings;
    settings.pad_bindings[static_cast<std::size_t>(game::PadAction::Jump)] = PadButton::RightStick;
    eng::InputState input;
    input.apply_gamepad(true);
    input.apply_button(PadButton::RightStick, true);
    input.apply_button(PadButton::Y, true);
    input.apply_axis(PadAxis::LT, 1.0f);
    input.apply_axis(PadAxis::RT, 1.0f);
    game::GamepadInput pad;
    pad.update(input, settings, 0.005f);
    CHECK(pad.cycle);
    CHECK(pad.aim);
    CHECK(pad.fire);
    input.begin_frame();
    input.apply_button(PadButton::RightStick, false);
    pad.update(input, settings, 0.005f);
    CHECK_FALSE(pad.cycle);
    game::InputCommand command;
    set_button(command, Button::Left, true);
    pad.apply(command);
    CHECK(has_button(command, Button::Left));
    CHECK(has_button(command, Button::Jump));
    CHECK(has_button(command, Button::Fire));
    CHECK(has_button(command, Button::Aim));
    command = {};
    pad.apply(command);
    CHECK_FALSE(has_button(command, Button::Jump));
    CHECK(has_button(command, Button::Fire));
    input.apply_gamepad(false);
    pad.update(input, settings, 0.016f);
    command = {};
    pad.apply(command);
    CHECK(command.buttons == 0);
    CHECK_FALSE(pad.active);
}

TEST_CASE("X taps reload once and holds use continuously without reloading", "[gamepad]") {
    eng::InputState input;
    input.apply_gamepad(true);
    game::GamepadInput pad;
    const auto sample = [&](bool down, float dt) {
        input.begin_frame();
        input.apply_button(PadButton::X, down);
        pad.update(input, {}, dt);
        game::InputCommand command;
        pad.apply(command);
        return command;
    };
    CHECK(sample(true, 0.1f).buttons == 0);
    CHECK(has_button(sample(false, 0.01f), Button::Reload));
    CHECK(sample(false, 0.01f).buttons == 0);
    CHECK(sample(true, 0.1f).buttons == 0);
    CHECK(has_button(sample(true, 0.2f), Button::Use));
    CHECK(has_button(sample(true, 0.2f), Button::Use));
    CHECK(sample(false, 0.01f).buttons == 0);
}

TEST_CASE("assist slows controller look near a visible chest and caps ADS pull", "[gamepad]") {
    const eng::PhysicsWorld world;
    const glm::vec3 enemies[] = {{0.7f, 0.3f, -10}};
    constexpr float dt = 1.0f / 60.0f;
    const glm::vec2 delta{0.02f, -0.01f};
    const auto slowed = game::assist_look(true, false, {}, delta, dt, {}, enemies, world, {}, 0);
    CHECK(slowed.x == Approx(0.4f * delta.x));
    CHECK(slowed.y == Approx(0.4f * delta.y));
    const auto pull = game::assist_look(true, true, {}, {}, dt, {}, enemies, world, {}, 0);
    CHECK(pull.x > 0.0f);
    CHECK(pull.y > 0.0f);
    CHECK(glm::length(pull) == Approx(glm::radians(12.0f) * dt));
}

TEST_CASE("mouse, off-axis enemies, walls and smoke bypass all assistance", "[gamepad]") {
    eng::PhysicsWorld world;
    glm::vec3 enemies[] = {{0.4f, 0.0f, -10}};
    const glm::vec2 delta{0.015f, 0.009f};
    bool controller = true;
    game::SmokeCloud smoke[] = {{{50, 0, -5}, 0}};
    SECTION("mouse") {
        controller = false;
    }
    SECTION("outside the cone") {
        enemies[0].x = 2.0f;
    }
    SECTION("behind the player") {
        enemies[0].z = 10.0f;
    }
    SECTION("thin cover") {
        // Box half extents must exceed Jolt's default convex radius.
        world.add_static_box({0, 0, -5}, {1, 1, 0.06f});
    }
    SECTION("smoke") {
        smoke[0].position.x = 0.0f;
    }
    CHECK(game::assist_look(controller, true, {}, delta, 0.016f, {}, enemies, world, smoke, 100) ==
          delta);
}

TEST_CASE("ADS pull takes the shorter route across the yaw seam", "[gamepad]") {
    const eng::PhysicsWorld world;
    const glm::vec3 enemies[] = {{-0.2f, 0.0f, 10}};
    const glm::vec2 view{std::numbers::pi_v<float> - 0.01f, 0.0f};
    const auto pull = game::assist_look(true, true, view, {}, 0.016f, {}, enemies, world, {}, 0);
    CHECK(pull.x > 0.0f);
    CHECK(std::abs(pull.y) < 0.0001f);
}

}  // namespace
