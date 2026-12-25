#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>

#include "game/client/settings.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

// Only the strongest cue sounds each frame. Keep each visual on its own
// clock so later body hits cannot erase a headshot or elimination.
class HitPulses {
public:
    void confirm(HitKind kind) {
        if (!sound_ || kind > *sound_)
            sound_ = kind;
        switch (kind) {
            case HitKind::Body:
                body_.pending = true;
                break;
            case HitKind::Headshot:
                headshot();
                break;
            case HitKind::Kill:
                kill_.pending = true;
                break;
        }
    }

    // A lethal headshot arrives as Kill plus a head zone on the damage
    // report. Light both shapes without playing a second sound.
    void headshot() { head_.pending = true; }

    std::optional<HitKind> update(float dt) {
        body_.update(dt, 0.18f);
        head_.update(dt, 0.40f);
        kill_.update(dt, 0.52f);
        return std::exchange(sound_, std::nullopt);
    }

    float body() const { return body_.opacity(); }
    float head() const { return head_.opacity(); }
    float kill() const { return kill_.opacity(); }

private:
    struct Pulse {
        bool pending = false;
        float remaining = 0.0f;

        void update(float dt, float hold) {
            remaining = std::exchange(pending, false) ? hold : std::max(0.0f, remaining - dt);
        }

        float opacity() const { return std::min(1.0f, remaining / 0.16f); }
    };
    Pulse body_;
    Pulse head_;
    Pulse kill_;
    std::optional<HitKind> sound_;
};

inline bool low_ammo(const WeaponConfig& config, const Loadout& loadout) {
    const auto& weapon = loadout.weapons[loadout.slot];
    return !loadout.chamber && !config.melee && !weapon.reloading() &&
           weapon.ammo <= config.magazine_size / 5;
}

inline std::string_view reload_binding(const Settings& settings, bool controller) {
    return controller
               ? binding_name(settings.pad_bindings[static_cast<std::size_t>(PadAction::Interact)])
               : binding_name(settings.bindings[static_cast<std::size_t>(Action::Reload)]);
}

}  // namespace game
