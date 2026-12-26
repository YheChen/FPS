#pragma once

#include <cstddef>
#include <string_view>

#include "game/client/settings.h"
#include "game/client/weapon_controls.h"

namespace game {

// A short-lived view over the same mappings used by this frame's input.
// Touch controls have icons, while the pad shares Interact for reload/use.
struct HudBindings {
    const Settings& settings;
    bool touch;
    bool controller;

    std::string_view key(Action action) const {
        return binding_name(settings.bindings[static_cast<std::size_t>(action)]);
    }
    std::string_view pad(PadAction action) const {
        return binding_name(settings.pad_bindings[static_cast<std::size_t>(action)]);
    }
    std::string_view control(Action action, PadAction button, std::string_view icon) const {
        if (touch)
            return icon;
        return controller ? pad(button) : key(action);
    }
    std::string_view menu() const {
        return touch ? "Menu" : controller ? pad(PadAction::Menu) : "Esc";
    }
    std::string_view use() const { return control(Action::Use, PadAction::Interact, "USE"); }
    std::string_view skip() const { return control(Action::Jump, PadAction::Jump, "Tap"); }
    // Vote shortcuts follow the configured weapon keys regardless of which
    // weapons the player actually owned at the end of the match.
    std::string_view vote(std::size_t index) const {
        return index < kWeaponActions.size() ? key(kWeaponActions[index]) : std::string_view{};
    }
};

}  // namespace game
