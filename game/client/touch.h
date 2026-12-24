#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "engine/platform/input.h"
#include "game/shared/input_command.h"
#include "game/shared/protocol.h"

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
    glm::vec2 stick_center{};
    float stick_radius = 0.0f;
};

enum class TouchKit { Standard, GunGame, Survivor, Infected, Chamber, Shop };

constexpr TouchKit touch_kit(MatchMode mode, Team team, bool shopping) {
    if (shopping)
        return TouchKit::Shop;
    if (mode == MatchMode::GunGame)
        return TouchKit::GunGame;
    if (mode == MatchMode::Infected)
        return team == Team::B ? TouchKit::Infected : TouchKit::Survivor;
    if (mode == MatchMode::Oitc)
        return TouchKit::Chamber;
    return TouchKit::Standard;
}

TouchLayout touch_layout(glm::vec2 display, TouchKit kit = TouchKit::Standard);
// Reserve the full square around the map so corners and labels stay clear of controls.
TouchCircle minimap_layout(glm::vec2 display, float scale, float size, bool touch);
glm::vec2 touch_stick(glm::vec2 offset, float radius);
glm::vec2 touch_drag(glm::vec2 delta, float height, float sensitivity);

class TouchInput {
public:
    // Sample once per render frame. A tap between fixed ticks survives until
    // apply() merges it with the keyboard and controller on the next tick.
    void update(const eng::InputState& input, glm::vec2 display, float sensitivity,
                bool class_picker = false, TouchKit kit = TouchKit::Standard);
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
    bool knife = false;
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
    TouchKit kit_ = TouchKit::Standard;
    std::array<bool, kTouchButtonCount> pending_{};

    std::size_t hit_test(glm::vec2 point) const;
};

}  // namespace game
