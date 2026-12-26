#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Input state as a pure, platform-free state machine. The platform layer
// (Window) translates SDL events into apply_*() calls; game code reads the
// query API. Being SDL-free keeps this unit-testable and usable in headless
// builds.
namespace eng {

// Contiguous letters and digits follow the order of physical scancodes.
enum class Key : std::uint8_t {
    A,
    B,
    C,
    D,
    E,
    F,
    G,
    H,
    I,
    J,
    K,
    L,
    M,
    N,
    O,
    P,
    Q,
    R,
    S,
    T,
    U,
    V,
    W,
    X,
    Y,
    Z,
    Num1,
    Num2,
    Num3,
    Num4,
    Num5,
    Num6,
    Num7,
    Num8,
    Num9,
    Num0,
    Space,
    LeftShift,
    RightShift,
    LeftControl,
    RightControl,
    LeftAlt,
    RightAlt,
    Up,
    Down,
    Left,
    Right,
    Tab,
    Backspace,
    CapsLock,
    Escape,
    Enter,
    F1,
    F2,
    F3,
    kCount,
};

enum class MouseButton : std::uint8_t {
    Left,
    Right,
    Middle,
    X1,
    X2,
    kCount,
};

// A finger keeps its id until released or canceled. Coordinates are fractions
// of the window from the top left. Losing focus cancels all fingers at once.
enum class FingerPhase : std::uint8_t { Down, Motion, Up, Cancel, CancelAll };

struct FingerEvent {
    std::uint64_t id;
    FingerPhase phase;
    float x, y;
};

// Face buttons use their positions on the Xbox layout. Positive stick Y is
// down. Triggers provide both analog values and hysteretic button edges.
enum class PadButton : std::uint8_t {
    A,
    B,
    X,
    Y,
    LeftStick,
    RightStick,
    LB,
    RB,
    LT,
    RT,
    Up,
    Down,
    Left,
    Right,
    Start,
    Back,
    kCount
};

enum class PadAxis : std::uint8_t { LeftX, LeftY, RightX, RightY, LT, RT, kCount };

class InputState {
public:
    // Clears edges, mouse deltas and finger events. Call once per render
    // frame, before feeding events.
    void begin_frame();
    void apply_focus(bool focused);
    bool focused() const { return focused_; }
    bool lost_focus() const { return lost_focus_; }

    // --- fed by the platform layer -----------------------------------
    void apply_key(Key key, bool down);
    void apply_mouse_button(MouseButton button, bool down);
    void apply_mouse_delta(float dx, float dy);
    void apply_mouse_wheel(int steps) { mouse_wheel_ += steps; }
    void apply_finger(FingerEvent event) { fingers_.push_back(event); }
    void apply_gamepad(bool connected);
    void apply_button(PadButton button, bool down);
    void apply_axis(PadAxis axis, float value);

    // --- queried by game code -----------------------------------------
    bool is_down(Key key) const;
    bool was_pressed(Key key) const;   // edge since begin_frame()
    bool was_released(Key key) const;  // edge since begin_frame()

    bool is_down(MouseButton button) const;
    bool was_pressed(MouseButton button) const;

    // Preserve event order, including taps that began and ended in one frame.
    std::span<const FingerEvent> fingers() const { return fingers_; }

    bool gamepad_connected() const { return gamepad_connected_; }
    bool is_down(PadButton button) const;
    bool was_pressed(PadButton button) const;
    bool was_released(PadButton button) const;
    float axis(PadAxis axis) const;

    // Accumulated relative mouse motion since begin_frame(), in pixels.
    float mouse_dx() const { return mouse_dx_; }
    float mouse_dy() const { return mouse_dy_; }
    // Whole vertical steps this frame, positive up. SDL carries partial
    // trackpad and high-resolution wheel steps between events.
    std::int64_t mouse_wheel() const { return mouse_wheel_; }

private:
    static constexpr std::size_t kKeyCount = static_cast<std::size_t>(Key::kCount);
    static constexpr std::size_t kButtonCount = static_cast<std::size_t>(MouseButton::kCount);
    static constexpr std::size_t kPadButtons = static_cast<std::size_t>(PadButton::kCount);
    static constexpr std::size_t kPadAxes = static_cast<std::size_t>(PadAxis::kCount);

    std::array<bool, kKeyCount> down_{};
    std::array<bool, kKeyCount> pressed_{};
    std::array<bool, kKeyCount> released_{};
    std::array<bool, kButtonCount> button_down_{};
    std::array<bool, kButtonCount> button_pressed_{};
    std::vector<FingerEvent> fingers_;
    bool focused_ = true;
    bool lost_focus_ = false;
    bool gamepad_connected_ = false;
    std::array<bool, kPadButtons> pad_down_{};
    std::array<bool, kPadButtons> pad_pressed_{};
    std::array<bool, kPadButtons> pad_released_{};
    std::array<float, kPadAxes> axes_{};
    float mouse_dx_ = 0.0f;
    float mouse_dy_ = 0.0f;
    std::int64_t mouse_wheel_ = 0;
};

}  // namespace eng
