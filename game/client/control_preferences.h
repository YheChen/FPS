#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

#include "engine/platform/input.h"
#include "game/client/hotbar.h"
#include "game/client/settings.h"
#include "game/shared/input_command.h"
#include "game/shared/weapon.h"

namespace game {

// Follow the same cutoff as the scope overlay. A fitted optic can turn
// an ordinary class rifle into a scoped weapon.
inline float aim_multiplier(const Settings& settings, const WeaponConfig& weapon) {
    return weapon.ads_fov_scale <= 0.5f ? settings.scoped_multiplier : settings.ads_multiplier;
}

// Run on the tick that spent the last round. Respect manual requests and
// leave the usual reload path intact if no alternative is available.
inline std::uint8_t next_loaded_weapon(const Loadout& loadout, const Arsenal& arsenal,
                                       const Hotbar& bar, std::uint8_t desired) {
    if (desired != loadout.slot || !owns_weapon(loadout.owned, desired) ||
        desired >= arsenal.size() || arsenal.at(desired).melee ||
        loadout.weapons[desired].ammo != 0 || loadout.weapons[desired].reloading())
        return desired;

    auto fallback = desired;
    for (std::size_t i = 0; i < kMaxWeapons; ++i) {
        const auto slot = bar.weapon(i);
        // Ownership can change while the previous bar is still on screen.
        if (!slot || !owns_weapon(loadout.owned, *slot) || *slot >= arsenal.size())
            continue;
        if (arsenal.at(*slot).melee)
            fallback = *slot;
        else if (loadout.weapons[*slot].ammo > 0)
            return *slot;
    }
    return fallback;
}

// Read the merged keyboard, gamepad and touch intent exactly once per
// command. Prediction, network and replay all receive the same final bits.
class ControlPreferences {
public:
    void apply(InputCommand& command, const Settings& settings, const WeaponConfig& weapon) {
        if (slot_ && *slot_ != command.weapon_slot)
            aim_.reset();
        slot_ = command.weapon_slot;
        const bool secondary = aim_.update(has_button(command, Button::Aim),
                                           settings.toggle_aim && supports_ads(weapon));
        aiming_ = secondary && supports_ads(weapon);
        const bool crouch =
            crouch_.update(has_button(command, Button::Crouch), settings.toggle_crouch);
        set_button(command, Button::Aim, secondary);
        set_button(command, Button::Crouch, crouch);
        // Auto sprint yields to sights and crouch. The normal sprint
        // binding still has its usual precedence in shared movement.
        if (settings.auto_sprint && has_button(command, Button::Forward) &&
            !has_button(command, Button::Back) && !aiming_ && !crouch)
            set_button(command, Button::Sprint, true);
    }

    bool aiming() const { return aiming_; }

    void reset() {
        aim_.reset();
        crouch_.reset();
        aiming_ = false;
        slot_.reset();
    }

    // Sample even frames with no simulation tick (for example a paused
    // menu). Capturing a new binding cannot become the first toggle.
    void reset(const Settings& settings, const eng::InputState& input) {
        aim_.down = settings.held(input, Action::Aim) || settings.held(input, PadAction::Aim);
        crouch_.down =
            settings.held(input, Action::Crouch) || settings.held(input, PadAction::Crouch);
        reset();
    }

private:
    struct Control {
        bool down = false;
        bool active = false;
        bool wait_for_release = false;

        void reset() {
            active = false;
            wait_for_release = down;
        }

        bool update(bool held, bool toggle) {
            if (!held)
                wait_for_release = false;
            if (!toggle)
                active = held && !wait_for_release;
            else if (held && !down && !wait_for_release)
                active = !active;
            down = held;
            return active;
        }
    };

    Control aim_;
    Control crouch_;
    std::optional<std::uint8_t> slot_;
    bool aiming_ = false;
};

}  // namespace game
