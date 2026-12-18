#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "engine/platform/input.h"
#include "game/shared/input_command.h"

namespace game {

enum class TouchButton {
    Fire,
    Aim,
    Jump,
    Crouch,
    Reload,
    Use,
    Grenade,
    Cycle,
    Streak,
    Scoreboard,
    Menu,
    Count
};
inline constexpr auto kTouchButtonCount = static_cast<std::size_t>(TouchButton::Count);

struct TouchCircle {
    glm::vec2 center{};
    float radius = 0.0f;
};

// Display pixels, including on high-DPI screens. The overlay draws these
// same circles so resizing or rotating cannot separate labels from hits.
struct TouchLayout {
    std::array<TouchCircle, kTouchButtonCount> buttons{};
    float stick_radius = 0.0f;
};

TouchLayout touch_layout(glm::vec2 display, bool gun_game = false);
glm::vec2 touch_stick(glm::vec2 offset, float radius);
glm::vec2 touch_drag(glm::vec2 delta, float height, float sensitivity);

class TouchInput {
public:
    // Sample once per render frame. A tap between fixed ticks survives until
    // apply() merges it with the keyboard and controller on the next tick.
    void update(const eng::InputState& input, glm::vec2 display, float sensitivity,
                bool class_picker = false, bool gun_game = false, bool shopping = false);
    void apply(InputCommand& command);
    bool held(TouchButton button) const;
    bool ranking_drag() const;

    TouchLayout layout;
    glm::vec2 look{};  // this frame's yaw and pitch delta in radians
    glm::vec2 stick_origin{};
    glm::vec2 stick{};  // unit disc, positive Y down
    bool moving = false;
    bool sprint = false;
    bool aim = false;
    bool scoreboard = false;
    bool cycle = false;
    bool next_class = false;
    bool menu = false;

private:
    struct Finger {
        std::uint64_t id;
        glm::vec2 position;
    };
    static constexpr auto kMove = kTouchButtonCount;
    static constexpr auto kLook = kMove + 1;
    std::array<std::optional<Finger>, kLook + 1> fingers_{};
    glm::vec2 display_{};
    bool gun_game_ = false;
    bool shopping_ = false;
    std::array<bool, kTouchButtonCount> pending_{};

    std::size_t hit_test(glm::vec2 point) const;
};

}  // namespace game
