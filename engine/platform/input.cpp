#include "engine/platform/input.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace eng {

namespace {

template <typename E>
std::size_t index_of(E value) {
    return static_cast<std::size_t>(value);
}

}  // namespace

void InputState::apply_focus(bool focused) {
    focused_ = focused;
    if (!focused) {
        // A key released outside the window may never deliver an up edge.
        lost_focus_ = true;
        down_.fill(false);
        button_down_.fill(false);
        pressed_.fill(false);
        button_pressed_.fill(false);
        pad_pressed_.fill(false);
    }
}

void InputState::begin_frame() {
    lost_focus_ = false;
    pressed_.fill(false);
    released_.fill(false);
    button_pressed_.fill(false);
    fingers_.clear();
    pad_pressed_.fill(false);
    pad_released_.fill(false);
    mouse_dx_ = 0.0f;
    mouse_dy_ = 0.0f;
    mouse_wheel_ = 0;
}

void InputState::apply_key(Key key, bool down) {
    if (key >= Key::kCount) {
        return;
    }
    const std::size_t i = index_of(key);
    if (down && !down_[i]) {
        pressed_[i] = true;
    }
    if (!down && down_[i]) {
        released_[i] = true;
    }
    down_[i] = down;
}

void InputState::apply_mouse_button(MouseButton button, bool down) {
    if (button >= MouseButton::kCount) {
        return;
    }
    const std::size_t i = index_of(button);
    if (down && !button_down_[i]) {
        button_pressed_[i] = true;
    }
    button_down_[i] = down;
}

void InputState::apply_mouse_delta(float dx, float dy) {
    mouse_dx_ += dx;
    mouse_dy_ += dy;
}

void InputState::apply_gamepad(bool connected) {
    gamepad_connected_ = connected;
    if (!connected) {
        axes_.fill(0.0f);
        pad_pressed_.fill(false);
        for (std::size_t i = 0; i < kPadButtons; ++i) {
            apply_button(static_cast<PadButton>(i), false);
        }
    }
}

void InputState::apply_button(PadButton button, bool down) {
    if (button >= PadButton::kCount)
        return;
    const auto i = index_of(button);
    if (pad_down_[i] != down) {
        pad_down_[i] = down;
        (down ? pad_pressed_ : pad_released_)[i] = true;
    }
}

void InputState::apply_axis(PadAxis axis, float value) {
    if (axis >= PadAxis::kCount)
        return;
    const bool trigger = axis == PadAxis::LT || axis == PadAxis::RT;
    const float v = std::isfinite(value) ? std::clamp(value, trigger ? 0.0f : -1.0f, 1.0f) : 0.0f;
    axes_[index_of(axis)] = v;
    if (trigger) {
        const auto button = axis == PadAxis::LT ? PadButton::LT : PadButton::RT;
        apply_button(button, v >= (is_down(button) ? 0.20f : 0.30f));
    }
}

bool InputState::is_down(PadButton button) const {
    return button < PadButton::kCount && pad_down_[index_of(button)];
}

bool InputState::was_pressed(PadButton button) const {
    return button < PadButton::kCount && pad_pressed_[index_of(button)];
}

bool InputState::was_released(PadButton button) const {
    return button < PadButton::kCount && pad_released_[index_of(button)];
}

float InputState::axis(PadAxis axis) const {
    return axis < PadAxis::kCount ? axes_[index_of(axis)] : 0.0f;
}

bool InputState::is_down(Key key) const {
    return key < Key::kCount && down_[index_of(key)];
}

bool InputState::was_pressed(Key key) const {
    return key < Key::kCount && pressed_[index_of(key)];
}

bool InputState::was_released(Key key) const {
    return key < Key::kCount && released_[index_of(key)];
}

bool InputState::is_down(MouseButton button) const {
    return button < MouseButton::kCount && button_down_[index_of(button)];
}

bool InputState::was_pressed(MouseButton button) const {
    return button < MouseButton::kCount && button_pressed_[index_of(button)];
}

}  // namespace eng
