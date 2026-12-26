#include "engine/platform/input.h"

#include <limits>

#include <catch2/catch_test_macros.hpp>

namespace {

using eng::InputState;
using eng::Key;
using eng::MouseButton;
using eng::PadAxis;
using eng::PadButton;

TEST_CASE("Losing and regaining focus between draws still cancels held mouse and key presses",
          "[input]") {
    InputState input;
    input.apply_key(Key::W, true);
    input.apply_mouse_button(MouseButton::Left, true);
    input.apply_focus(false);
    CHECK_FALSE(input.focused());
    input.apply_focus(true);
    CHECK(input.focused());
    CHECK(input.lost_focus());
    CHECK_FALSE(input.is_down(Key::W));
    CHECK_FALSE(input.was_pressed(MouseButton::Left));
    input.begin_frame();
    CHECK_FALSE(input.lost_focus());
}

TEST_CASE("finger events keep ordered taps and simultaneous contacts for one frame", "[input]") {
    InputState input;
    input.begin_frame();
    input.apply_finger({11, eng::FingerPhase::Down, 0.1f, 0.3f});
    input.apply_finger({37, eng::FingerPhase::Down, 0.7f, 0.9f});
    input.apply_finger({11, eng::FingerPhase::Motion, 0.2f, 0.4f});
    input.apply_finger({37, eng::FingerPhase::Up, 0.7f, 0.9f});
    input.apply_finger({11, eng::FingerPhase::Cancel, 0.2f, 0.4f});
    const auto events = input.fingers();
    REQUIRE(events.size() == 5);
    CHECK(events[0].id == 11);
    CHECK(events[1].id == 37);
    CHECK(events[2].x == 0.2f);
    CHECK(events[2].y == 0.4f);
    CHECK(events[3].phase == eng::FingerPhase::Up);
    CHECK(events[4].phase == eng::FingerPhase::Cancel);
    input.begin_frame();
    CHECK(input.fingers().empty());
}

TEST_CASE("key press produces a one-frame edge and a persistent down state", "[input]") {
    InputState input;

    input.begin_frame();
    input.apply_key(Key::W, true);
    CHECK(input.is_down(Key::W));
    CHECK(input.was_pressed(Key::W));

    input.begin_frame();  // next frame: still held, edge gone
    CHECK(input.is_down(Key::W));
    CHECK_FALSE(input.was_pressed(Key::W));

    input.apply_key(Key::W, false);
    CHECK_FALSE(input.is_down(Key::W));
    CHECK(input.was_released(Key::W));
}

TEST_CASE("repeated down events do not retrigger the pressed edge", "[input]") {
    InputState input;
    input.begin_frame();
    input.apply_key(Key::Space, true);
    input.begin_frame();
    input.apply_key(Key::Space, true);  // OS repeat / duplicate
    CHECK_FALSE(input.was_pressed(Key::Space));
    CHECK(input.is_down(Key::Space));
}

TEST_CASE("mouse deltas accumulate within a frame and reset on begin_frame", "[input]") {
    InputState input;
    input.begin_frame();
    input.apply_mouse_delta(3.0f, -1.0f);
    input.apply_mouse_delta(2.0f, 5.0f);
    CHECK(input.mouse_dx() == 5.0f);
    CHECK(input.mouse_dy() == 4.0f);

    input.begin_frame();
    CHECK(input.mouse_dx() == 0.0f);
    CHECK(input.mouse_dy() == 0.0f);
}

TEST_CASE("vertical wheel steps accumulate and clear independently of mouse motion", "[input]") {
    InputState input;
    input.apply_mouse_wheel(1);
    input.apply_mouse_wheel(-3);
    CHECK(input.mouse_wheel() == -2);
    CHECK(input.mouse_dy() == 0.0f);
    input.begin_frame();
    CHECK(input.mouse_wheel() == 0);
    input.apply_mouse_wheel(2);
    CHECK(input.mouse_wheel() == 2);
}

TEST_CASE("mouse buttons track down state and pressed edge", "[input]") {
    InputState input;
    input.begin_frame();
    input.apply_mouse_button(MouseButton::Left, true);
    CHECK(input.is_down(MouseButton::Left));
    CHECK(input.was_pressed(MouseButton::Left));

    input.begin_frame();
    CHECK(input.is_down(MouseButton::Left));
    CHECK_FALSE(input.was_pressed(MouseButton::Left));
}

TEST_CASE("gamepad edges capture short taps and unplugging releases all controls",
          "[input][gamepad]") {
    InputState input;
    CHECK_FALSE(input.gamepad_connected());
    input.apply_gamepad(true);
    REQUIRE(input.gamepad_connected());
    input.apply_button(PadButton::A, true);
    input.apply_button(PadButton::A, false);
    CHECK(input.was_pressed(PadButton::A));
    CHECK(input.was_released(PadButton::A));
    CHECK_FALSE(input.is_down(PadButton::A));

    input.apply_button(PadButton::LB, true);
    input.apply_axis(PadAxis::LeftX, -0.5f);
    input.begin_frame();
    input.apply_button(PadButton::LB, true);
    CHECK_FALSE(input.was_pressed(PadButton::A));
    CHECK_FALSE(input.was_released(PadButton::A));
    CHECK_FALSE(input.was_pressed(PadButton::LB));
    CHECK(input.is_down(PadButton::LB));
    CHECK(input.axis(PadAxis::LeftX) == -0.5f);
    input.apply_gamepad(false);
    CHECK_FALSE(input.gamepad_connected());
    CHECK(input.was_released(PadButton::LB));
    CHECK_FALSE(input.is_down(PadButton::LB));
    CHECK(input.axis(PadAxis::LeftX) == 0.0f);
}

TEST_CASE("trigger travel supports bindings without retriggering on noise", "[input][gamepad]") {
    InputState input;
    input.apply_gamepad(true);
    input.apply_axis(PadAxis::RT, 0.25f);
    CHECK_FALSE(input.is_down(PadButton::RT));
    input.apply_axis(PadAxis::RT, 0.31f);
    CHECK(input.was_pressed(PadButton::RT));
    CHECK_FALSE(input.is_down(PadButton::LT));
    input.begin_frame();
    input.apply_axis(PadAxis::RT, 0.25f);
    CHECK(input.is_down(PadButton::RT));
    CHECK_FALSE(input.was_pressed(PadButton::RT));
    input.apply_axis(PadAxis::RT, 0.19f);
    CHECK(input.was_released(PadButton::RT));
    input.apply_axis(PadAxis::LT, -0.3f);
    CHECK(input.axis(PadAxis::LT) == 0.0f);
    input.apply_axis(PadAxis::RightY, -2.0f);
    CHECK(input.axis(PadAxis::RightY) == -1.0f);
    input.apply_axis(PadAxis::RightY, std::numeric_limits<float>::quiet_NaN());
    CHECK(input.axis(PadAxis::RightY) == 0.0f);
}

}  // namespace
