#pragma once

#include <cstddef>
#include <utility>
#include <variant>

#include "engine/platform/input.h"
#include "game/client/settings.h"
#include "game/shared/input_command.h"
#include "game/shared/surf_run.h"

namespace game {

// Keyboard taps can fit between ticks. Touch and gamepad already buffer
// their presses in InputCommand, but a held touch is present on every tick.
class SurfControls {
public:
    void update(const Settings& settings, const eng::InputState& input, bool enabled,
                bool mouse_ready) {
        if (!enabled) {
            *this = {};
            return;
        }
        // A click to capture the pointer still belongs to the browser.
        const auto pressed = [&](Action action) {
            const auto& key = settings.bindings[static_cast<std::size_t>(action)];
            return (mouse_ready || std::holds_alternative<eng::Key>(key)) &&
                   settings.pressed(input, action);
        };
        if (pressed(Action::Grenade))
            toggle_pending_ = true;
        if (pressed(Action::Use))
            pending_ = SurfAction::Restart;
        else if (pending_ == SurfAction::None && pressed(Action::Reload))
            pending_ = SurfAction::Retry;
    }

    bool toggle_ghost(const InputCommand& command) {
        const bool held = has_button(command, Button::Grenade);
        const bool pressed = held && !toggle_down_;
        toggle_down_ = held;
        return std::exchange(toggle_pending_, false) || pressed;
    }

    SurfAction consume(const InputCommand& command, bool timed) {
        const auto key = std::exchange(pending_, SurfAction::None);
        const bool restart = has_button(command, Button::Use);
        const bool retry = has_button(command, Button::Reload);
        const bool start_over = restart && !restart_down_;
        const bool try_again = retry && !retry_down_;
        restart_down_ = restart;
        retry_down_ = retry;
        if (start_over || key == SurfAction::Restart)
            return SurfAction::Restart;
        if (timed && (try_again || key == SurfAction::Retry))
            return SurfAction::Retry;
        return SurfAction::None;
    }

private:
    SurfAction pending_ = SurfAction::None;
    bool toggle_pending_ = false;
    bool toggle_down_ = false;
    bool restart_down_ = false;
    bool retry_down_ = false;
};

}  // namespace game
