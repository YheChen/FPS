#pragma once

#include "game/shared/player_class.h"

namespace game {

struct GrenadeHud {
    bool enabled = false;
    int frags = 0;
    bool cooking = false;
    GrenadeKind tactical = GrenadeKind::Frag;  // No tactical in WeaponStatus.
    bool show_tactical = true;
    bool controller = false;
    bool touch = false;

    // The server spends the frag as soon as the pin comes out. Keep the
    // warning visible until release, even with zero left in the inventory.
    static constexpr GrenadeHud match(bool allowed, bool fixed_loadout, int count, bool in_hand,
                                      GrenadeKind kind) {
        const bool equipped = count > 0 || in_hand || kind != GrenadeKind::Frag;
        return {.enabled = allowed && (!fixed_loadout || equipped),
                .frags = count,
                .cooking = in_hand,
                .tactical = kind};
    }

    static constexpr GrenadeHud lesson(bool in_hand) {
        return {
            .enabled = true, .frags = in_hand ? 0 : 1, .cooking = in_hand, .show_tactical = false};
    }
};

}  // namespace game
